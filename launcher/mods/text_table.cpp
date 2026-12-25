#include "mods/text_table.h"

#include <algorithm>
#include <cstring>

namespace tsr::mods {
namespace {

constexpr size_t kHeaderSize = 0x20;
constexpr uint8_t kTrailer[16] = {'F', 'E', 'O', 'C', 0, 0, 0, 0, 0x10, 0, 0, 0, 0, 0, 0, 0};
constexpr uint32_t kFormatVersion = 3;
constexpr uint32_t kMostRecords = 1u << 20;

uint32_t Le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void PutLe32(std::vector<uint8_t>& out, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) out[at + size_t(i)] = uint8_t(value >> (8 * i));
}

// A record the USA and Europe 1.01 update inserted into a table of 1.00.
struct InsertedRecord {
    std::string_view path;
    size_t before, after, index;
};
constexpr InsertedRecord kInsertedRecords[] = {{"fms/sysmsg.fms", 878, 879, 45}};

} // namespace

std::optional<uint32_t> TextTableRecords(std::span<const uint8_t> head) {
    if (head.size() < kHeaderSize || std::memcmp(head.data(), "FMSB", 4) != 0 || Le32(head.data() + 8) != kHeaderSize ||
        Le32(head.data() + 0x18) != kFormatVersion) {
        return std::nullopt;
    }
    const uint32_t records = Le32(head.data() + 0x14);
    return records <= kMostRecords ? std::optional(records) : std::nullopt;
}

std::optional<std::vector<std::string>> ParseTextTable(std::span<const uint8_t> bytes, std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = why;
        return std::nullopt;
    };
    const std::optional<uint32_t> count = TextTableRecords(bytes);
    if (!count) return fail("not a text table");
    const uint64_t strings = kHeaderSize + uint64_t(*count) * 8;
    const uint64_t end = uint64_t(Le32(bytes.data() + 4)) + kHeaderSize;
    if (end + sizeof(kTrailer) != bytes.size() || strings > end ||
        std::memcmp(bytes.data() + end, kTrailer, sizeof(kTrailer)) != 0) {
        return fail("the text table is cut off or has bytes after its end");
    }
    if (std::any_of(bytes.begin() + kHeaderSize, bytes.begin() + std::ptrdiff_t(strings), [](uint8_t b) { return b != 0; })) {
        return fail("the text table has fewer records than it says");
    }
    std::vector<std::string> records;
    records.reserve(*count);
    size_t at = size_t(strings);
    for (uint32_t i = 0; i < *count; ++i) {
        const auto stop = std::find(bytes.begin() + std::ptrdiff_t(at), bytes.begin() + std::ptrdiff_t(end), uint8_t(0));
        if (stop == bytes.begin() + std::ptrdiff_t(end)) return fail("the text table has fewer records than it says");
        const size_t next = size_t(stop - bytes.begin());
        records.emplace_back(reinterpret_cast<const char*>(bytes.data() + at), next - at);
        at = next + 1;
    }
    if (end - at >= 16 || std::any_of(bytes.begin() + std::ptrdiff_t(at), bytes.begin() + std::ptrdiff_t(end),
                                      [](uint8_t b) { return b != 0; })) {
        return fail("the text table has more records than it says");
    }
    return records;
}

std::vector<uint8_t> BuildTextTable(std::span<const std::string> records) {
    std::vector<uint8_t> out(kHeaderSize + records.size() * 8);
    std::memcpy(out.data(), "FMSB", 4);
    PutLe32(out, 8, uint32_t(kHeaderSize));
    PutLe32(out, 0x14, uint32_t(records.size()));
    PutLe32(out, 0x18, kFormatVersion);
    for (const std::string& record : records) {
        out.insert(out.end(), record.begin(), record.end());
        out.push_back(0);
    }
    out.resize((out.size() + 15) / 16 * 16);
    PutLe32(out, 4, uint32_t(out.size() - kHeaderSize));
    out.insert(out.end(), std::begin(kTrailer), std::end(kTrailer));
    return out;
}

std::vector<std::string_view> FormatSpecifiers(std::string_view record) {
    const auto digits = [&](size_t at) {
        while (at < record.size() && record[at] >= '0' && record[at] <= '9') ++at;
        return at;
    };
    std::vector<std::string_view> found;
    for (size_t at = record.find('%'); at != std::string_view::npos; at = record.find('%', at)) {
        const size_t start = at++;
        if (at < record.size() && record[at] == '%') {
            found.push_back(record.substr(start, ++at - start));
            continue;
        }
        size_t end = at;
        while (end < record.size() && std::strchr("-+#0", record[end]) && record[end]) ++end;
        end = digits(end);
        if (end < record.size() && record[end] == '.') end = digits(end + 1);
        for (int i = 0; i < 2 && end < record.size() && (record[end] == 'l' || record[end] == 'h'); ++i) ++end;
        if (end < record.size() && record[end] && std::strchr("diouxXcsfFeEgG", record[end])) {
            found.push_back(record.substr(start, end + 1 - start));
            at = end + 1;
        }
    }
    return found;
}

std::optional<size_t> FirstFormatMismatch(std::span<const std::string> original, std::span<const std::string> replacement) {
    for (size_t i = 0; i < std::min(original.size(), replacement.size()); ++i) {
        if (FormatSpecifiers(original[i]) != FormatSpecifiers(replacement[i])) return i;
    }
    return std::nullopt;
}

std::optional<std::vector<std::string>> TableForRecordCount(std::string_view path, std::vector<std::string> table,
                                                            size_t records) {
    if (table.size() == records) return table;
    for (const InsertedRecord& known : kInsertedRecords) {
        if (known.path == path && known.after == table.size() && known.before == records) {
            table.erase(table.begin() + std::ptrdiff_t(known.index));
            return table;
        }
    }
    return std::nullopt;
}

} // namespace tsr::mods
