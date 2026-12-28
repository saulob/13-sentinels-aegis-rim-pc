// The bug report made of a log, and frames of the menu and of the game in passes, over the simulated ANGLE.
#pragma once

#include "bugreports06_angle.h"

#include "incident_report.h"

namespace {

[[maybe_unused]] tsr::LogDiagnostics Reported(const std::string& more = {}) { return tsr::ReadLogDiagnostics(kReportedStart + kReportedPicture + more); }
struct Made {
    std::string log_text;
    std::map<std::string, std::string, std::less<>> fields;
};
[[maybe_unused]] Made ReportOf(const std::string& log, const tsr::PrivateFacts& secrets = {}) {
    const fixture::TempFolder folder;
    const fs::path file = folder.path() / "13_sentinels_aegis_rim_005.log";
    WriteText(file, log);
    tsr::GameLog chosen;
    chosen.path = file;
    chosen.name = "13_sentinels_aegis_rim_005.log";
    chosen.bytes = log.size();
    tsr::ReportFacts facts;
    facts.launcher_version = "0.1.0";
    facts.game_build = "CUSA19610 1.00 USA";
    facts.cusa = "CUSA19610";
    const auto package = tsr::BuildIncidentPackage("The gameplay is extremely slow, the menus are fine", chosen, facts, secrets);
    REQUIRE(package.has_value());
    Made made;
    for (const auto& field : package->fields) made.fields[std::string(field.key)] = field.value;
    made.log_text = made.fields["log_text"];
    return made;
}

struct Passes {
    std::vector<Scene> scenes;
    size_t Frame(AngleGame& game, u32 frames = 1) {
        size_t drawn = 0;
        for (u32 i = 0; i < frames; ++i) {
            for (const Scene& scene : scenes) drawn += game.Draw({&scene});
            game.Flip();
        }
        return drawn;
    }
};
[[maybe_unused]] Passes Menu() {
    Passes out;
    for (u64 i = 0; i < 3; ++i) out.scenes.emplace_back(i + 1);
    return out;
}
/// The same, with the filter passes the reported save adds to every frame.
[[maybe_unused]] Passes Gameplay(u64 first = 10) {
    Passes out = Menu();
    out.scenes.push_back(WithLoop(first));
    out.scenes.push_back(WithLoop(first + 1, Nested()));
    out.scenes.push_back(WithLoop(first));
    return out;
}
[[maybe_unused]] std::string Device(const std::string& renderer) {
    return "Renderer: selected d3d11, active Direct3D 11 via ANGLE\nDirect3D 11: vendor Google Inc., renderer " + renderer +
           ", version OpenGL ES 3.0.0 (ANGLE 2.1.25748 git hash: 890b5d8fa298), GLSL ES 3.00\n";
}
[[maybe_unused]] std::string LongLog(size_t bytes) {
    std::string middle;
    while (middle.size() < bytes) middle += "Audio: buffer " + std::to_string(middle.size()) + "\n";
    return middle;
}

} // namespace
