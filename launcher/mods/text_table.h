// The game's text tables (fms/*.fms, "FMSB"): numbered UTF-8 records, one zero byte after each. docs/LOCALIZATION.md
// describes the format; tools/localization/fmsb.py reads and writes the same files.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tsr::mods {

// The record count from a table's first 32 bytes, nothing when they are no table's.
std::optional<uint32_t> TextTableRecords(std::span<const uint8_t> head);

// Nothing when the bytes are not exactly one whole table; `error` says why.
std::optional<std::vector<std::string>> ParseTextTable(std::span<const uint8_t> bytes, std::string* error = nullptr);

// The same bytes the game's own tables have for these records; a record must not contain a zero byte.
std::vector<uint8_t> BuildTextTable(std::span<const std::string> records);

// The printf conversions of a record in order ("%d", "%05d", "%%"). The game formats records with its own arguments, so
// replacement text has to keep them.
std::vector<std::string_view> FormatSpecifiers(std::string_view record);

// The first record whose conversions differ between two tables of the same length, nothing when none does.
std::optional<size_t> FirstFormatMismatch(std::span<const std::string> original, std::span<const std::string> replacement);

// `table` renumbered for a game whose table of this path has `records` records, when it is known how the versions differ.
std::optional<std::vector<std::string>> TableForRecordCount(std::string_view path, std::vector<std::string> table, size_t records);

} // namespace tsr::mods
