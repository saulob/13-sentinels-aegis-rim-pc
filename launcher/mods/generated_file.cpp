#include "mods/generated_file.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <list>
#include <memory>
#include <mutex>

namespace tsr::mods {
namespace {

struct Kept {
    const GeneratedFile* file;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
};

// Never destroyed: the game's threads read while the process exits.
std::mutex& mutex = *new std::mutex;
std::list<Kept>& kept = *new std::list<Kept>; // the one read last is first
std::atomic<uint64_t> made_files{0}, made_bytes{0}, reads{0};

size_t TotalBytes() {
    size_t total = 0;
    for (const Kept& entry : kept) total += entry.bytes->size();
    return total;
}

} // namespace

GeneratedFile::~GeneratedFile() {
    const std::lock_guard lock(mutex);
    kept.remove_if([&](const Kept& entry) { return entry.file == this; });
}

bool GeneratedFile::Read(uint64_t offset, void* out, uint64_t size) const {
    if (offset > size_ || size > size_ - offset) return false;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    {
        const std::lock_guard lock(mutex);
        const auto found = std::find_if(kept.begin(), kept.end(), [&](const Kept& entry) { return entry.file == this; });
        if (found != kept.end()) {
            kept.splice(kept.begin(), kept, found);
        } else {
            try {
                auto made = std::make_shared<const std::vector<uint8_t>>(make_());
                if (made->size() != size_) return false;
                ++made_files;
                made_bytes += made->size();
                kept.push_front({this, std::move(made)});
            } catch (const std::exception&) {
                return false;
            }
            while (kept.size() > 1 && TotalBytes() > kKeptBytes) kept.pop_back();
        }
        bytes = kept.front().bytes;
    }
    ++reads;
    std::memcpy(out, bytes->data() + offset, size_t(size));
    return true;
}

GeneratedFile::Totals GeneratedFile::SinceStart() { return {made_files, made_bytes, reads}; }

size_t GeneratedFile::KeptBytes() {
    const std::lock_guard lock(mutex);
    return TotalBytes();
}

} // namespace tsr::mods
