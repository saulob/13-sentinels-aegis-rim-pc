#include "atrac9_samples.h"

#include <algorithm>
#include <cstring>
#include <set>

#include "real_files.h"

namespace {
using namespace tsr;

uint32_t Number(const std::vector<uint8_t>& bytes, size_t at, size_t length) {
    uint32_t value = 0;
    for (size_t i = 0; i < length && at + i < bytes.size(); ++i) value |= static_cast<uint32_t>(bytes[at + i]) << (8 * i);
    return value;
}

// The first stream of a CRI sound bank: the AFS2 table of offsets, then RIFF files one after another.
std::vector<uint8_t> FirstStream(const GameSource& source, const std::string& archive, const CpkEntry& bank) {
    constexpr size_t kTable = 1u << 20;
    std::vector<uint8_t> head, stream;
    if (bank.compressed() || !source.ReadRange(archive, bank.offset, std::min<size_t>(kTable, bank.size), head)) return {};
    static constexpr char kMagic[] = {'A', 'F', 'S', '2'};
    const size_t table = static_cast<size_t>(std::search(head.begin(), head.end(), std::begin(kMagic), std::end(kMagic)) - head.begin());
    if (table + 16 > head.size()) return {};
    const uint32_t offset_size = head[table + 5], id_size = Number(head, table + 6, 2), count = Number(head, table + 8, 4);
    const uint32_t align = Number(head, table + 12, 2);
    if (!align || offset_size > 4 || count > 100'000) return {};
    const uint32_t offset = Number(head, table + 16 + size_t(count) * id_size, offset_size);
    const uint64_t at = bank.offset + table + (uint64_t(offset) + align - 1) / align * align;
    if (at + 8 > bank.offset + bank.size || !source.ReadRange(archive, at, 8, head) || head.size() != 8 || std::memcmp(head.data(), "RIFF", 4)) return {};
    const uint64_t size = uint64_t(Number(head, 4, 4)) + 8;
    if (at + size > bank.offset + bank.size || !source.ReadRange(archive, at, static_cast<size_t>(size), stream) || stream.size() != size) return {};
    return stream;
}

void Tell(const GameBuild& build, const GameSource& source, Atrac9SampleSeen seen) {
    std::set<std::string> told;
    for (const SourceEntry& file : source.Files()) {
        if (!file.path.ends_with(".CPK")) continue;
        SourceStreamBuffer buffer(source, file.path, file.size);
        std::istream stream(&buffer);
        CpkArchive archive;
        if (!archive.OpenStream(stream)) continue;
        for (const char* bank : {"Sound/voice.awb", "Sound/bgm.acb", "Sound/se_adventure.acb"}) {
            const CpkEntry* const entry = archive.Find(bank);
            const std::vector<uint8_t> bytes = entry ? FirstStream(source, file.path, *entry) : std::vector<uint8_t>();
            const std::string sha256 = Sha256Hex(std::span<const uint8_t>(bytes));
            if (bytes.empty() || !told.insert(sha256).second) continue;
            const std::string key = BuildKey(build);
            const Atrac9Sample sample{key.c_str(), bank, sha256.c_str(), bytes.data(), bytes.size()};
            seen(&sample);
        }
    }
}
} // namespace

void atrac9_samples(Atrac9SampleSeen seen, void (*missing)(const char* build)) {
    for (const GameBuild& build : SupportedBuilds()) {
        const auto games = realfiles::LayeredGames(build);
        const std::filesystem::path folder = realfiles::PreparedGames() / build.folder;
        std::error_code ec;
        if (!games.empty()) Tell(build, *games.front(), seen);
        else if (std::filesystem::exists(folder / "eboot.bin", ec)) Tell(build, *OpenFolderSource(folder), seen);
        else missing(BuildKey(build).c_str());
    }
}
