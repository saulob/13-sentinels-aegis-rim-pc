#define IncidentRequestJson SoundIncidentRequestJson
#include "../../launcher/incident_report.cpp"
#undef IncidentRequestJson

#include "defects.h"

namespace tsr {

std::string IncidentRequestJson(const IncidentPackage& package) {
    IncidentPackage sent = package;
    for (IncidentField& field : sent.fields) {
        if (defects::Has(defects::Defect::kOtherRequest) && field.key == "log_text") {
            field.value.erase(field.value.size() / 2, 100);
        }
    }
    return SoundIncidentRequestJson(sent);
}

} // namespace tsr
