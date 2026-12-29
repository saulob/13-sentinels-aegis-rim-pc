// The game's own code that hands a sprite's vertices to the graphics card, run from a build's real image: a function that takes
// the positions, colours and texture areas of the sprite file as three vertex buffers of six vertices, and the encoder of their
// descriptors. What it calls to store a descriptor and to draw is replaced by notes of what it was given.
#pragma once

#include "title_fixture.h"

#include "boot_image.h"
#include "cheat_guest.h"
#include "test_pages.h"

namespace title {

[[maybe_unused]] inline constexpr auto kOtherLoader = &boot_image_load_build;

struct Sharp {
    uint32_t word[4];
    uint64_t Encoded() const { return word[0] | uint64_t(word[1] & 0xffff) << 32; }
    uint32_t Stride() const { return word[1] >> 16 & 0x3fff; }
    uint32_t Records() const { return word[2]; }
};
struct Streams {
    Sharp positions, colours, areas;
    uint32_t vertices;
};

class StreamCode {
public:
    explicit StreamCode(const std::string& path) {
        BootImage image{};
        if (!boot_image_load(path.c_str(), &image)) throw std::runtime_error("cannot read " + path);
        size_ = std::min<size_t>(size_t(image.size), 0x1000000);
        pages_ = test_pages(size_, 1);
        if (pages_) std::memcpy(pages_, image.bytes, size_);
        std::free(image.bytes);
        if (!pages_) throw std::runtime_error("no pages for an image");
        Find();
    }
    ~StreamCode() { test_pages_free(pages_, size_); }
    StreamCode(const StreamCode&) = delete;
    StreamCode& operator=(const StreamCode&) = delete;

    Streams Bind(const uint8_t* file, const uint8_t* sprite) {
        std::memset(resource_, 0, sizeof(resource_));
        const uint64_t at = uint64_t(reinterpret_cast<uintptr_t>(file));
        std::memcpy(resource_ + file_place_, &at, sizeof(at));
        Sharp sharps[4]{};
        next_ = sharps;
        vertices_ = 0;
        GuestState state{};
        state.rdi = Address(object_);
        state.rsi = Address(object_);
        state.rdx = Address(resource_);
        state.rcx = Address(sprite);
        state.rflags = 2;
        guest_code_run(&state, pages_ + function_, 0);
        if (next_ != sharps + 3) throw std::runtime_error("the game did not bind three vertex buffers");
        return {sharps[0], sharps[1], sharps[2], vertices_};
    }

private:
    static uint64_t Address(const void* at) { return uint64_t(reinterpret_cast<uintptr_t>(at)); }
    int32_t Displacement(size_t at) const {
        int32_t value;
        std::memcpy(&value, pages_ + at, 4);
        return value;
    }
    size_t Target(size_t end) const { return size_t(int64_t(end) + Displacement(end - 4)); }
    size_t Called(size_t at) const {
        Demand(pages_[at] == 0xe8, "a call is not where it is in every build");
        return Target(at + 5);
    }
    static void Demand(bool holds, const char* what) {
        if (!holds) throw std::runtime_error(what);
    }
    void Put(size_t at, uint64_t value) { std::memcpy(pages_ + at, &value, 8); }
    void Replace(size_t at, const void* value, std::initializer_list<uint8_t> rest) {
        Demand(at + 32 < size_, "a function lies outside the image");
        uint8_t code[32] = {0x48, 0xb8}; // mov rax, value
        const uint64_t address = Address(value);
        std::memcpy(code + 2, &address, 8);
        std::copy(rest.begin(), rest.end(), code + 10);
        std::memcpy(pages_ + at, code, 10 + rest.size());
    }
    void Find() {
        static constexpr uint8_t kTables[] = {0x48, 0x8b, 0x88, 0xc0, 0, 0, 0, 0x48, 0x8b, 0x90, 0xb0, 0, 0, 0, 0x48, 0x8b, 0x80, 0xb8, 0, 0, 0};
        static constexpr uint8_t kStart[] = {0x55, 0x48, 0x89, 0xe5};
        const uint8_t* const found = std::search(pages_, pages_ + size_, std::begin(kTables), std::end(kTables));
        Demand(found != pages_ + size_ && found - pages_ > 0x38, "the game's vertex buffers were not found");
        function_ = size_t(found - pages_) - 0x38;
        Demand(!std::memcmp(pages_ + function_, kStart, 4), "the function does not start where it does in every build");
        file_place_ = size_t(Displacement(function_ + 0x34));
        Demand(file_place_ + 8 <= sizeof(resource_), "the file lies outside its resource");
        const size_t setter = Called(function_ + 0x97), store = Called(setter + 0x81);
        Demand(Called(function_ + 0xb1) == setter && Called(function_ + 0xcb) == setter, "the three buffers are bound differently");
        Put(Target(function_ + 0x16), Address(&guard_));
        Put(Target(setter + 0x16), Address(&guard_));
        const size_t formats = Target(function_ + 0x23);
        uint64_t kept;
        std::memcpy(&kept, pages_ + formats, 8);
        Demand(kept < size_, "the vertex formats lie outside the image");
        Put(formats, Address(pages_) + kept);
        // mov r9, [rax]; movups xmm0, [r8]; movups [r9], xmm0; add qword [rax], 16; ret
        Replace(store, &next_, {0x4c, 0x8b, 0x08, 0x41, 0x0f, 0x10, 0x00, 0x41, 0x0f, 0x11, 0x01, 0x48, 0x83, 0x00, 0x10, 0xc3});
        Replace(Called(function_ + 0xd0), object_, {0xc3});
        Replace(Called(function_ + 0xf0), &vertices_, {0x44, 0x89, 0x00, 0xc3}); // mov [rax], r8d
    }

    uint8_t* pages_ = nullptr;
    size_t size_ = 0, function_ = 0, file_place_ = 0;
    uint64_t guard_ = 0x5a5a;
    Sharp* next_ = nullptr;
    uint32_t vertices_ = 0;
    alignas(16) uint8_t object_[0x400]{}, resource_[0x400]{};
};

// The code of a build, nullptr where its image is not here.
inline StreamCode* StreamsOf(const std::string& build) {
    static std::map<std::string, std::unique_ptr<StreamCode>> all;
    const fs::path image = RealImages() / build / "boot.bin";
    std::unique_ptr<StreamCode>& code = all[build];
    if (!code && fs::exists(image)) code = std::make_unique<StreamCode>(image.string());
    return code.get();
}

inline Vertices BoundBy(StreamCode& code, const uint8_t* file, const uint8_t* sprite) {
    const Streams streams = code.Bind(file, sprite);
    Vertices given;
    card::Given(streams.positions.Encoded(), given.points.data(), sizeof(given.points));
    card::Given(streams.areas.Encoded(), given.areas.data(), sizeof(given.areas));
    card::Given(streams.colours.Encoded(), given.colours.data(), sizeof(given.colours));
    return given;
}
inline Fetch Through(StreamCode& code) {
    return [&code](const uint8_t* file, const uint8_t* sprite) { return BoundBy(code, file, sprite); };
}

} // namespace title
