// Reports 13S-2HFTUB, 13S-YGD8FB and 13S-FHA699, made up: packages whose inner blocks are laid out one by one, the Asian
// versions, and a port folder that shows its state with a failed check. No file here comes from the game.
#pragma once

#include "bugreports03_lab.h"

#include <set>

#include <zlib.h>

namespace repair {

using namespace europe;

inline constexpr char kUsa100[] = "CUSA19610-1.00", kJapan100[] = "CUSA10602-1.00", kAsia100[] = "CUSA18093-1.00";
inline constexpr char kArchive[] = "ROBO_US.CPK";
inline constexpr uint64_t kGiB = 1ull << 30, kChunk = 16ull << 20;
inline const GameBuild& Usa() { return Of(kUsa100); }

// ---------------------------------------------------------------- a watched port ---

inline const char* ThisSystem() {
#ifdef _WIN32
    return "Windows";
#else
    return "Linux";
#endif
}

// The installed, staged and kept folders, without any path of this computer.
inline std::string StateOf(const Port& port) {
    std::string text = std::string("platform: ") + ThisSystem() + "\nstage: " + last_install.stage + "\nreceived: status " +
                       std::to_string(static_cast<int>(last_install.status)) + ", " + last_install.detail + "\n";
    for (const auto& [root, name] : {std::pair(port.roots().prepared, "game/prepared/"), std::pair(port.roots().image, "game/image/")}) {
        std::error_code ec;
        for (fs::directory_iterator it(Long(root), ec), end; !ec && it != end; it.increment(ec)) {
            text += name + Utf8(it->path().filename()) + ": " + std::to_string(ReadTree(it->path()).size()) + " files\n";
        }
    }
    return text + "again: this program with the scenario's number\n";
}

class Site : public Port {
public:
    explicit Site(const GameBuild& build = Usa(), const fs::path& name = "port")
        : Port(name), about_(std::string("installing ") + build.label, [this] { return StateOf(*this); }) {}

private:
    const About about_;
};

inline fs::path Beside(const fs::path& folder, const char* suffix) { return folder.parent_path() / (folder.filename().native() + PathFromUtf8(suffix).native()); }
inline fs::path KeptGame(const Port& port, const GameBuild& build) { return Beside(port.Paths(build).app0, ".kept-files"); }
inline fs::path KeptImage(const Port& port, const GameBuild& build) { return Beside(port.Paths(build).image_dir, ".kept-files"); }

// The build installed from a folder that is gone afterwards.
inline void SetUp(const Port& port, const GameBuild& build, const Files& files) {
    const fs::path source = port.Source("set up", files);
    REQUIRE(Expect(Install(port, kFolder, source, PackageKind::kAny, Replacing()), Status::kInstalled));
    REQUIRE(Holds(port, build, files));
    Remove(source);
}
inline void SetUp(const Port& port, const GameBuild& build = Usa()) { SetUp(port, build, LabGame(build)); }

// The line of the diagnostics that starts with `name`.
inline std::string Line(const InstallResult& result, std::string_view name) {
    for (const std::string& line : result.diagnostics) {
        if (line.starts_with("  " + std::string(name) + ": ")) {
            return line.substr(name.size() + 4);
        }
    }
    return {};
}

// ---------------------------------------------------------------- the Asian versions ---

inline std::string AsiaSfo(std::string_view version, std::string_view app_ver = "01.00") {
    return Sfo({{"APP_VER", std::string(app_ver)},
                {"CATEGORY", "gd"},
                {"CONTENT_ID", Of(kAsia100).content_id},
                {"TITLE", kGameTitle},
                {"TITLE_ID", "CUSA18093"},
                {"VERSION", std::string(version)}});
}
// The supported VERSION 01.01 is its lab game. Another one has an executable of its own and the Korean archive.
inline Files Asia(std::string_view version) {
    const GameBuild& supported = Of(kAsia100);
    if (version == "01.01") {
        return LabGame(supported);
    }
    const Files modules = version == "01.00" ? LabModules(Of(kJapan100)) : Files();
    return Overlay(WithEboot(LabGame(supported), Pack(MakeSpec("Asian VERSION " + std::string(version), kSdk, false)).file),
                   Overlay(modules, {{"sce_sys/param.sfo", AsiaSfo(version)}, {"ROBO_KO.CPK", GameFile("ROBO_KO.CPK", "CUSA18093")}}));
}

// ---------------------------------------------------------------- crafted packages ---

inline std::string Noise(size_t size, uint32_t seed) {
    std::string bytes(size, '\0');
    uint64_t state = seed * 0x9E3779B97F4A7C15ull + 1;
    for (char& byte : bytes) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        byte = static_cast<char>(state >> 32);
    }
    return bytes;
}

inline std::string Zipped(const std::string& block) {
    uLongf size = compressBound(uLong(block.size()));
    std::string packed(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(block.data()), uLong(block.size()), 1) != Z_OK) {
        throw std::runtime_error("zlib failed");
    }
    packed.resize(size);
    return packed.size() < block.size() ? packed : block;
}

struct Shape {
    bool compressed = false; // zlib where that is shorter, as in the real packages
    // This file and all after it start at `far_at` in the package file, behind a block that belongs to nothing.
    std::string far_file = {};
    uint64_t far_at = 0;
    // The last file gets this many blocks. `long_block` is what each is stored as; the marked ones hold MarkedBlock instead.
    std::string long_file = {}, long_block = {};
    uint64_t long_blocks = 0;
    std::set<uint64_t> marked = {};
    // Damage: to the inner file system, the stored blocks, the block map, the header of the block image and the package's.
    std::function<void(std::string& inner, const InnerLayout& layout)> inner = {};
    std::function<void(std::vector<std::string>& stored, const InnerLayout& layout)> blocks = {};
    std::function<void(std::vector<uint64_t>& map, const InnerLayout& layout)> map = {};
    std::function<void(std::string& header)> block_header = {}, head = {};
};

inline std::string MarkedBlock(uint64_t block) {
    std::string text = "block " + std::to_string(block) + " ";
    text.resize(kPfsBlock, char('a' + block % 26));
    return text;
}

inline size_t InodeAt(const InnerLayout& layout, const std::string& file) { return kPfsBlock + layout.inode.at(file) * 0xA8; }
inline constexpr size_t kInodeSizeAt = 8, kInodeBlocksAt = 0x60, kInodeFirstAt = 0x64;

class Crafted {
public:
    explicit Crafted(Files files, const Shape& shape = {}) : far_(shape.far_at) {
        const std::string sfo = files.at("sce_sys/param.sfo");
        files.erase("sce_sys/param.sfo");
        layout.unused_before = shape.far_file;
        if (shape.long_blocks) {
            files[shape.long_file] = {};
        }
        std::string inner = InnerFileSystem(files, &layout);
        if (shape.long_blocks) {
            const size_t inode = InodeAt(layout, shape.long_file);
            SetValue(inner, inode + kInodeSizeAt, shape.long_blocks * kPfsBlock);
            SetValue(inner, inode + kInodeBlocksAt, uint32_t(shape.long_blocks));
        }
        if (shape.inner) {
            shape.inner(inner, layout);
        }
        std::vector<std::string> stored;
        for (size_t at = 0; at < inner.size(); at += kPfsBlock) {
            const std::string block = inner.substr(at, kPfsBlock);
            stored.push_back(shape.compressed ? Zipped(block) : block);
        }
        if (shape.long_blocks) {
            if (layout.first.at(shape.long_file) + 1 != stored.size()) {
                throw std::logic_error("the long file is not the last one");
            }
            stored.pop_back();
            const std::string filling = shape.long_block.empty() ? Zipped(std::string(kPfsBlock, '\0')) : shape.long_block;
            for (uint64_t i = 0; i < shape.long_blocks; ++i) {
                stored.push_back(shape.marked.contains(i) ? MarkedBlock(i) : filling);
            }
        }
        if (shape.blocks) {
            shape.blocks(stored, layout);
        }
        Lay(stored, shape);
        head_ = PackageHead(sfo, size_ - kPackagePfs);
        if (shape.head) {
            shape.head(head_);
        }
    }

    // Where the file's block starts in the package file.
    uint64_t At(const std::string& file, uint64_t block = 0) const { return kPackagePfs + kPackagePfsc + map_[layout.first.at(file) + block]; }
    uint64_t size() const { return size_; }

    bool WriteTo(const fs::path& path) const {
        std::vector<std::pair<uint64_t, std::string>> parts{{0, head_ + front_}};
        if (!rear_.empty()) {
            parts.emplace_back(far_, rear_);
        }
        return MakeSparse(path, size_, parts);
    }
    fs::path In(const Port& port, const fs::path& name = "game.pkg") const {
        const fs::path path = port.temp() / "player" / name;
        REQUIRE(WriteTo(path));
        return path;
    }

    InnerLayout layout;

private:
    void Lay(const std::vector<std::string>& stored, const Shape& shape) {
        const auto whole = [](std::string& text, size_t unit) { text.resize((text.size() + unit - 1) / unit * unit); };
        const uint64_t data = (0x400 + (stored.size() + 1) * 8 + kPfsBlock - 1) / kPfsBlock * kPfsBlock;
        map_.assign(1, data);
        for (size_t i = 0; i < stored.size(); ++i) {
            const bool gap = far_ && i == layout.unused;
            map_.push_back(gap ? far_ - kPackagePfs - kPackagePfsc : map_.back() + stored[i].size());
            if (map_[i + 1] <= map_[i]) {
                throw std::logic_error("the far file does not lie behind the others");
            }
        }
        std::vector<uint64_t> told = map_;
        if (shape.map) {
            shape.map(told, layout);
        }
        std::string header = "PFSC";
        header.resize(0x0C);
        AppendLe(header, uint32_t(kPfsBlock));
        for (const uint64_t field : {uint64_t(kPfsBlock), uint64_t(0x400), data, uint64_t(stored.size() * kPfsBlock)}) {
            AppendLe(header, field);
        }
        header.resize(0x400);
        if (shape.block_header) {
            shape.block_header(header);
        }
        front_.assign(kPackagePfsc, '\0');
        front_ += header;
        for (const uint64_t at : told) {
            AppendLe(front_, at);
        }
        front_.resize(kPackagePfsc + data);
        for (size_t i = 0; i < stored.size(); ++i) {
            if (!far_ || i < layout.unused) {
                front_ += stored[i];
            } else if (i > layout.unused) {
                rear_ += stored[i];
            }
        }
        whole(front_, 0x1000);
        EncryptImage(front_);
        size_ = kPackagePfs + front_.size();
        if (far_) {
            whole(rear_, 0x1000);
            EncryptImage(rear_, far_ - kPackagePfs);
            size_ = far_ + rear_.size();
        }
    }

    std::string head_, front_, rear_;
    std::vector<uint64_t> map_;
    uint64_t far_ = 0, size_ = 0;
};

// A game whose archive has about this many bytes, half of them text and half of them noise.
inline Files LargeGame(const GameBuild& build, size_t bytes) {
    const std::string name = build.regional_archive;
    std::string text;
    while (text.size() < bytes / 2) {
        text += "line " + std::to_string(text.size()) + " of a made-up archive\n";
    }
    return Overlay(LabGame(build), {{name, Cpk({{kAtlas, AtlasOf(name, "large")}, {"Sound/text.bin", text}, {"Sound/voice.bin", Noise(bytes / 2, 7)}})}});
}

// Fails the reads of the package that come after `share` percent of the files are in place.
class FailsAt {
public:
    FailsAt(int share, std::errc error, int shifted_reads = 0)
        : faults_([this, error, shifted_reads](std::string_view operation, const fs::path& path) {
              const bool now = reached_ && operation == "read file" && path.extension() == ".pkg" && reads_++ >= shifted_reads;
              return now ? std::make_error_code(error) : std::error_code();
          }) {
        hooks.progress = [this, share](uint64_t done, uint64_t total) {
            reached_ |= total && 100 * done / total >= uint64_t(share);
            return true;
        };
    }
    InstallHooks hooks;

private:
    bool reached_ = false;
    int reads_ = 0;
    const Faults faults_;
};

} // namespace repair
