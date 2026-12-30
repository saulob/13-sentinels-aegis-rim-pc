// A file of the game that is made when it is first read, since the redrawn textures together are too large to be kept in
// memory. The ones read last are kept.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace tsr::mods {

class GeneratedFile {
public:
    using Make = std::function<std::vector<uint8_t>()>;

    GeneratedFile(uint64_t size, Make make) : size_(size), make_(std::move(make)) {}
    ~GeneratedFile();
    GeneratedFile(const GeneratedFile&) = delete;
    GeneratedFile& operator=(const GeneratedFile&) = delete;

    uint64_t size() const { return size_; }
    // On any thread. False when the range is outside the file or the file cannot be made with its size.
    bool Read(uint64_t offset, void* out, uint64_t size) const;

    static constexpr size_t kKeptBytes = size_t(64) << 20;
    static size_t KeptBytes(); // now
    struct Totals {
        uint64_t made = 0, made_bytes = 0, reads = 0;
    };
    static Totals SinceStart(); // of every file

private:
    const uint64_t size_;
    const Make make_;
};

} // namespace tsr::mods
