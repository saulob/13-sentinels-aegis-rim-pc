#pragma once

#include <algorithm>
#include <cstdint>
#include <streambuf>
#include <string>
#include <utility>
#include <vector>

#include "build_diagnostics.h"

namespace tsr {

// A file of a game source as a stream, for the archive reader.
class SourceStreamBuffer final : public std::streambuf {
public:
    SourceStreamBuffer(const GameSource& source, std::string path, uint64_t size) : source_(source), path_(std::move(path)), size_(size) {}

protected:
    int_type underflow() override {
        constexpr uint64_t kBlock = 64u << 10;
        const uint64_t next = start_ + static_cast<uint64_t>(egptr() - eback());
        if (next >= size_) {
            return traits_type::eof();
        }
        std::vector<uint8_t> block;
        if (!source_.ReadRange(path_, next, static_cast<size_t>(std::min(kBlock, size_ - next)), block) || block.empty()) {
            return traits_type::eof();
        }
        block_ = std::move(block);
        start_ = next;
        char* data = reinterpret_cast<char*>(block_.data());
        setg(data, data, data + block_.size());
        return traits_type::to_int_type(*gptr());
    }

    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
        const off_type here = static_cast<off_type>(start_) + (gptr() - eback());
        const off_type base = from == std::ios_base::beg ? 0 : from == std::ios_base::cur ? here : static_cast<off_type>(size_);
        const off_type target = base + offset;
        if (target < 0 || target > static_cast<off_type>(size_)) {
            return pos_type(off_type(-1));
        }
        if (target != here) {
            start_ = static_cast<uint64_t>(target);
            setg(nullptr, nullptr, nullptr);
        }
        return pos_type(target);
    }

    pos_type seekpos(pos_type position, std::ios_base::openmode which) override {
        return seekoff(off_type(position), std::ios_base::beg, which);
    }

private:
    const GameSource& source_;
    std::string path_;
    uint64_t size_, start_ = 0;
    std::vector<uint8_t> block_;
};

} // namespace tsr
