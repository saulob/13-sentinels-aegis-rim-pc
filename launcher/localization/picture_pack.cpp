#include "localization/picture_pack.h"

#include <algorithm>
#include <cstring>

#include <zlib.h>

#include "cpk_patch.h"

namespace tsr::localization {
namespace {

constexpr char kMagic[] = "TSRPIC01";
constexpr size_t kBlock = 16, kHeader = 16;
constexpr uint32_t kMostPlainBytes = 64u << 20;

class PlainReader {
public:
    explicit PlainReader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

    std::span<const uint8_t> Take(size_t size) {
        if (size > bytes_.size()) {
            ok_ = false;
            return {};
        }
        const std::span<const uint8_t> taken = bytes_.first(size);
        bytes_ = bytes_.subspan(size);
        return taken;
    }

    template <typename T>
    T Value() {
        T value{};
        if (const auto taken = Take(sizeof(T)); taken.size() == sizeof(T)) std::memcpy(&value, taken.data(), sizeof(T));
        return value;
    }

    uint32_t Number() {
        uint64_t value = 0;
        for (int shift = 0; shift < 35 && ok_; shift += 7) {
            const uint8_t byte = Value<uint8_t>();
            value |= uint64_t(byte & 127) << shift;
            if (byte < 128) {
                ok_ = ok_ && value <= UINT32_MAX;
                return uint32_t(value);
            }
        }
        ok_ = false;
        return 0;
    }

    bool ok() const { return ok_; }
    bool done() const { return ok_ && bytes_.empty(); }

private:
    std::span<const uint8_t> bytes_;
    bool ok_ = true;
};

std::vector<uint8_t> Inflate(std::span<const uint8_t> bytes) {
    uint32_t size = 0, crc = 0;
    if (bytes.size() < kHeader || std::memcmp(bytes.data(), kMagic, 8) != 0) return {};
    std::memcpy(&size, bytes.data() + 8, 4);
    std::memcpy(&crc, bytes.data() + 12, 4);
    if (!size || size > kMostPlainBytes) return {};
    std::vector<uint8_t> plain(size);
    uLongf written = size;
    const int result = uncompress(plain.data(), &written, bytes.data() + kHeader, uLong(bytes.size() - kHeader));
    if (result != Z_OK || written != size || Crc32(plain) != crc) return {};
    return plain;
}

bool ReadRuns(PlainReader coded, uint32_t count, size_t pool_blocks, PictureTarget& target) {
    uint64_t end = 0;
    int64_t expected = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t offset = end + coded.Number();
        const uint32_t blocks = coded.Number(), step = coded.Number();
        const int64_t first = expected + (step & 1 ? -int64_t(step >> 1) - 1 : int64_t(step >> 1));
        if (!coded.ok() || !blocks || first < 0 || uint64_t(first) + blocks > pool_blocks) return false;
        end = offset + uint64_t(blocks) * kBlock;
        if (end > target.size) return false;
        expected = first + blocks;
        target.runs.push_back({uint32_t(offset), blocks, uint32_t(first)});
    }
    return coded.done();
}

} // namespace

std::optional<PicturePack> ParsePicturePack(std::span<const uint8_t> bytes) {
    const std::vector<uint8_t> plain = Inflate(bytes);
    PlainReader reader(plain);
    PicturePack pack;
    const auto path = reader.Take(reader.Value<uint16_t>());
    pack.path.assign(path.begin(), path.end());
    const uint32_t blocks = reader.Value<uint32_t>();
    const uint16_t targets = reader.Value<uint16_t>();
    const auto pool = reader.Take(size_t(blocks) * kBlock);
    pack.pool.assign(pool.begin(), pool.end());
    for (uint16_t i = 0; i < targets && reader.ok(); ++i) {
        PictureTarget target;
        const uint8_t icons = reader.Value<uint8_t>();
        target.icons = PictureIcons(icons);
        target.size = reader.Value<uint32_t>();
        target.crc_before = reader.Value<uint32_t>();
        target.crc_after = reader.Value<uint32_t>();
        const uint32_t runs = reader.Value<uint32_t>();
        const auto coded = reader.Take(reader.Value<uint32_t>());
        if (!reader.ok() || icons > uint8_t(PictureIcons::kXbox) || !ReadRuns(PlainReader(coded), runs, blocks, target)) return std::nullopt;
        pack.targets.push_back(std::move(target));
    }
    if (!reader.done() || pack.path.empty() || pack.targets.empty()) return std::nullopt;
    return pack;
}

bool RedrawPicture(const PicturePack& pack, PictureIcons icons, std::vector<uint8_t>& file) {
    const uint32_t crc = Crc32(file);
    const auto target = std::find_if(pack.targets.begin(), pack.targets.end(), [&](const PictureTarget& t) {
        return t.icons == icons && t.size == file.size() && t.crc_before == crc;
    });
    if (target == pack.targets.end()) return false;
    std::vector<uint8_t> redrawn = file;
    for (const PictureRun& run : target->runs) std::memcpy(redrawn.data() + run.offset, pack.pool.data() + size_t(run.first) * kBlock, size_t(run.blocks) * kBlock);
    if (Crc32(redrawn) != target->crc_after) return false;
    file = std::move(redrawn);
    return true;
}

} // namespace tsr::localization
