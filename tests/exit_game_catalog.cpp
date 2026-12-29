#include "exit_game_catalog.h"

#include <string>
#include <vector>

#include "game_profile.h"

extern "C" int catalog_builds(CatalogBuild* out, int most) {
    struct Names {
        std::string key, code, languages[CATALOG_LANGUAGES];
    };
    const auto builds = tsr::SupportedBuilds();
    static std::vector<Names> names(builds.size());
    for (int i = 0; i < int(builds.size()) && i < most; ++i) {
        const tsr::GameBuild& build = builds[size_t(i)];
        Names& own = names[size_t(i)];
        own.key = tsr::BuildKey(build);
        own.code = tsr::CodeBuildKey(build);
        out[i] = {own.key.c_str(), own.code.c_str(), build.title_id, tsr::FinishedLayer(build).app_ver, {build.eboot_sha256}, {}, 0};
        for (size_t eboot = 0; eboot < build.alternate_eboots.size() && eboot + 2 < CATALOG_EBOOTS; ++eboot) {
            out[i].eboots[eboot + 1] = build.alternate_eboots[eboot];
        }
        for (const tsr::TextLanguage& language : build.text_languages) {
            if (out[i].language_count == CATALOG_LANGUAGES) break;
            std::string& name = own.languages[out[i].language_count];
            name = language.key;
            out[i].languages[out[i].language_count++] = name.c_str();
        }
    }
    return int(builds.size());
}
