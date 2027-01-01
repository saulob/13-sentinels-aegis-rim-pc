// The real Asian edition CUSA18093 VERSION 01.02, for the tests of issues 3 and 5, only read.
#pragma once

#include "edition_lab.h"
#include "real_files.h"

namespace edition {

// Runs the check on the real edition where the player has it: in TSR_TEST_ASIA_102 or among the packages, by VERSION and not by
// APP_VER, which is 01.00 in both Asian versions. It is none of the nine supported builds, so none of them waits for it.
inline void OnRealEdition(void (*check)(const GameSource& source, const std::string& sfo)) {
    const char* named = std::getenv("TSR_TEST_ASIA_102");
    if (!named || !*named) {
        for (const realfiles::PackageFacts& facts : realfiles::EveryPackage()) {
            if (facts.title_id != "CUSA18093" || facts.sfo_version != "01.02") continue;
            realfiles::LayeredSource source;
            REQUIRE(source.Add(facts.path));
            check(source, source.Sfo());
            return;
        }
        std::printf("optional: outside the nine supported builds: none of the %zu packages here is CUSA18093 VERSION 01.02 (APP_VER 01.00), so nothing about "
                    "the real one is proven (needed: its whole base package in TSR_TEST_PACKAGES, or its extracted folder in TSR_TEST_ASIA_102)\n", realfiles::EveryPackage().size());
        return;
    }
    const fs::path folder = PathFromUtf8(named);
    const std::string sfo = fixture::Read(folder / "sce_sys" / "param.sfo");
    CHECK(EditionOfSfo(sfo) != nullptr);
    check(*OpenFolderSource(folder), sfo);
}

} // namespace edition
