// The first program of a release run: what every other test stands on. The nine builds, their real images, and the Portuguese
// (Brazil) resources in the program. When it fails, the run stops there.
#include "announced.h"

#include <set>

#include "localization/picture_pack.h"
#include "localization/text_corpus.h"
#include "mods/mod_game.h"

namespace {

using namespace tsr;
using namespace tsr::localization;
using fixture::About;
using fixture::Skip;

constexpr std::string_view kNineBuilds[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                            "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
constexpr std::string_view kReplacedLanguages[] = {"english", "japanese", "tchinese", "schinese"};

void NineBuilds() {
    std::set<std::string> known, executables;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        known.insert(BuildKey(build));
        executables.insert(std::string(build.eboot_sha256));
        CHECK(std::string_view(build.eboot_sha256).size() == 64 && !build.text_languages.empty());
        CHECK(std::ranges::any_of(kReplacedLanguages, [&](std::string_view language) { return mods::LanguageNamed(build, language) != nullptr; }));
    }
    CHECK(known == std::set<std::string>(std::begin(kNineBuilds), std::end(kNineBuilds)));
    CHECK(executables.size() >= 7); // the regions that share an executable are two
}

void RealImages() {
    const char* const named = std::getenv("TSR_TEST_IMAGES");
    if (!named || !*named) return Skip("the real boot images of the nine builds (TSR_TEST_IMAGES)");
    for (const std::string_view build : kNineBuilds) {
        const About about{std::string(build)};
        std::ifstream file(PathFromUtf8(named) / build / "boot.bin", std::ios::binary);
        char magic[8] = {};
        CHECK(bool(file.read(magic, sizeof(magic))) && std::string_view(magic, sizeof(magic)) == "TSRBOOT1");
        file.seekg(0, std::ios::end);
        CHECK(file.tellg() > (std::streamoff(16) << 20));
    }
}

size_t WholePictures(std::span<const EmbeddedFile> files) {
    size_t whole = 0;
    for (const EmbeddedFile& file : files) {
        const std::optional<PicturePack> pack = ParsePicturePack({file.data, file.size});
        whole += pack && !pack->path.empty() && !pack->targets.empty();
    }
    return whole;
}

void PortugueseResources() {
    const TextCorpus& corpus = ActiveTextCorpus();
    for (const std::string& error : corpus.errors) std::printf("  %s\n", error.c_str());
    CHECK(corpus.errors.empty() && corpus.size() > 20000 && corpus.letters.size() > 10);
    CHECK(PortugueseBrazilOffered() && PortugueseBrazilOffered(corpus));
    const auto pictures = ActiveVisualFiles();
    CHECK(pictures.size() > 50 && WholePictures(pictures) == pictures.size());
    const auto [texts, visuals] = EmbeddedStamps();
    CHECK(texts.size() > 64 && visuals.size() > 64);
    std::printf("note: %zu texts and %zu picture packs in the program\n", corpus.size(), pictures.size());
}

// Counterproofs: a cut or changed resource, and a corpus without its texts, are told.
void DamagedResources() {
    const auto pictures = ActiveVisualFiles();
    REQUIRE(!pictures.empty());
    const EmbeddedFile& picture = pictures.front();
    const EmbeddedFile cut{picture.name, picture.data, picture.size - 1};
    CHECK(WholePictures(std::span(&cut, 1)) == 0);
    std::vector<uint8_t> changed(picture.data, picture.data + picture.size);
    changed[0] ^= 1;
    const EmbeddedFile other{picture.name, changed.data(), changed.size()};
    CHECK(WholePictures(std::span(&other, 1)) == 0);

    const auto files = EmbeddedCorpusFiles();
    REQUIRE(files.size() > 1);
    const auto largest = std::ranges::max_element(files, {}, &EmbeddedFile::size);
    std::vector<EmbeddedFile> damaged(files.begin(), files.end());
    damaged[size_t(largest - files.begin())].size /= 2;
    CHECK(!LoadTextCorpus(damaged).errors.empty());
    CHECK(!PortugueseBrazilOffered(LoadTextCorpus({})));
}

constexpr fixture::Scenario kScenarios[] = {
    {1401, "the nine supported builds, each with a language Portuguese (Brazil) takes the place of", NineBuilds},
    {1402, "the real boot images of the nine builds", RealImages},
    {1403, "the texts and pictures of Portuguese (Brazil) in the program, whole and offered", PortugueseResources},
    {1404, "counterproof: damaged resources", DamagedResources},
};

} // namespace

int main(int argc, char** argv) {
    return fixture::RunAnnounced<kScenarios>("first checks of the release", argc, argv);
}
