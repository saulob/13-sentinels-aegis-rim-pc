#include "graphics_card_row.h"

#include <algorithm>

#include <imgui.h>

#include "localization/ui_text.h"
#include "settings.h"

namespace tsr {
namespace {

std::string SavedCard(const trg::SettingsStore& settings) {
    const std::string saved = settings.Get(kGraphicsCardKey);
    return saved == "automatic" ? std::string() : saved;
}

// Nothing is known or nothing answered: the player may ask.
bool CanAskAgain(const GraphicsDetection& detection) {
    const ProbeResult* result = detection.result();
    return detection.state() == GraphicsDetection::State::kSkipped || (result && !result->report.usable());
}

} // namespace

std::vector<GraphicsCard> GraphicsCards(const TsrGpuProbe::Report& report) {
    std::vector<GraphicsCard> cards;
    for (const TsrGpuProbe::Device& device : report.devices) {
        std::string reason;
        if (!device.missing.empty()) {
            reason = device.missing.starts_with("Vulkan ")
                         ? std::string(Tr("supports only Vulkan ")) + TsrGpuProbe::VersionText(device.api)
                         : std::string(Tr("lacks required Vulkan features"));
        }
        const auto same = std::find_if(cards.begin(), cards.end(),
                                       [&device](const GraphicsCard& card) { return card.name == device.name; });
        if (same == cards.end()) {
            cards.push_back({device.name, reason, 1});
        } else {
            ++same->count;
            if (reason.empty()) {
                same->reason.clear();
            }
        }
    }
    return cards;
}

std::string GraphicsCardLabel(const GraphicsCard& card) {
    std::string label = card.name.empty() ? std::string(Tr("Unnamed graphics card")) : card.name;
    if (card.count > 1) {
        label += " (x" + std::to_string(card.count) + ")";
    }
    if (!card.reason.empty()) {
        label += " - " + card.reason;
    }
    return label;
}

std::vector<std::string> GraphicsCardNotes(const GraphicsDetection& detection, const std::string& saved,
                                           TsrRenderer::Choice choice) {
    if (!UsesVulkan(choice)) {
        return {Tr("The system chooses the card. This setting applies to the Vulkan renderer.")};
    }
    const ProbeResult* result = detection.result();
    if (detection.state() == GraphicsDetection::State::kSkipped) {
        return {Tr("Not checked: the last graphics card detection did not finish.")};
    }
    if (!result) {
        return {Tr("Detecting graphics cards...")};
    }
    std::vector<std::string> notes;
    if (result->end == ProbeEnd::kAnswered && result->report.usable()) {
        const std::vector<std::string> names = result->report.UsableNames();
        if (!saved.empty() && !names.empty() && std::find(names.begin(), names.end(), saved) == names.end()) {
            notes.push_back(std::string(Tr("The saved card cannot be used now; the game uses ")) + names.front() + ".");
        }
        return notes;
    }
    const VulkanTrouble trouble = TroubleOf(*result);
    notes.push_back(trouble.cause.empty() ? Tr("Graphics card detection could not run.") : Tr(trouble.cause.c_str()));
    if (!trouble.cause.empty()) {
        notes.push_back(choice == TsrRenderer::Auto ? Tr("Auto uses OpenGL instead.") : Tr(RendererAlternatives()));
    }
    for (const GraphicsCard& card : GraphicsCards(result->report)) {
        notes.push_back(GraphicsCardLabel(card));
    }
    return notes;
}

void GraphicsCardControl(trg::SettingsStore& settings, GraphicsDetection& detection, TsrRenderer::Choice choice) {
    const std::string saved = SavedCard(settings);
    const ProbeResult* result = detection.result();
    const std::vector<std::string> names = result ? result->report.UsableNames() : std::vector<std::string>();
    if (UsesVulkan(choice) && !names.empty()) {
        const std::string& shown = saved.empty() ? names.front() : saved;
        if (ImGui::BeginCombo("##graphics_card", shown.c_str())) {
            for (const GraphicsCard& card : GraphicsCards(result->report)) {
                const bool selected = card.name == shown;
                ImGui::BeginDisabled(!card.reason.empty());
                if (ImGui::Selectable(GraphicsCardLabel(card).c_str(), selected) && !selected) {
                    settings.Set(kGraphicsCardKey, card.name);
                }
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    for (const std::string& note : GraphicsCardNotes(detection, saved, choice)) {
        ImGui::TextUnformatted(note.c_str());
    }
    ImGui::PopTextWrapPos();
    if (UsesVulkan(choice) && CanAskAgain(detection) &&
        ImGui::Button(detection.state() == GraphicsDetection::State::kSkipped ? Tr("Detect") : Tr("Try again"))) {
        detection.Begin();
    }
}

} // namespace tsr
