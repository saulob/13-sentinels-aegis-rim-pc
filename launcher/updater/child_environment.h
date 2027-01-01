#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace trg::update {

// A program that outlives this AppImage must not search its mount: anyone can make that folder again once it is gone.
inline std::vector<std::string> EnvironmentOutsideMount(const char* const* environment, const char* app_dir) {
  constexpr std::string_view name = "LD_LIBRARY_PATH=";
  const std::string_view mount = app_dir ? app_dir : "";
  std::vector<std::string> result;
  for (; environment && *environment; ++environment) {
    const std::string_view entry(*environment);
    if (mount.empty() || !entry.starts_with(name)) {
      result.emplace_back(entry);
      continue;
    }
    std::string kept;
    std::string_view rest = entry.substr(name.size());
    while (!rest.empty()) {
      const std::string_view folder = rest.substr(0, rest.find(':'));
      rest.remove_prefix(folder.size() == rest.size() ? rest.size() : folder.size() + 1);
      const bool inside = folder.starts_with(mount) && (folder.size() == mount.size() || folder[mount.size()] == '/');
      if (!folder.empty() && !inside) {
        kept += kept.empty() ? "" : ":";
        kept += folder;
      }
    }
    if (!kept.empty()) {
      result.push_back(std::string(name) + kept);
    }
  }
  return result;
}

#if !defined(_WIN32)
// The LD_LIBRARY_PATH entry this program was started with, when HideMountFromChildren changed it.
inline std::string& HiddenLibraryPath() {
  static std::string entry;
  return entry;
}

// Call before any thread starts. The loader read the variable already: only programs started later see the change.
inline void HideMountFromChildren() {
  const char* const path = std::getenv("LD_LIBRARY_PATH");
  const char* const app_dir = std::getenv("APPDIR");
  if (!path || !app_dir || !*app_dir) {
    return;
  }
  const std::string original = std::string("LD_LIBRARY_PATH=") + path;
  // AppRun names the mount without symbolic links, the runtime as $TMPDIR spells it.
  std::error_code error;
  const std::string resolved = std::filesystem::canonical(app_dir, error).string();
  std::string entry = original;
  for (const std::string& mount : {std::string(app_dir), resolved}) {
    const char* const environment[] = {entry.c_str(), nullptr};
    const std::vector<std::string> outside = EnvironmentOutsideMount(environment, mount.c_str());
    if (outside.empty()) {
      entry.clear();
      break;
    }
    entry = outside.front();
  }
  if (entry == original) {
    return;
  }
  HiddenLibraryPath() = original;
  const std::size_t value = entry.find('=');
  value == std::string::npos ? unsetenv("LD_LIBRARY_PATH") : setenv("LD_LIBRARY_PATH", entry.c_str() + value + 1, 1);
}

// For this same program started again while the mount is still there: it may need the libraries of the mount.
inline std::vector<std::string> EnvironmentInsideMount(const char* const* environment) {
  const std::string& hidden = HiddenLibraryPath();
  std::vector<std::string> result;
  for (; environment && *environment; ++environment) {
    if (hidden.empty() || !std::string_view(*environment).starts_with("LD_LIBRARY_PATH=")) {
      result.emplace_back(*environment);
    }
  }
  if (!hidden.empty()) {
    result.push_back(hidden);
  }
  return result;
}
#endif

}  // namespace trg::update
