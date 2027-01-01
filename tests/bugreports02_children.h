// Report 13S-V7K86M: scenarios in a process of their own, in this program or in the one that carries a chosen defect, and
// the counterproofs made of the two. Part of bugreports02_tests.cpp.
#pragma once

struct Child {
    int status = -1;
    std::string output;
    bool Says(std::string_view text) const { return output.find(text) != std::string::npos; }
};
Child RunProgram(const std::string& program, const std::string& arguments) {
    static std::atomic<int> next{0};
    const fs::path log = fs::temp_directory_path() / fmt::format("tsr-br02-{}-{}.txt",
#ifdef _WIN32
                                                                 _getpid(),
#else
                                                                 getpid(),
#endif
                                                                 next++);
    std::string command = fmt::format("\"{}\" {} > \"{}\" 2>&1", program, arguments, log.string());
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    std::fflush(stdout);
    large_blocks::GiveBack();
    Child child;
    child.status = std::system(command.c_str());
#ifndef _WIN32
    child.status = WIFEXITED(child.status) ? WEXITSTATUS(child.status) : 128 + WTERMSIG(child.status);
#endif
    std::ifstream file(log, std::ios::binary);
    child.output.assign(std::istreambuf_iterator<char>(file), {});
    file.close();
    std::error_code error;
    fs::remove(log, error);
    return child;
}
/// An unexpected status shows how the process ended.
void ExpectStatus(const Child& child, int status) {
    CHECK_IS(child.status, status);
    if (child.status != status) {
        std::printf("  the process ended with: %s\n", child.output.substr(child.output.size() - std::min<size_t>(child.output.size(), 600)).c_str());
    }
}
std::string DefectProgram() {
    const fs::path here = g_program;
    return (here.parent_path() / ("tsr-bugreports02-defects" + here.extension().string())).string();
}
Child Run(const std::string& what, const std::string& before = {}) { return RunProgram(g_program, before + " --child " + what); }
Child RunDefect(int defect, const std::string& what) {
    return RunProgram(DefectProgram(), fmt::format("--defect {} --child {}", defect, what));
}

// ------------------------------------------------- what a process of its own does ---

fs::path g_defect_save; // a save file a defect may reach
constexpr int kFaultStatus = 29, kAssertion = 23, kEndless = 77;

#ifdef _WIN32
LONG WINAPI OnFault(EXCEPTION_POINTERS* fault) {
    if (fault->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    std::printf("fault: address %llx\n", static_cast<unsigned long long>(fault->ExceptionRecord->ExceptionInformation[1]));
    std::_Exit(kFaultStatus);
}
#else
void OnFault(int, siginfo_t* info, void*) {
    std::printf("fault: address %llx\n", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
    std::_Exit(kFaultStatus);
}
#endif

void ReportedDraw(const char* serial, const Gpu& gpu) {
    VulkanGame game(gpu, serial);
    Scene scene;
    const auto valid = scene.table[1];
    CheckStreams(game.Draw(scene), scene);
    scene.table[1] = Broken(valid);
    CheckStreams(game.Draw(scene), scene, 1);
    scene.table[1] = valid;
    const auto draws = game.Draw(scene);
    REQUIRE(draws.size() == 1);
    IS(DeliversInput(draws[0], scene, 0), "the geometry stays in the draws that follow");
    IS(DeliversInput(draws[0], scene, 1), "valid data is back at the next draw");
}
void ChildReport() { ReportedDraw("CUSA10602", kRx6600); }
void ChildNvidia() { ReportedDraw("CUSA10602", kGeForce); }
void ChildUsa() { ReportedDraw("CUSA19610", kRx6600); }
void ChildRead() {
    Vertex vertex({Reported()});
    IS(Format(vertex.Read(0)) != 0, "the reported V# comes out convertible");
}
void ChildUnused() {
    Session session(kRx580);
    Vertex vertex({Vsharp(0, 0)});
    REQUIRE(session.Draw(1, vertex));
    IS(PublishedOnlyDefinedFormats(), "no undefined format is asked of the driver");
}
void ChildConversion() {
    VulkanGame game;
    Scene scene;
    scene.table[1] = Sharp(scene.uvs, 11, 6, 8, 6); // a number format only 8 and 16 bits have
    CheckStreams(game.Draw(scene), scene, 1);
}
void ChildSampler() {
    Session session;
    Create(session, ReadSampler(Bytes(0, u64{3} << 26)));
}
void ChildAniso() {
    Session session;
    Create(session, ReadSampler(Bytes(u64{6} << 9, u64{2} << 20 | u64{2} << 22)));
}
void ChildFormatted() { Lowers(Vsharp(10, 7)); }
void ChildColor() {
    const auto buffer = Color(15, 7);
    if (buffer) {
        const VideoCore::ImageInfo info(buffer, AmdGpu::CbDbExtent{});
        std::printf("format %u\n", u32(info.pixel_format));
    }
}
void ChildBorder() {
    float color[4];
    IS(!Checks::ReadBorderColor(guest::kArena + guest::kSize, 1, color), "an unmapped color table is not read");
    std::printf("border %g\n", color[0]); // the read has to happen
}
void ChildPublished() {
    VulkanGame game(kRx580);
    Scene scene;
    scene.table[1] = Broken(scene.table[1]);
    game.Draw(scene);
    IS(PublishedOnlyDefinedFormats(), "the pipeline of the broken draw has only defined formats");
}
void ChildStored() {
    fixture::TempFolder cache;
    Scene scene;
    scene.table[1] = Broken(scene.table[1]);
    for (u32 session = 0; session < 2; ++session) {
        VulkanGame game(kRx580, "CUSA10602", "01.00", cache.path());
        if (session == 0) {
            game.Draw(scene);
        } else {
            WaitWarmUp(game);
            IS(PipelinesMade() == 1 && PublishedOnlyDefinedFormats(), "the store gives the next session only defined formats");
        }
    }
}
void ChildOtherError() {
    VulkanGame game;
    Scene scene, other = TexturedScene(2);
    game.Draw(scene);
    other.sampler.raw1 |= u64{3} << 26;
    game.Draw(other);
    if constexpr (kDefective) {
        game.liverpool->SendCommand<true>([&] { DefectBetweenDraws(game.Pipelines()); });
    }
    const size_t made = PipelinesMade();
    CheckStreams(game.Draw(scene), scene);
    IS(PipelinesMade() == made, "a valid pipeline outlives another resource's error");
}
void ChildSamplerHandles() {
    VulkanGame game;
    Scene scene = TexturedScene();
    scene.sampler.raw1 |= u64{3} << 26;
    game.Draw(scene);
    const auto count = [] {
        std::scoped_lock lock{driver.mutex};
        return driver.samplers.size();
    };
    const size_t first = count();
    for (u32 i = 0; i < 50; ++i) {
        game.Draw(scene);
    }
    IS(count() == first, "the same broken sampler makes no new handle");
}
void ChildDiagnostics() {
    Vertex vertex({Reported()}, 0x1234ABCD);
    vertex.Read(0);
    vertex.table[0] = Good();
    vertex.Read(0);
}
void ChildFlood() {
    Vertex vertex({Reported()});
    for (u32 i = 0; i < 1000; ++i) {
        vertex.table[0] = Vsharp(15, 7, 16, i);
        vertex.Read(0);
    }
}
void ChildManyFailures() {
    std::vector<std::thread> threads;
    for (u32 t = 0; t < 8; ++t) {
        threads.emplace_back([t] {
            Vertex vertex({Reported()}, 0x7000 + t);
            for (u32 i = 0; i < 2000; ++i) {
                vertex.table[0] = Vsharp(15, 7, 16, t * 2000 + i);
                vertex.Read(0);
                Checks::RejectImage(0x1000 * (t * 2000 + i), AmdGpu::DataFormat(63), AmdGpu::NumberFormat(15));
                Checks::RejectColorBuffer(i % 8, AmdGpu::DataFormat(15), AmdGpu::NumberFormat(i % 16));
                ReadSampler(Bytes(i, u64{3} << 26));
                (void)Lowers(Vsharp(10, 7, 16, i));
                float color[4];
                Checks::ReadBorderColor(guest::kArena + guest::kSize, i, color);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
}
void ChildPrivacy() {
    Vertex vertex({Reported()});
    vertex.Read(0);
    tsr::PrivateFacts facts;
    facts.user_names = {"SomePlayer"};
    facts.profile_folders = {"C:\\Users\\SomePlayer"};
    std::printf("%s", tsr::ScrubText("log of C:\\Users\\SomePlayer\\save: data_format=15 num_format=7\n", facts).c_str());
}
void ChildSaves() {
    Saves saves;
    REQUIRE(saves.Store("SAVEDATA00", SaveData(10'000, 1)));
    g_defect_save = saves.HostFile("SAVEDATA00");
    const auto files = saves.Files();
    ChildReport();
    IS(saves.Files() == files, "the save files are the same bytes");
}
void ChildFeatures() {
    VulkanGame game;
    Scene scene;
    scene.table[1] = Broken(scene.table[1]);
    game.Draw(scene);
    IS(__atomic_load_n(&runtime_disabled_optimizations, __ATOMIC_RELAXED) == 0, "nothing is switched off after a rejection");
}
void ChildFatalWithSave(const std::string& user_folder) {
    saves_start("", user_folder.c_str(), "CUSA10602");
    char point[32];
    const auto data = SaveData(80'000, 5);
    REQUIRE(saves_mount("SAVEDATA01", true, point, sizeof(point)) == 0);
    CHECK_IS(saves_write((std::string(point) + "/GAME.DAT").c_str(), data.data(), data.size()), data.size());
    (void)Vulkan::LiverpoolToVK::SurfaceFormat(AmdGpu::DataFormat(15), AmdGpu::NumberFormat::Float); // ends the process
}
void ChildLogWithoutWorkers() { VulkanGame game; }
void ChildLogWithWorkers() {
    VulkanGame game;
    game.Prepare(2);
}

constexpr std::pair<std::string_view, void (*)()> kChildren[] = {
    {"report", ChildReport},         {"report-nvidia", ChildNvidia},  {"report-usa", ChildUsa},
    {"read", ChildRead},             {"unused", ChildUnused},         {"conversion", ChildConversion},
    {"sampler", ChildSampler},       {"aniso", ChildAniso},           {"formatted", ChildFormatted},
    {"color", ChildColor},           {"border", ChildBorder},         {"published", ChildPublished},
    {"stored", ChildStored},         {"other-error", ChildOtherError}, {"sampler-handles", ChildSamplerHandles},
    {"diagnostics", ChildDiagnostics}, {"flood", ChildFlood},         {"many-failures", ChildManyFailures},
    {"privacy", ChildPrivacy},       {"saves", ChildSaves},           {"features", ChildFeatures},
    {"log-workers-0", ChildLogWithoutWorkers}, {"log-workers-2", ChildLogWithWorkers},
};
void (*FormatChild(std::string_view what))(); // those of bugreports02_identity.h
int ChildMain(std::string_view what, const char* folder) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    AddVectoredExceptionHandler(0, OnFault);
#else
    const rlimit none{0, 0};
    setrlimit(RLIMIT_CORE, &none);
    struct sigaction action {};
    action.sa_sigaction = OnFault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);
#endif
    GuestMemory::Clear();
    try {
        if (what == "fatal-with-save" && folder) {
            ChildFatalWithSave(folder);
        } else if (auto* const format_child = FormatChild(what)) {
            format_child();
        } else {
            const auto child = std::ranges::find(kChildren, what, &std::pair<std::string_view, void (*)()>::first);
            if (child == std::end(kChildren)) {
                return 2;
            }
            child->second();
        }
    } catch (const std::exception& error) {
        std::printf("stopped: %s\n", error.what());
        return 1;
    }
    std::fflush(stdout);
    return fixture::failures ? 1 : 0;
}

// ---------------------------------------------------------- the diagnostics ---

void Origin() {
    const Child child = Run("diagnostics");
    ExpectStatus(child, 0);
    CHECK(child.Says("GPU: guest vertex buffer rejected: no host format"));
    CHECK(child.Says("it reads as zeros"));
    CHECK(child.Says("shader=000000001234abcd"));
    CHECK(child.Says("guest vertex buffer valid again"));
}
void RawValues() {
    const Child child = Run("diagnostics");
    CHECK(child.Says("data_format=15 num_format=7"));
    CHECK(child.Says("raw=")); // both halves of the V#
}
void ThreadNamed() { CHECK(Run("diagnostics").Says("thread=")); }
size_t Times(const Child& child, std::string_view text) {
    size_t times = 0;
    for (size_t at = 0; (at = child.output.find(text, at)) != std::string::npos; ++at) {
        ++times;
    }
    return times;
}
void Limit() {
    const Child child = Run("flood");
    ExpectStatus(child, 0);
    CHECK_IS(Times(child, "guest vertex buffer rejected:"), Checks::MostNotes);
    CHECK(child.Says("rejections so far: 512"));
}
void Sanitized() {
    const Child child = Run("diagnostics");
    tsr::PrivateFacts facts;
    facts.user_names = {"SomePlayer"};
    facts.profile_folders = {"C:\\Users\\SomePlayer"};
    const std::string report = tsr::ScrubText(child.output + "C:\\Users\\SomePlayer\\save\n", facts);
    CHECK(report.find("SomePlayer") == std::string::npos);
    CHECK(report.find("data_format=15 num_format=7") != std::string::npos);
}

// -------------------------------------------------------- the counterproofs ---

// The same scenario passes, fails with the one defect in the way that defect must fail, and passes again.
void Counterproof(int defect, const char* what, int status, std::string_view reason) {
    const auto passes = [&] {
        const Child child = Run(what);
        ExpectStatus(child, 0);
        CHECK(!child.Says(reason));
    };
    passes();
    const Child broken = RunDefect(defect, what);
    ExpectStatus(broken, status);
    CHECK(broken.Says(fmt::format("defect {} of the counterproofs is in force", defect)));
    IS(broken.Says(reason), fmt::format("defect {} is found for its own reason: {}", defect, reason));
    if (broken.status != status || !broken.Says(reason)) {
        std::printf("%s\n", broken.output.c_str());
    }
    passes();
}
// For defects of what is written: `right` tells the correct output from the other.
void OutputCounterproof(int defect, const char* what, bool (*right)(const Child&)) {
    const auto passes = [&] {
        const Child child = Run(what);
        CHECK(child.status == 0 && right(child));
    };
    passes();
    const Child broken = RunDefect(defect, what);
    ExpectStatus(broken, 0);
    CHECK(broken.Says(fmt::format("defect {} of the counterproofs is in force", defect)));
    CHECK(!right(broken));
    passes();
}
constexpr char kReportedText[] = "Unknown data_format=15 and num_format=7";

void FatalReturns() { Counterproof(151, "report", kAssertion, kReportedText); }
void AcceptedSilently() { Counterproof(152, "read", 1, "the reported V# comes out convertible"); }
void ArbitraryFormat() { Counterproof(153, "report", 1, "the rejected stream reads as zeros"); }
void UndefinedPublished() { Counterproof(154, "unused", 1, "no undefined format is asked of the driver"); }
void ConversionUnchecked() { Counterproof(155, "conversion", kAssertion, "Unreachable code"); }
void SamplerUnchecked() { Counterproof(156, "sampler", kAssertion, "Unreachable code"); }
void FormattedUnchecked() { Counterproof(157, "formatted", kAssertion, "Unreachable code"); }
void ColorUnchecked() { Counterproof(158, "color", kAssertion, kReportedText); }
void CheckedCopyOnly() {
    Counterproof(159, "report", kAssertion, kReportedText);
    CHECK(RunDefect(159, "report").Says("guest vertex buffer rejected")); // it was seen, and used all the same
}
void InvalidPublished() { Counterproof(160, "published", 1, "the pipeline of the broken draw has only defined formats"); }
void InvalidStored() { Counterproof(161, "stored", 1, "the store gives the next session only defined formats"); }
void ValidDiscarded() { Counterproof(162, "other-error", 1, "a valid pipeline outlives another resource's error"); }
void NeverRecovers() { Counterproof(163, "report", 1, "valid data is back at the next draw"); }
void DrawLostForGood() { Counterproof(164, "report", 1, "the geometry stays in the draws that follow"); }
void BorderUnchecked() { Counterproof(165, "border", kFaultStatus, fmt::format("fault: address {:x}", guest::kArena + guest::kSize + 16)); }
void EndlessRecovery() { Counterproof(166, "report", kEndless, "watchdog: the recovery never ends"); }
void AmdOnly() { Counterproof(167, "report-nvidia", kAssertion, kReportedText); }
void JapanOnly() { Counterproof(168, "report-usa", kAssertion, kReportedText); }
void LeakedHandles() { Counterproof(169, "sampler-handles", 1, "the same broken sampler makes no new handle"); }
void SilentRejection() {
    OutputCounterproof(170, "diagnostics", [](const Child& child) { return child.Says("guest vertex buffer rejected") && child.Says("shader=000000001234abcd"); });
}
void EndlessWarnings() {
    OutputCounterproof(171, "flood", [](const Child& child) { return Times(child, "guest vertex buffer rejected:") == Checks::MostNotes; });
}
void PathExposed() {
    OutputCounterproof(172, "privacy", [](const Child& child) { return !child.Says("SomePlayer") && child.Says("data_format=15 num_format=7"); });
}
void SaveAltered() { Counterproof(173, "saves", 1, "the save files are the same bytes"); }
void FeaturesOff() { Counterproof(174, "features", 1, "nothing is switched off after a rejection"); }
void ReservedAnisoUsed() { Counterproof(175, "aniso", kAssertion, "Unreachable code"); }
