#define BuildIncidentPackage SoundBuildIncidentPackage
#include "../../launcher/incident_report.cpp"
#undef BuildIncidentPackage

#include "defects.h"
#include "install_report.h"

#include <fstream>
#include <sstream>

namespace tsr {

using defects::Defect;

std::optional<IncidentPackage> BuildIncidentPackage(std::string_view description, const GameLog& log, const ReportFacts& facts,
                                                    const PrivateFacts& private_facts) {
    std::optional<IncidentPackage> package = SoundBuildIncidentPackage(description, log, facts, private_facts);
    std::ostringstream text;
    text << std::ifstream(log.path, std::ios::binary).rdbuf();
    const std::string whole = text.str();
    for (IncidentField& field : package->fields) {
        if (field.key == "log_text" && defects::Has(Defect::kCutBlock)) {
            field.value = LastBytes(whole, kMostLogBytes);
        }
        if (field.key == "log_text" && defects::Has(Defect::kFirstAttempt)) {
            field.value = whole.substr(whole.find(kAttemptLine), kMostLogBytes);
        }
    }
    return package;
}

} // namespace tsr
