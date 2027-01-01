// What the sessions of the simulated renderers take of this computer and give back. Part of bugreports02_tests.cpp.
#pragma once

constexpr u64 kMegabyte = 1024 * 1024;

#ifndef _WIN32
u64 StatusValue(std::string_view name) {
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);) {
        if (line.starts_with(name)) {
            return std::strtoull(line.c_str() + name.size(), nullptr, 10) * 1024;
        }
    }
    return 0;
}
#endif
struct Use {
    u64 memory = 0, most = 0, handles = 0;
};
// What was freed does not count: glibc keeps it resident, and a leak that takes its place would not show.
Use UseNow() {
    Use use;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    use = {counters.PagefileUsage, counters.PeakPagefileUsage, handles};
#else
    malloc_trim(0);
    use = {StatusValue("RssAnon:"), StatusValue("VmHWM:"), 0};
    use.handles = u64(std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{}));
#endif
    return use;
}

// The first rounds make what the program keeps; after them nothing may be added.
constexpr u32 kWarmRounds = 2, kRounds = 8;
std::vector<Use> UseAfterEach(const std::function<void()>& round) {
    std::vector<Use> uses;
    for (u32 i = 0; i < kRounds; ++i) {
        round();
        large_blocks::GiveBack();
        uses.push_back(UseNow());
    }
    return uses;
}
bool Grows(const std::vector<Use>& uses, u64 Use::*what, u64 allowed) {
    const u64 warm = uses[kWarmRounds - 1].*what, last = uses.back().*what;
    std::printf("  measured: %s from %llu to %llu in %u rounds\n", what == &Use::handles ? "handles" : "bytes", static_cast<unsigned long long>(warm),
                static_cast<unsigned long long>(last), kRounds - kWarmRounds);
    return last > warm + allowed;
}
constexpr u64 kAllowedMemory = 48 * kMegabyte, kAllowedHandles = 2 * (kRounds - kWarmRounds);

void OneSessionOfEach() {
    GuestMemory::Clear();
    Scene scene;
    const auto valid = scene.table[1];
    {
        VulkanGame game;
        CheckStreams(game.Draw(scene), scene);
        scene.table[1] = Broken(valid);
        CheckStreams(game.Draw(scene), scene, 1);
    }
    scene.table[1] = valid;
    {
        GlGame game(false);
        game.Draw(scene);
    }
    driver.Reset(kRx6600);
    gl_driver = {};
}

VkMemoryAllocateInfo RoomFor(u64 size) {
    VkMemoryAllocateInfo info{};
    info.allocationSize = size;
    return info;
}
void MemoryOnDemand() {
    const u64 before = UseNow().memory;
    const VkMemoryAllocateInfo info = RoomFor(u64{4} << 30);
    std::array<VkDeviceMemory, 4> large{};
    for (auto& memory : large) {
        CHECK_IS(AllocateMemory({}, &info, nullptr, &memory), VK_SUCCESS);
    }
    CHECK_IS(driver.Resident(), 0);
    CHECK(UseNow().memory < before + 64 * kMegabyte);
    const VkMemoryAllocateInfo little = RoomFor(2 * kMegabyte);
    VkDeviceMemory memory{};
    void* bytes = nullptr;
    CHECK_IS(AllocateMemory({}, &little, nullptr, &memory), VK_SUCCESS);
    CHECK_IS(MapMemory({}, memory, 4096, VK_WHOLE_SIZE, 0, &bytes), VK_SUCCESS);
    CHECK_IS(driver.Resident(), 2 * kMegabyte);
    void* again = nullptr;
    CHECK_IS(MapMemory({}, memory, 0, VK_WHOLE_SIZE, 0, &again), VK_SUCCESS);
    CHECK(static_cast<u8*>(again) + 4096 == bytes); // what is mapped stays where it is
    FreeMemory({}, memory, nullptr);
    for (const auto& one : large) {
        FreeMemory({}, one, nullptr);
    }
    CHECK_IS(driver.Resident(), 0);
    CHECK(driver.memories.empty());
    NoMisuse();
}

void BytesSurvive() {
    constexpr u64 kSize = 5 * DeviceMemory::kPage + 300;
    std::vector<u8> expected(kSize);
    for (u64 i = 0; i < kSize; ++i) {
        expected[i] = u8(i * 31 + i / 251);
    }
    const auto make = [](bool backed) {
        VkBufferCreateInfo info{};
        info.size = kSize;
        VkBuffer buffer{};
        CreateBuffer({}, &info, nullptr, &buffer);
        if (backed) {
            const VkMemoryAllocateInfo room = RoomFor(kSize + 1000);
            VkDeviceMemory memory{};
            AllocateMemory({}, &room, nullptr, &memory);
            BindBufferMemory({}, buffer, memory, 1000); // pages of the buffer and of the memory do not fall together
        }
        return reinterpret_cast<u64>(buffer);
    };
    const u64 mapped = make(true), unmapped = make(true), sparse = make(false), last = make(true);
    void* bytes = nullptr;
    MapMemory({}, reinterpret_cast<VkDeviceMemory>(driver.buffers.at(mapped).memory), 1000, VK_WHOLE_SIZE, 0, &bytes);
    REQUIRE(bytes);
    std::memcpy(bytes, expected.data(), kSize);
    const auto copy = [](u64 from, u64 to) { driver.Copy(driver.buffers.at(from), 0, driver.buffers.at(to), 0, kSize); };
    const auto read = [](u64 buffer, u64 offset, u64 size) {
        std::vector<u8> out(size, 0xAA);
        driver.ReadBuffer(driver.buffers.at(buffer), offset, out.data(), size);
        return out;
    };
    copy(mapped, unmapped);
    copy(unmapped, sparse);
    copy(sparse, last);
    for (const u64 buffer : {mapped, unmapped, sparse, last}) {
        CHECK(read(buffer, 0, kSize) == expected);
        CHECK(read(buffer, DeviceMemory::kPage - 7, 20) == std::vector<u8>(expected.begin() + DeviceMemory::kPage - 7, expected.begin() + DeviceMemory::kPage + 13));
        const auto past = read(buffer, kSize - 4, 8);
        CHECK(std::equal(past.begin(), past.begin() + 4, expected.end() - 4) && std::all_of(past.begin() + 4, past.end(), [](u8 byte) { return byte == 0; }));
        CHECK(read(buffer, kSize + 10, 4) == std::vector<u8>(4));
    }
    // Mapped late, memory holds what was copied into it before.
    MapMemory({}, reinterpret_cast<VkDeviceMemory>(driver.buffers.at(last).memory), 1000, VK_WHOLE_SIZE, 0, &bytes);
    REQUIRE(bytes);
    CHECK(std::memcmp(bytes, expected.data(), kSize) == 0 && read(last, 0, kSize) == expected);
}

void NoMemoryLeft() { CHECK(!Grows(UseAfterEach(OneSessionOfEach), &Use::memory, kAllowedMemory)); }

void DeviceMemoryEnds() {
    Scene scene;
    for (u32 session = 0; session < 3; ++session) {
        u64 during = 0;
        {
            VulkanGame game;
            CheckStreams(game.Draw(scene), scene);
            during = driver.Resident();
        }
        const u64 after = driver.Resident();
        std::printf("  measured: simulated device memory %llu MB in the session, %llu MB after it\n", static_cast<unsigned long long>(during / kMegabyte),
                    static_cast<unsigned long long>(after / kMegabyte));
        CHECK(during >= 128 * kMegabyte && during <= 512 * kMegabyte); // the renderer's rings are mapped
        CHECK(after <= 16 * kMegabyte);
    }
    NoMisuse();
}

void NoHandleLeft() {
    const auto uses = UseAfterEach([] {
        OneSessionOfEach();
        CHECK_IS(Run("read").status, 0);
    });
    CHECK(!Grows(uses, &Use::handles, kAllowedHandles));
}

void BlocksGivenBack() {
    large_blocks::GiveBack();
    CHECK_IS(large_blocks::Kept(), 0);
    void* const used = ::operator new(large_blocks::kLarge);
    void* const unused = ::operator new(large_blocks::kLarge);
    std::memset(used, 0x5A, large_blocks::kLarge);
    ::operator delete(unused);
    CHECK_IS(large_blocks::Kept(), large_blocks::kLarge);
    CHECK_IS(Run("read").status, 0);
    CHECK_IS(large_blocks::Kept(), 0);
    CHECK(static_cast<u8*>(used)[0] == 0x5A && static_cast<u8*>(used)[large_blocks::kLarge - 1] == 0x5A);
    ::operator delete(used);
    CHECK_IS(large_blocks::Kept(), large_blocks::kLarge);
    void* const again = ::operator new(large_blocks::kLarge);
    CHECK(again == used); // the next session gets the same block
    ::operator delete(again);
    large_blocks::GiveBack();
}

#ifndef _WIN32
void FreedMemoryIsNotUsed() {
    std::vector<std::vector<u8>> blocks;
    blocks.emplace_back(20 * kMegabyte, u8{1});
    blocks.clear(); // blocks up to this size come from the heap from now on
    blocks.assign(9, std::vector<u8>(16 * kMegabyte, u8{1}));
    blocks.erase(blocks.begin(), blocks.end() - 1); // the last one keeps the heap from shrinking
    const u64 resident = StatusValue("RssAnon:"), used = UseNow().memory;
    std::printf("  measured: %llu bytes resident, %llu of them in use\n", static_cast<unsigned long long>(resident), static_cast<unsigned long long>(used));
    CHECK(used + 64 * kMegabyte < resident);
}
#endif

void LeaksAreFound() {
#ifndef _WIN32
    FreedMemoryIsNotUsed();
#endif
    std::vector<std::vector<u8>> lost;
    CHECK(Grows(UseAfterEach([&] { lost.emplace_back(16 * kMegabyte, u8{1}); }), &Use::memory, kAllowedMemory));
    lost.clear();
    std::vector<std::FILE*> open;
    CHECK(Grows(UseAfterEach([&] {
                    for (u32 i = 0; i < 4; ++i) {
                        open.push_back(std::fopen(g_program.c_str(), "rb"));
                    }
                }),
                &Use::handles, kAllowedHandles));
    for (std::FILE* const file : open) {
        if (file) {
            std::fclose(file);
        }
    }
    CHECK(!Grows(UseAfterEach([] {}), &Use::handles, kAllowedHandles));
}

void WithinTwoGigabytes() {
    OneSessionOfEach();
    const u64 most = UseNow().most;
    std::printf("  measured: at most %llu MB\n", static_cast<unsigned long long>(most / kMegabyte));
    CHECK(most > 0 && most < 2048 * kMegabyte);
}
