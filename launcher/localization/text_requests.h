// The texts the running game asked its tables for and gave to an element of the screen (src/text_watch.h), for the log.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "text_watch.h"

namespace tsr::localization {

struct RequestedTable {
    std::string path;
    uint32_t bytes = 0, records = 0; // of its head
    std::vector<bool> translated;    // by record; empty for a table the translation left alone
};
// The two numbers of a table's head; false for anything else.
bool ReadTableHead(const std::vector<uint8_t>& table, RequestedTable& out);

class TextRequests {
public:
    // Tables with the same head cannot be told apart and are left out.
    explicit TextRequests(std::vector<RequestedTable> tables);
    const TextWatchList* list() const { return &list_; }
    size_t indistinct() const { return indistinct_; }

    struct Counts {
        uint64_t asked = 0, given = 0, untranslated = 0; // different records; `asked` has the given ones too
        uint64_t unknown = 0;                            // requests of other tables
    };
    Counts Count() const;

    struct Asked {
        std::string path, asked, given; // "0-3,7"
    };
    std::vector<Asked> Ranges() const; // tables that were asked, at most kRanges ranges in one item
    static constexpr size_t kRanges = 12; // a value of the log has room for them

private:
    bool Has(const std::vector<uint64_t>& bits, uint32_t record) const;

    std::vector<RequestedTable> tables_;
    std::vector<std::vector<uint64_t>> asked_, given_;
    std::vector<TextWatchTable> watched_;
    uint64_t unknown_ = 0;
    size_t indistinct_ = 0;
    TextWatchList list_{};
};

} // namespace tsr::localization
