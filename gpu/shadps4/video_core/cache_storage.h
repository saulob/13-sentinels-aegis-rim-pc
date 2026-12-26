// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/path_util.h"
#include "common/singleton.h"
#include "common/types.h"

#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace Storage {

enum class BlobType : u32 {
    ShaderMeta,
    ShaderBinary,
    PipelineKey,
    ShaderProfile,
};

enum class LoadState { Loaded, Missing, Unreadable, Corrupt };

class DataBase {
public:
    ~DataBase();

    static DataBase& Instance() {
        return *Common::Singleton<DataBase>::Instance();
    }

    void Open();
    void Close();
    [[nodiscard]] bool IsOpened() const {
        return opened;
    }
    void FinishPreload();
    /// tsr: removes every cached blob (an incompatible cache is rebuilt, not ignored).
    void Clear();

    bool Save(BlobType type, const std::string& name, std::vector<u8>&& data);
    bool Save(BlobType type, const std::string& name, std::vector<u32>&& data);

    /// tsr: `data` is empty unless Loaded; a corrupt blob is removed.
    LoadState Load(BlobType type, const std::string& name, std::vector<u8>& data);
    LoadState Load(BlobType type, const std::string& name, std::vector<u32>& data);

    /// tsr: queued behind the pending saves, so it removes what they wrote too.
    void Remove(BlobType type, const std::string& name);

    /// tsr: `name` is the one Remove takes. `stop` returning true ends the walk early (background
    /// warm-up at exit).
    void ForEachBlob(BlobType type,
                     const std::function<void(const std::string& name, std::vector<u8>&& data)>& func,
                     const std::function<bool()>& stop = {});
    /// tsr: blobs are sealed files written beside and renamed into place, so other threads
    /// may read them while the IO thread saves (the zip archive cannot).
    [[nodiscard]] bool ConcurrentReads() const;
    /// tsr: for diagnostics: saves and removals not done yet, and the file operations that failed.
    [[nodiscard]] size_t PendingRequests() const;
    struct FileErrors {
        u32 count{};
        std::string last;
    };
    [[nodiscard]] static FileErrors GetFileErrors();
    /// tsr: number of blobs ForEachBlob visits (the loading screen's total).
    size_t CountBlobs(BlobType type);

private:
    std::jthread io_worker{};
    std::filesystem::path cache_path{};
    bool opened{};
};

} // namespace Storage
