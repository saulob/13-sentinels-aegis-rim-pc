// The renderer's own cache file code over an operating system that refuses chosen renames. Part of tsr-bugreports01-tests.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <system_error>
#include <vector>

namespace refusing {
/// Asked before each rename, by its target; an error other than 0 refuses it. Windows only: other systems never refuse.
extern std::function<unsigned long(const std::filesystem::path& to)> answer;
std::error_code Write(const std::filesystem::path& file, std::span<const std::uint8_t> bytes);
std::error_code WriteWithoutSettingAside(const std::filesystem::path& file, std::span<const std::uint8_t> bytes);
std::error_code Read(const std::filesystem::path& file, std::vector<std::uint8_t>& bytes);
} // namespace refusing
