// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/elf_info.h"
#include "common/error.h"
#include "common/io_file.h"
#include "common/thread.h"
#include "core/emulator_settings.h"

#include "video_core/cache_files.h"
#include "video_core/cache_request_queue.h"
#include "video_core/cache_storage.h"
#include "video_core/pipeline_cache_policy.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"

#include <miniz.h>

#include <chrono>
#include <functional>
#include <mutex>
#include <string_view>
#include <thread>

namespace {

// Never destroyed: the IO thread may outlive this file's statics.
Storage::RequestQueue& requests = *new Storage::RequestQueue;
constexpr std::chrono::milliseconds CloseDrain{2000};

struct ErrorRecord {
    std::mutex mutex;
    Storage::DataBase::FileErrors errors;
};
ErrorRecord& error_record = *new ErrorRecord; // like `requests`

mz_zip_archive zip_ar{};
bool ar_is_read_only{true};

} // namespace

namespace Storage {

void ProcessIO() {
    Common::SetCurrentThreadName("shadPS4:PipelineCacheIO");
    if (const auto undone = requests.Run()) {
        LOG_WARNING(Render, "Pipeline cache: {} pending writes or removals were left undone at exit", undone);
    }
}

constexpr std::string GetBlobFileExtension(BlobType type) {
    switch (type) {
    case BlobType::ShaderMeta: {
        return "meta";
    }
    case BlobType::ShaderBinary: {
        return "spv";
    }
    case BlobType::PipelineKey: {
        return "key";
    }
    case BlobType::ShaderProfile: {
        return "bin";
    }
    default:
        UNREACHABLE();
    }
}

namespace {

LoadState Check(std::vector<u8>& bytes) {
    using PipelineCachePolicy::BlobState;
    if (PipelineCachePolicy::Unseal(bytes) != BlobState::Corrupt) {
        return LoadState::Loaded;
    }
    bytes.clear();
    return LoadState::Corrupt;
}

void ReportFileError(const char* action, const std::filesystem::path& path, const std::error_code& error) {
    auto reason = Common::NativeErrorToString(error.value());
    while (!reason.empty() && std::string_view{" .\r\n"}.contains(reason.back())) {
        reason.pop_back();
    }
    auto text = fmt::format("could not {} {}: error {}, {}", action, path.filename().string(), error.value(),
                            reason);
    LOG_WARNING(Render, "Pipeline cache: {}", text);
    std::scoped_lock lock{error_record.mutex};
    ++error_record.errors.count;
    error_record.errors.last = std::move(text);
}

void RemoveBlob(const std::filesystem::path& path) {
    if (const auto error = PipelineCacheFiles::RemoveFile(path)) {
        ReportFileError("remove", path, error);
    }
}

LoadState ReadBlob(const std::filesystem::path& path, std::vector<u8>& bytes) {
    if (const auto error = PipelineCacheFiles::ReadWholeFile(path, bytes)) {
        if (PipelineCacheFiles::IsMissing(error)) {
            return LoadState::Missing;
        }
        ReportFileError("read", path, error);
        return LoadState::Unreadable;
    }
    return Check(bytes);
}

void DropCorrupt(const std::filesystem::path& path) {
    LOG_WARNING(Render, "Pipeline cache: discarded corrupt entry {}", path.filename().string());
    // Read again there: a save queued before this may have replaced it.
    requests.Submit([path] {
        std::vector<u8> bytes;
        if (ReadBlob(path, bytes) == LoadState::Corrupt) {
            RemoveBlob(path);
        }
    });
}

} // namespace

void DataBase::Open() {
    if (opened) {
        return;
    }

    const auto& game_info = Common::ElfInfo::Instance();

    using namespace Common::FS;
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_zero_struct(&zip_ar);

        cache_path = GetUserPath(PathType::CacheDir) /
                     std::filesystem::path{game_info.GameSerial()}.replace_extension(".zip");

        if (!mz_zip_reader_init_file(&zip_ar, cache_path.string().c_str(),
                                     MZ_ZIP_FLAG_READ_ALLOW_WRITING) ||
            !mz_zip_validate_archive(&zip_ar, 0)) {
            LOG_INFO(Render, "Cache archive {} is not found or archive is corrupted",
                     cache_path.string().c_str());
            mz_zip_reader_end(&zip_ar);
            mz_zip_writer_init_file(&zip_ar, cache_path.string().c_str(), 0);
        }
    } else {
        cache_path = PipelineCacheFiles::LongPath(GetUserPath(PathType::CacheDir) / game_info.GameSerial());
        std::error_code error;
        std::filesystem::create_directories(cache_path, error);
        if (error) {
            LOG_WARNING(Render, "Pipeline cache: its folder cannot be created: {}", error.message());
        }
        PipelineCacheFiles::RemoveLeftoverTemps(cache_path);
    }

    requests.Open();
    io_worker = std::jthread{ProcessIO};
    opened = true;
}

DataBase::~DataBase() {
    Close();
}

void DataBase::Close() {
    if (!IsOpened()) {
        return;
    }

    requests.Close(CloseDrain);
    io_worker.join();

    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_writer_finalize_archive(&zip_ar);
        mz_zip_writer_end(&zip_ar);
    }

    opened = false;
    LOG_INFO(Render, "Cache dumped");
}

template <typename T>
bool WriteVector(const BlobType type, std::filesystem::path&& path, std::vector<T>&& v) {
    path.replace_extension(GetBlobFileExtension(type));
    std::vector<u8> bytes(v.size() * sizeof(T));
    std::memcpy(bytes.data(), v.data(), bytes.size());
    PipelineCachePolicy::Seal(bytes);
    return requests.Submit([path = std::move(path), bytes = std::move(bytes)] {
        if (EmulatorSettings.IsPipelineCacheArchived()) {
            ASSERT_MSG(!ar_is_read_only,
                       "The archive is read-only. Did you forget to call `FinishPreload`?");
            if (!mz_zip_writer_add_mem(&zip_ar, path.string().c_str(), bytes.data(), bytes.size(),
                                       MZ_BEST_COMPRESSION)) {
                LOG_ERROR(Render, "Failed to add {} to the archive", path.string().c_str());
            }
        } else if (const auto error = PipelineCacheFiles::WriteFileAtomically(path, bytes)) {
            ReportFileError("write", path, error);
        }
    });
}

template <typename T>
LoadState LoadVector(BlobType type, std::filesystem::path& path, std::vector<T>& v) {
    v.clear();
    path.replace_extension(GetBlobFileExtension(type));
    std::vector<u8> bytes;
    LoadState read;
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        const int index = mz_zip_reader_locate_file(&zip_ar, path.string().c_str(), nullptr, 0);
        if (index < 0) {
            LOG_WARNING(Render, "File {} is not found in the archive", path.string().c_str());
            return LoadState::Missing;
        }
        mz_zip_archive_file_stat stat{};
        mz_zip_reader_file_stat(&zip_ar, index, &stat);
        bytes.resize(stat.m_uncomp_size);
        mz_zip_reader_extract_to_mem(&zip_ar, index, bytes.data(), bytes.size(), 0);
        read = Check(bytes);
    } else {
        read = ReadBlob(path, bytes);
    }
    if (read == LoadState::Corrupt) {
        DropCorrupt(path);
        return read;
    }
    if (bytes.size() % sizeof(T) != 0) {
        LOG_WARNING(Render, "Pipeline cache: {} has an invalid size", path.filename().string());
        return LoadState::Corrupt;
    }
    v.resize(bytes.size() / sizeof(T));
    std::memcpy(v.data(), bytes.data(), bytes.size());
    return read;
}

bool DataBase::Save(BlobType type, const std::string& name, std::vector<u8>&& data) {
    if (!opened) {
        return false;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return WriteVector(type, std::move(path), std::move(data));
}

bool DataBase::Save(BlobType type, const std::string& name, std::vector<u32>&& data) {
    if (!opened) {
        return false;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return WriteVector(type, std::move(path), std::move(data));
}

LoadState DataBase::Load(BlobType type, const std::string& name, std::vector<u8>& data) {
    if (!opened) {
        return LoadState::Missing;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return LoadVector(type, path, data);
}

LoadState DataBase::Load(BlobType type, const std::string& name, std::vector<u32>& data) {
    if (!opened) {
        return LoadState::Missing;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return LoadVector(type, path, data);
}

void DataBase::Remove(BlobType type, const std::string& name) {
    if (!opened || EmulatorSettings.IsPipelineCacheArchived()) {
        return;
    }
    auto path = cache_path / name;
    path.replace_extension(GetBlobFileExtension(type));
    requests.Submit([path = std::move(path)] { RemoveBlob(path); });
}

size_t DataBase::CountBlobs(BlobType type) {
    const auto& ext = GetBlobFileExtension(type);
    size_t count = 0;
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        const auto num_files = mz_zip_reader_get_num_files(&zip_ar);
        for (int index = 0; index < num_files; ++index) {
            std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> file_name{};
            mz_zip_reader_get_filename(&zip_ar, index, file_name.data(), file_name.size());
            count += std::string{file_name.data()}.ends_with(ext);
        }
        return count;
    }
    std::error_code error;
    for (std::filesystem::directory_iterator it{cache_path, error}, end; !error && it != end;
         it.increment(error)) {
        count += it->path().extension().string().ends_with(ext);
    }
    return count;
}

size_t DataBase::PendingRequests() const {
    return requests.Pending();
}

DataBase::FileErrors DataBase::GetFileErrors() {
    std::scoped_lock lock{error_record.mutex};
    return error_record.errors;
}

bool DataBase::ConcurrentReads() const {
    return !EmulatorSettings.IsPipelineCacheArchived();
}

void DataBase::ForEachBlob(
    BlobType type, const std::function<void(const std::string& name, std::vector<u8>&& data)>& func,
    const std::function<bool()>& stop) {
    const auto& ext = GetBlobFileExtension(type);
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        const auto num_files = mz_zip_reader_get_num_files(&zip_ar);
        for (int index = 0; index < num_files; ++index) {
            std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> file_name{};
            file_name.fill(0);
            mz_zip_reader_get_filename(&zip_ar, index, file_name.data(), file_name.size());
            if (std::string{file_name.data()}.ends_with(ext)) {
                mz_zip_archive_file_stat stat{};
                mz_zip_reader_file_stat(&zip_ar, index, &stat);
                std::vector<u8> data(stat.m_uncomp_size);
                mz_zip_reader_extract_to_mem(&zip_ar, index, data.data(), data.size(), 0);
                if (Check(data) != LoadState::Corrupt) {
                    func(std::filesystem::path{file_name.data()}.stem().string(), std::move(data));
                }
            }
        }
    } else {
        std::error_code error;
        for (std::filesystem::directory_iterator it{cache_path, error}, end; !error && it != end;
             it.increment(error)) {
            if (stop && stop()) {
                return;
            }
            const auto& path = it->path();
            if (!path.extension().string().ends_with(ext)) {
                continue;
            }
            std::vector<u8> data;
            const auto read = ReadBlob(path, data);
            if (read == LoadState::Corrupt) {
                DropCorrupt(path);
            }
            // An entry that cannot be used is still handed over, empty, so that it is counted.
            func(path.stem().string(), std::move(data));
        }
    }
}

void DataBase::Clear() {
    if (!opened || EmulatorSettings.IsPipelineCacheArchived()) {
        return;
    }
    std::error_code ec;
    u64 removed = 0;
    for (std::filesystem::directory_iterator it{cache_path, ec}, end; !ec && it != end;
         it.increment(ec)) {
        std::error_code entry_error;
        if (!it->is_regular_file(entry_error)) {
            continue;
        }
        if (const auto error = PipelineCacheFiles::RemoveFile(it->path())) {
            ReportFileError("remove", it->path(), error);
        } else {
            ++removed;
        }
    }
    LOG_WARNING(Render, "Pipeline cache cleared ({} files): it is rebuilt for this build", removed);
}

void DataBase::FinishPreload() {
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_writer_init_from_reader(&zip_ar, cache_path.string().c_str());
        ar_is_read_only = false;
    }
}

} // namespace Storage
