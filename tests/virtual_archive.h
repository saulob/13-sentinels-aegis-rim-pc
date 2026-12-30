// An archive put together from parts of files that are only read. Nothing is copied: a part names its bytes in a file, and what
// no part covers is a hole that cannot be read.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <istream>
#include <map>
#include <memory>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <vector>

#include "cpk_patch.h"
#include "file_overlay.h"
#include "utf8.h"

namespace virtual_archive {

namespace fs = std::filesystem;

inline uint64_t bytes_read = 0; // out of the parts' files

struct Part {
    uint64_t offset = 0, size = 0;
    fs::path file;            // empty: `data` has the bytes
    uint64_t file_offset = 0;
    std::vector<uint8_t> data;
};

struct Archive {
    uint64_t length = 0;
    std::vector<Part> parts; // a later one lies over an earlier one

    bool Covers(uint64_t offset, uint64_t size) const {
        while (size) {
            uint64_t reached = offset;
            for (const Part& part : parts) {
                if (part.offset <= offset && offset < part.offset + part.size) reached = std::max(reached, part.offset + part.size);
            }
            if (reached == offset) return false;
            size -= std::min(size, reached - offset);
            offset = reached;
        }
        return true;
    }

    // False when a byte of it is in a hole or cannot be read.
    bool Read(uint64_t offset, uint8_t* out, uint64_t size) const {
        if (!Covers(offset, size)) return false;
        for (const Part& part : parts) {
            const uint64_t from = std::max(offset, part.offset), to = std::min(offset + size, part.offset + part.size);
            if (from >= to) continue;
            if (part.file.empty()) {
                std::copy_n(part.data.begin() + std::ptrdiff_t(from - part.offset), to - from, out + (from - offset));
                continue;
            }
            std::ifstream in(part.file, std::ios::binary);
            in.seekg(std::streamoff(part.file_offset + (from - part.offset)));
            in.read(reinterpret_cast<char*>(out + (from - offset)), std::streamsize(to - from));
            if (in.gcount() != std::streamsize(to - from)) return false;
            bytes_read += to - from;
        }
        return true;
    }

    // For runtime_file_overlay over an empty file. `files` keeps the names the patches point at.
    std::vector<RuntimeFilePatch> Patches(std::vector<std::string>& files) const {
        std::vector<RuntimeFilePatch> patches;
        files.reserve(files.size() + parts.size());
        for (const Part& part : parts) {
            const char* name = nullptr;
            if (!part.file.empty()) {
                const std::string own = tsr::Utf8(part.file);
                if (files.empty() || files.back() != own) files.push_back(own);
                name = files.back().c_str();
            }
            patches.push_back({part.offset, part.size, name ? nullptr : part.data.data(), name, part.file_offset, nullptr, nullptr});
        }
        return patches;
    }
};

class Buffer final : public std::streambuf {
public:
    explicit Buffer(std::shared_ptr<const Archive> archive) : archive_(std::move(archive)) {}

protected:
    int_type underflow() override {
        at_ += uint64_t(egptr() - eback());
        setg(nullptr, nullptr, nullptr);
        for (uint64_t size = std::min<uint64_t>(kBlock, archive_->length - std::min(at_, archive_->length)); size; size /= 2) {
            block_.resize(size_t(size));
            if (!archive_->Read(at_, reinterpret_cast<uint8_t*>(block_.data()), size)) continue; // it may end in a hole
            setg(block_.data(), block_.data(), block_.data() + size);
            return traits_type::to_int_type(block_[0]);
        }
        return traits_type::eof();
    }
    std::streamsize xsgetn(char* out, std::streamsize count) override {
        const uint64_t from = at_ + uint64_t(gptr() - eback());
        const uint64_t size = std::min<uint64_t>(uint64_t(count), archive_->length - std::min(from, archive_->length));
        if (!size || !archive_->Read(from, reinterpret_cast<uint8_t*>(out), size)) return std::streambuf::xsgetn(out, count);
        Move(from + size);
        return std::streamsize(size);
    }
    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
        const int64_t base = from == std::ios_base::beg ? 0 : from == std::ios_base::end ? int64_t(archive_->length) : int64_t(at_) + (gptr() - eback());
        return seekpos(pos_type(base + offset), std::ios_base::in);
    }
    pos_type seekpos(pos_type to, std::ios_base::openmode) override {
        if (int64_t(to) < 0 || uint64_t(int64_t(to)) > archive_->length) return pos_type(off_type(-1));
        Move(uint64_t(int64_t(to)));
        return to;
    }

private:
    static constexpr uint64_t kBlock = 1u << 16;
    void Move(uint64_t to) {
        at_ = to;
        setg(nullptr, nullptr, nullptr);
    }
    std::shared_ptr<const Archive> archive_;
    uint64_t at_ = 0; // of the block's first byte
    std::vector<char> block_;
};

class Stream final : public std::istream {
public:
    explicit Stream(std::shared_ptr<const Archive> archive) : std::istream(nullptr), buffer_(std::move(archive)) { rdbuf(&buffer_); }

private:
    Buffer buffer_;
};

// An installed game's archive as it was before the port put icons into it: the file's own bytes with its first tables over them.
inline Archive OfInstalled(const fs::path& file) {
    tsr::CpkArchive original;
    std::string why;
    if (!original.OpenOriginal(file, &why)) throw std::runtime_error(tsr::Utf8(file.filename()) + ": " + why);
    const auto tables = tsr::PlaceEntries(original, {}, &why);
    if (!tables) throw std::runtime_error(tsr::Utf8(file.filename()) + ": " + why);
    Archive archive{original.length(), {}};
    archive.parts.push_back({0, original.length(), file, 0, {}});
    for (const auto& [offset, bytes] : tables->tables) archive.parts.push_back({offset, bytes.size(), {}, 0, bytes});
    return archive;
}

// A game folder of empty files whose archives are read from their parts while this lives.
class Folder {
public:
    Folder(fs::path root, std::map<std::string, Archive> archives) : root_(std::move(root)) {
        fs::create_directories(root_);
        for (auto& [name, archive] : archives) {
            if (!std::ofstream(root_ / name, std::ios::binary)) throw std::runtime_error("cannot write in the work folder");
            archives_[name] = std::make_shared<const Archive>(std::move(archive));
        }
        tsr::UseArchivesForTests([this](const fs::path& file) -> std::unique_ptr<std::istream> {
            const Archive* const own = Find(file);
            return own ? std::make_unique<Stream>(archives_.at(tsr::Utf8(file.filename()))) : nullptr;
        });
    }
    ~Folder() { tsr::UseArchivesForTests({}); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    const fs::path& root() const { return root_; }
    const Archive* Find(const fs::path& file) const {
        const auto held = file.parent_path() == root_ ? archives_.find(tsr::Utf8(file.filename())) : archives_.end();
        return held == archives_.end() ? nullptr : held->second.get();
    }
    const std::map<std::string, std::shared_ptr<const Archive>>& archives() const { return archives_; }

    // Lays `patches` over the archive's own parts; the file layer adds nothing of its own to an empty file.
    int Lay(const std::string& name, uint64_t length, const RuntimeFilePatch* patches, size_t count) const {
        std::vector<std::string> files;
        std::vector<RuntimeFilePatch> all = archives_.at(name)->Patches(files);
        all.insert(all.end(), patches, patches + count);
        return runtime_file_overlay(("/app0/" + name).c_str(), length, all.data(), all.size());
    }

private:
    fs::path root_;
    std::map<std::string, std::shared_ptr<const Archive>> archives_;
};

} // namespace virtual_archive
