#define IncidentRequestJson SoundIncidentRequestJson
#define IncidentPreviewText SoundIncidentPreviewText
#include "../../launcher/incident_report.cpp"
#undef IncidentRequestJson
#undef IncidentPreviewText

#include "defects.h"

namespace tsr {

using defects::Defect;

std::string IncidentRequestJson(const IncidentPackage& package) {
    IncidentPackage sent = package;
    if (defects::Has(Defect::kCutInJson)) sent.fields.back().value.resize(sent.fields.back().value.size() / 2);
    return SoundIncidentRequestJson(sent);
}

std::string IncidentPreviewText(const IncidentPackage& package) {
    IncidentPackage shown = package;
    if (defects::Has(Defect::kOtherPreview)) shown.fields.back().value.resize(shown.fields.back().value.size() / 2);
    return SoundIncidentPreviewText(shown);
}

} // namespace tsr
