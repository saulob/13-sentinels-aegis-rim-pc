#include "localization/text_requests.h"

#include <cstring>
#include <map>
#include <utility>

namespace tsr::localization {
namespace {

constexpr size_t kHead = 32, kBytesAt = 4, kRecordsAt = 0x14;

} // namespace

bool ReadTableHead(const std::vector<uint8_t>& table, RequestedTable& out) {
    if (table.size() < kHead || std::memcmp(table.data(), "FMSB", 4) != 0) return false;
    std::memcpy(&out.bytes, table.data() + kBytesAt, sizeof(out.bytes));
    std::memcpy(&out.records, table.data() + kRecordsAt, sizeof(out.records));
    return out.records != 0 && out.records <= table.size() / 8;
}

TextRequests::TextRequests(std::vector<RequestedTable> tables) {
    std::map<std::pair<uint32_t, uint32_t>, size_t> heads;
    for (const RequestedTable& table : tables) ++heads[{table.bytes, table.records}];
    for (RequestedTable& table : tables) {
        if (heads[{table.bytes, table.records}] == 1) tables_.push_back(std::move(table));
        else ++indistinct_;
    }
    for (const RequestedTable& table : tables_) {
        asked_.emplace_back((size_t(table.records) + 63) / 64);
        given_.emplace_back((size_t(table.records) + 63) / 64);
    }
    for (size_t i = 0; i < tables_.size(); ++i) watched_.push_back({tables_[i].bytes, tables_[i].records, asked_[i].data(), given_[i].data()});
    list_ = {watched_.data(), watched_.size(), &unknown_};
}

bool TextRequests::Has(const std::vector<uint64_t>& bits, uint32_t record) const { return __atomic_load_n(&bits[record / 64], __ATOMIC_RELAXED) >> record % 64 & 1; }

TextRequests::Counts TextRequests::Count() const {
    Counts counts;
    counts.unknown = __atomic_load_n(&unknown_, __ATOMIC_RELAXED);
    for (size_t i = 0; i < tables_.size(); ++i) {
        for (uint32_t record = 0; record < tables_[i].records; ++record) {
            const bool given = Has(given_[i], record);
            if (!given && !Has(asked_[i], record)) continue;
            ++counts.asked;
            counts.given += given;
            const bool translated = record < tables_[i].translated.size() && tables_[i].translated[record];
            counts.untranslated += !translated;
        }
    }
    return counts;
}

std::vector<TextRequests::Asked> TextRequests::Ranges() const {
    std::vector<Asked> found;
    const auto add = [&](const std::string& path, const std::vector<uint64_t>& bits, uint32_t records, std::string Asked::* where) {
        size_t in_item = kRanges;
        for (uint32_t record = 0; record < records; ++record) {
            if (!Has(bits, record)) continue;
            const uint32_t first = record;
            while (record + 1 < records && Has(bits, record + 1)) ++record;
            if (in_item == kRanges) {
                found.push_back({path, {}, {}});
                in_item = 0;
            }
            std::string& text = found.back().*where;
            text += (text.empty() ? "" : ",") + std::to_string(first) + (record == first ? "" : "-" + std::to_string(record));
            ++in_item;
        }
    };
    for (size_t i = 0; i < tables_.size(); ++i) {
        add(tables_[i].path, asked_[i], tables_[i].records, &Asked::asked);
        add(tables_[i].path, given_[i], tables_[i].records, &Asked::given);
    }
    return found;
}

} // namespace tsr::localization
