// The few parts of a game archive that the translation's tests and tools read, as the archive stores them: its tables, texts,
// scripts, fonts and a sample of the rest. One pack per archive, named by its table of contents, however many versions use it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cpk_patch.h"
#include "storage_guard.h"
#include "virtual_archive.h"

namespace packs {

inline constexpr int64_t kFormat = 3; // tools/localization/game.py reads it

using ReadStored = std::function<bool(uint64_t offset, uint64_t size, std::vector<uint8_t>& bytes)>;

std::string Lower(std::string text);
// Whether a file of an archive is taken although no tool needs it, to compare it with what the game reads.
bool IsSampled(size_t index, size_t count, uint64_t size);

// ROBO_PATCH_US-067c56d7196ea396
std::string IdOf(const std::string& archive, const std::string& toc_sha256);
// Writes the bytes first and the index last. The result is the pack's id.
std::string Make(storage::Guard& guard, const std::filesystem::path& folder, const std::string& archive_name, const tsr::CpkArchive& archive, const ReadStored& read);
// Nothing unless every byte is as it was taken.
std::optional<virtual_archive::Archive> Open(const std::filesystem::path& folder, const std::string& id);

// <version>/<archive>.json names the pack that stands for a version's archive.
std::filesystem::path ReferenceTo(const std::filesystem::path& updates, const std::string& build_key, const std::string& archive_name);
std::string Referred(const std::filesystem::path& reference); // empty when it names none
void Refer(storage::Guard& guard, const std::filesystem::path& reference, const std::string& id);

// Deletes a folder of unpacked files as format 2 of these tests left it. Anything else in it, or a link, keeps it whole.
bool RemoveFormat2(const std::filesystem::path& folder);

} // namespace packs
