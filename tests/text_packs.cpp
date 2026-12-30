#include "text_packs.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <string_view>
#include <tuple>

#include "game_files.h"
#include "install_fixture.h"
#include "json_lite.h"

namespace packs {

using namespace tsr;
using namespace fixture;

namespace {

constexpr std::string_view kMagic = "TSRPACK3";
constexpr char kStage[] = "taking texts out of a package", kComponent[] = "text packs";

// What tools/localization reads next to the texts, and the title's letters.
constexpr std::string_view kFacts[] = {"other/scripttext.bin", "other/historylist.bin", "other/mysterylist.bin", "other/cloudfixdata.bin", "other/stagelist.bin",
                                       "other/branchparam.bin", "other/saveplacelist.bin", "other/roundlist.bin", "sound/voice.acb", "gui/title.ftx"};

bool IsWanted(const std::string& path) {
    return path.ends_with(".fms") || path.ends_with(".rsc") || path.ends_with(".rsf") || std::ranges::find(kFacts, path) != std::end(kFacts) ||
           (path.starts_with("other/font") && path.ends_with(".ftx"));
}

struct Range {
    uint64_t offset, size;
};
// Everything of an archive that is in no entry; the padding between two entries is left out.
std::vector<Range> TablesOf(const CpkArchive& archive) {
    std::vector<Range> entries, tables;
    for (const CpkEntry& entry : archive.entries()) entries.push_back({entry.offset, entry.size});
    std::ranges::sort(entries, {}, &Range::offset);
    entries.push_back({archive.length(), 0});
    uint64_t at = 0;
    for (const Range& entry : entries) {
        if (entry.offset >= at + archive.align()) tables.push_back({at, entry.offset - at});
        at = std::max(at, entry.offset + entry.size);
    }
    return tables;
}

fs::path BytesOf(const fs::path& folder, const std::string& id) { return folder / (id + ".bin"); }
fs::path IndexOf(const fs::path& folder, const std::string& id) { return folder / (id + ".json"); }

bool IsNumbered(const std::string& name) {
    return name.size() == 9 && name.ends_with(".bin") && std::all_of(name.begin(), name.begin() + 5, [](unsigned char c) { return std::isdigit(c) != 0; });
}

} // namespace

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

bool IsSampled(size_t index, size_t count, uint64_t size) { return index % std::max<size_t>(count / 200, 1) == 0 && size <= 1u << 18; }

std::string IdOf(const std::string& archive, const std::string& toc_sha256) { return archive.substr(0, archive.rfind('.')) + "-" + toc_sha256.substr(0, 16); }

std::string Make(storage::Guard& guard, const fs::path& folder, const std::string& archive_name, const CpkArchive& archive, const ReadStored& read) {
    const std::string toc = Sha256Hex(std::span<const uint8_t>(archive.StoredToc())), id = IdOf(archive_name, toc);
    const std::vector<CpkEntry>& entries = archive.entries();
    const std::vector<Range> tables = TablesOf(archive);
    const auto taken = [&](size_t i) { return IsWanted(Lower(entries[i].path)) || IsSampled(i, entries.size(), entries[i].size); };
    uint64_t expected = kMagic.size();
    for (const Range& table : tables) expected += table.size;
    for (size_t i = 0; i < entries.size(); ++i) expected += taken(i) ? entries[i].size : 0;
    guard.Allow(BytesOf(folder, id), expected, kStage, kComponent);

    std::vector<uint8_t> all(kMagic.begin(), kMagic.end());
    const auto take = [&](uint64_t offset, uint64_t size) {
        std::vector<uint8_t> bytes;
        if (!read(offset, size, bytes) || bytes.size() != size) throw std::runtime_error(archive_name + " cannot be read");
        const std::string at = std::to_string(all.size());
        all.insert(all.end(), bytes.begin(), bytes.end());
        return at;
    };
    std::string table_rows, entry_rows;
    for (const Range& table : tables) {
        table_rows += (table_rows.empty() ? "[" : ", [") + std::to_string(table.offset) + ", " + std::to_string(table.size) + ", " + take(table.offset, table.size) + "]";
    }
    size_t count = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        const std::string at = taken(i) ? take(entries[i].offset, entries[i].size) : "null";
        count += taken(i);
        entry_rows += (i ? ",\n [" : "\n [") + json::Quote(entries[i].path) + ", " + std::to_string(entries[i].offset) + ", " + std::to_string(entries[i].size) + ", " +
                      std::to_string(entries[i].extract_size) + ", " + at + "]";
    }
    guard.Write(BytesOf(folder, id), all, kStage, kComponent);
    guard.Write(IndexOf(folder, id), "{\"format\": " + std::to_string(kFormat) + ", \"archive\": " + json::Quote(archive_name) + ", \"toc_sha256\": \"" + toc + "\", \"length\": " +
                std::to_string(archive.length()) + ", \"bytes\": " + std::to_string(all.size()) + ", \"sha256\": \"" + Sha256Hex(std::span<const uint8_t>(all)) +
                "\",\n\"tables\": [" + table_rows + "],\n\"entries\": [" + entry_rows + "]}\n", kStage, kComponent);
    std::printf("note: %s: %zu of %zu files taken, %.1f of %.0f MB\n", archive_name.c_str(), count, entries.size(), double(all.size()) / 1e6, double(archive.length()) / 1e6);
    return id;
}

std::optional<virtual_archive::Archive> Open(const fs::path& folder, const std::string& id) {
    const fs::path file = BytesOf(folder, id);
    if (id.empty() || !Exists(IndexOf(folder, id)) || !Exists(file)) return std::nullopt;
    const auto index = json::Parse(Read(IndexOf(folder, id)));
    if (!index || index->NumberOr("format") != kFormat) return std::nullopt;
    const json::Value *tables = index->Find("tables"), *entries = index->Find("entries");
    if (!tables || !entries || entries->array.empty() || IdOf(index->StringOr("archive"), index->StringOr("toc_sha256")) != id) return std::nullopt;
    const std::string bytes = Read(file);
    if (int64_t(bytes.size()) != index->NumberOr("bytes") || !bytes.starts_with(kMagic) || Sha256Hex(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size())) != index->StringOr("sha256")) return std::nullopt;
    virtual_archive::Archive archive{uint64_t(index->NumberOr("length")), {}};
    for (const auto& [rows, offset, size, at] : {std::tuple(tables, 0, 1, 2), std::tuple(entries, 1, 2, 4)}) {
        for (const json::Value& row : rows->array) {
            if (row.array.size() != size_t(at + 1)) return std::nullopt;
            if (!row.array[size_t(at)].IsNumber()) continue;
            const uint64_t from = uint64_t(row.array[size_t(at)].number), length = uint64_t(row.array[size_t(size)].number);
            if (from > bytes.size() || length > bytes.size() - from) return std::nullopt;
            archive.parts.push_back({uint64_t(row.array[size_t(offset)].number), length, file, from, {}});
        }
    }
    CpkArchive read;
    virtual_archive::Stream stream(std::make_shared<const virtual_archive::Archive>(archive));
    if (!read.OpenStream(stream) || Sha256Hex(std::span<const uint8_t>(read.StoredToc())) != index->StringOr("toc_sha256")) return std::nullopt;
    return archive;
}

fs::path ReferenceTo(const fs::path& updates, const std::string& build_key, const std::string& archive_name) { return updates / build_key / (archive_name + ".json"); }

std::string Referred(const fs::path& reference) {
    const auto held = Exists(reference) ? json::Parse(Read(reference)) : std::nullopt;
    return held && held->NumberOr("format") == kFormat ? held->StringOr("pack") : std::string();
}

void Refer(storage::Guard& guard, const fs::path& reference, const std::string& id) {
    guard.Write(reference, "{\"format\": " + std::to_string(kFormat) + ", \"pack\": " + json::Quote(id) + "}\n", kStage, kComponent);
}

bool RemoveFormat2(const fs::path& folder) {
    using installfs::EntryKind;
    installfs::FsError error;
    std::vector<fs::path> names;
    if (installfs::KindOf(folder) != EntryKind::kFolder || !installfs::ListNames(folder, names, error)) return false;
    const auto index = Exists(folder / "index.json") ? json::Parse(Read(folder / "index.json")) : std::nullopt;
    const json::Value* entries = index && index->NumberOr("format") == 2 ? index->Find("entries") : nullptr;
    if (!entries) return false;
    std::set<std::string> known{"index.json"};
    for (const json::Value& entry : entries->array) {
        if (entry.array.size() == 5 && IsNumbered(entry.array[3].string)) known.insert(entry.array[3].string);
    }
    std::error_code ec;
    for (const fs::path& name : names) {
        if (!known.contains(Utf8(name)) || installfs::KindOf(folder / name) != EntryKind::kFile || fs::hard_link_count(installfs::Extended(folder / name), ec) != 1) return false;
    }
    // The index goes last, so that a removal that is cut short is still known for what it is.
    std::ranges::partition(names, [](const fs::path& name) { return name != "index.json"; });
    for (const fs::path& name : names) {
        if (!installfs::RemoveTree(folder / name, error)) return false;
    }
    return installfs::RemoveEmptyFolder(folder, error);
}

} // namespace packs
