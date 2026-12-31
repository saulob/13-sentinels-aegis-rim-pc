// The nine builds each in a process of its own, so a crash in one leaves the others tested; then all of them in one process,
// where what a build leaves behind would show in the next.
#include "supervised.h"

#include "text_watch_lab.h"

using namespace fixture;

extern "C" void text_watch_lab_check(int passed, int line, const char* what) { Check(passed != 0, line, what); }
extern "C" void text_watch_lab_skip(const char* why) { Skip(why); }

namespace {

fs::path program;
enum { WRONG_TABLE = 98, WRONG_TEXT = 99 }; // on the command line, for the scenarios about crashes

void TellPlace(uintptr_t at, uintptr_t stack) {
    char text[512];
    text_watch_lab_where(text, sizeof(text), at);
    std::printf("  %s\n  bytes there:", text);
    for (uintptr_t place = at; place < at + 16; place += 8) {
        uint64_t word = 0;
        if (!crash::Word(place, word)) break;
        for (int i = 0; i < 8; ++i) std::printf(" %02x", unsigned(word >> 8 * i & 0xff));
    }
    std::printf("\n");
    for (uintptr_t place = stack & ~uintptr_t(7); place < stack + 0x1000; place += 8) {
        uint64_t word = 0;
        if (!crash::Word(place, word)) break;
        if (!text_watch_lab_hook(text, sizeof(text), uintptr_t(word))) continue;
        std::printf("  called by %s\n", text);
        break;
    }
}

template <int which> void OneBuild() { text_watch_lab_build(which); }

void AllInOneProcess() {
    for (int which = 0; which < WATCHED_BUILDS; ++which) text_watch_lab_build(which);
    text_watch_lab_build(0); // after builds that draw from other registers
}

std::string CrashOf(int which) {
    std::string all;
    const ChildRun run = RunChild(program, {which}, [&](const std::string& line) { all += line + "\n"; });
    CHECK(run.code != 0 && run.code != 1 && !run.finished);
    return all;
}
bool Has(const std::string& text, std::string_view part) {
    if (text.find(part) != std::string::npos) return true;
    std::printf("  not told: %s\n", std::string(part).c_str());
    return false;
}

// The defect of run_094, and a crash in the port's own code: the report names the build, the step, the hook and the instruction.
void CrashesAreTold() {
    const std::string table = CrashOf(WRONG_TABLE);
    if (table.find("no boot image") != std::string::npos) return Skip("the crash reports: no boot image of USA 1.02");
    const About about("the reports", [&] { return table; });
    CHECK(Has(table, "build CUSA19610-1.02") && Has(table, "step: a table in the wrong place") && Has(table, "last one that ended: the game made runnable"));
    CHECK(Has(table, "guest code 0x5a6d3b") && Has(table, "bytes there: 39 70 14 76") && Has(table, "7 bytes before the hook \"text asked for\"") && Has(table, "reading 0x14"));
    const std::string text = CrashOf(WRONG_TEXT);
    const About other("the second", [&] { return text; });
    CHECK(Has(text, "step: a text at no address") && Has(text, "outside of the guest's code") && Has(text, "called by hook \"text given to an element\"") && Has(text, "reading 0x10"));
}

constexpr Scenario kScenarios[] = {
    {1, "USA 1.00", OneBuild<0>},
    {2, "USA 1.01", OneBuild<1>},
    {3, "USA 1.02", OneBuild<2>},
    {4, "Europe 1.00", OneBuild<3>},
    {5, "Europe 1.01", OneBuild<4>},
    {6, "Japan 1.00", OneBuild<5>},
    {7, "Japan 1.03", OneBuild<6>},
    {8, "Japan 1.04", OneBuild<7>},
    {9, "Asia 1.00", OneBuild<8>},
    {10, "the nine builds one after the other in one process", AllInOneProcess},
    {11, "images of no known build", text_watch_lab_unknown_images},
    {12, "what a crash says", CrashesAreTold},
};

int CrashOnPurpose(int which) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const int ran = which == WRONG_TABLE ? text_watch_lab_wrong_table() : text_watch_lab_wrong_text();
    std::puts(ran ? "it did not crash" : "no boot image");
    return ran ? 0 : 2;
}

} // namespace

int main(int argc, char** argv) {
    program = tsr::PathFromUtf8(argv[0]);
    crash::tell_more = TellPlace;
    crash::WatchFirst();
    for (const int which : {WRONG_TABLE, WRONG_TEXT}) {
        if (argc == 2 && argv[1] == std::to_string(which)) return CrashOnPurpose(which);
    }
    return RunIsolated<kScenarios>("text watch", argc, argv, true);
}
