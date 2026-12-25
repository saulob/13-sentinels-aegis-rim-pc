// The desktop's folder window. TRG's own returns a path in a MAX_PATH buffer on Windows, so that one is replaced here.
#pragma once

#include <string>

#ifdef _WIN32
struct IShellItem;
#endif

namespace tsr {

struct FolderChoice {
    std::string folder;  // UTF-8, the full path; empty when nothing was chosen
    std::string problem; // for the log: why the window gave no folder although the player did not cancel it
};

FolderChoice BrowseForGameFolder(const std::string& title);

#ifdef _WIN32
FolderChoice FolderOfShellItem(IShellItem& item);
#endif

} // namespace tsr
