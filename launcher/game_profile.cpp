#include "game_profile.h"

#include <algorithm>
#include <string_view>

namespace tsr {
namespace {

constexpr PackageLayer kBaseLayers[] = {{"01.00", "01.00", false}};
constexpr PackageLayer kUpdate101Layers[] = {{"01.00", "01.00", false}, {"01.01", "01.00", true}};
constexpr PackageLayer kUpdate102Layers[] = {{"01.00", "01.00", false}, {"01.02", "01.00", true}};
constexpr PackageLayer kEuropeBaseLayers[] = {{"01.00", "01.01", false}};
constexpr PackageLayer kEuropeUpdate101Layers[] = {{"01.00", "01.01", false}, {"01.01", "01.00", true}};
// Each Japanese update is laid over the base alone: 1.04 holds everything of 1.03 and does not open ROBO_PATCH2.CPK.
constexpr PackageLayer kJapanUpdate103Layers[] = {{"01.00", "01.00", false}, {"01.03", "01.00", true}};
constexpr PackageLayer kJapanUpdate104Layers[] = {{"01.00", "01.00", false}, {"01.04", "01.00", true}};
constexpr PackageLayer kAsiaBaseLayers[] = {{"01.00", "01.01", false}};

constexpr const char* kBaseFiles[] = {"ROBO_FR.CPK", "ROBO_GE.CPK", "ROBO_IT.CPK", "ROBO_SP.CPK"};
// Each update is laid over the base alone. 1.01 opens ROBO_PATCH_US.CPK, 1.02 also ROBO_PATCH2%s.CPK.
constexpr const char* kUpdate101Files[] = {"ROBO_FR.CPK", "ROBO_GE.CPK", "ROBO_IT.CPK", "ROBO_SP.CPK",
                                           "ROBO_PATCH_US.CPK", "sce_discmap_patch.plt"};
constexpr const char* kUpdate102Files[] = {
    "ROBO_FR.CPK",         "ROBO_GE.CPK",        "ROBO_IT.CPK",        "ROBO_SP.CPK",
    "ROBO_PATCH_US.CPK",   "ROBO_PATCH2_US.CPK", "ROBO_PATCH2_FR.CPK", "ROBO_PATCH2_GE.CPK",
    "ROBO_PATCH2_IT.CPK",  "ROBO_PATCH2_SP.CPK", "sce_discmap_patch.plt",
};

constexpr const char* kJapanUpdate103Files[] = {"ROBO_PATCH.CPK", "ROBO_PATCH2.CPK", "sce_discmap_patch.plt"};
constexpr const char* kJapanUpdate104Files[] = {"ROBO_PATCH.CPK", "sce_discmap_patch.plt"};
constexpr const char* kAsiaFiles[] = {"ROBO_TW.CPK"};
// EUR 1.01 also comes repackaged for older firmware: the same game, its eboot.bin differing only in the SDK version.
constexpr const char* kEuropeUpdate101Alternates[] = {"123730cd2ee9b1ebbed4a6cc2fe7854154aad82645ef12da15d7e34b82da6b28"};
constexpr const char* kEuropeUpdate101AlternateIdentities[] = {"113ca89794cc2b58b3d320396617e0f33256eeaacca84b109131cccdf2fddcd5"};

constexpr const char* kEuropeUpdate101AlternateModules[] = {"01d6f046f87c1b13b78c037541ff7c97f8a8d27864de901a4707d021067713d7",
                                                            "d2b9c44851a573c48a9afd1c74979eacd886e25abc9e10ef8c2418543a67b2de",
                                                            "4b428a5c07da49d041321a40a9d2862de58e5b37ae0bf33bdd8b358e1d8f795d"};
// ROBO_US.CPK, then kBaseFiles.
constexpr uint64_t kEuropeBaseArchiveSizes[] = {3814964040, 103580984, 103286064, 103839048, 103572792};

// The sce_module files of the real installations. USA 1.01 and Europe 1.01 ship none and run with their base's.
constexpr const char* kModulesUsa100[] = {"848c8fcaf423ea2a0dcc2c7caec35ad4579549ee208a0de653c1ff09fc47fdeb",
                                          "5c0b66d684eb83190f9d0ef487d3196d1423c8fed320ac3ff1e1cecbecd6bdc6",
                                          "0a27321f79ce7d5c20464174c6f9d6f3a3c58909e9e8fc18c4f61839761e15d5"};
constexpr const char* kModulesUsa102[] = {"5d8cf05d796c20ce928a57073348238dc80e29ed894cae558ba193c914cc7d5d",
                                          "e92d21426283cebe244ed070ca640ddb41dd7a340216d14c10ac880a6361dce5",
                                          "5935e1163a8a355b461bfd86fb3aa2458ea11f7355fd23f012e5487a4f135590"};
constexpr const char* kModulesJapan100[] = {"63d9c111e8dbac3febd7bc6a12f4f9010c186b6077912e23868934484d38fbb5",
                                            "f5dc7e276b111d1419a8396194a5d7ed38cc71818c1d87b09071e1b59d3a1272",
                                            "4149f55f5bd16ee37742713978e3e49b5e16f95bd1b526aad2f777183a024f0a"};
constexpr const char* kModulesAsia100[] = {"1134dd7992b58bfe818041ff140340c1fabd22542f07b4d16766bf24fc0ec5ea",
                                           "ad2ab8c60e09b87bf241ed59064232426780d07a26e4b37a49c3ab991f6212a9",
                                           "91183ec4e7085b8fc1f1f40570db7baad5f0d2152d091d0976f847fa3904e2b5"};

// The canonical identities of the same files.
constexpr const char* kModuleIdentitiesUsa100[] = {"5f8e2fe5c74a90cd8861bbffd39a13f090943e5e57cae9222650af6e4c1d06ca",
                                                   "c269f7337cda1f4527c78f0b1f3a5967bc9688ddadc68939bfc0ee8b54d75738",
                                                   "03d94343f6b56e1c7307dcfe4fcbb42181eb14a6bf65c7a551ab044c952cd441"};
constexpr const char* kModuleIdentitiesUsa102[] = {"077ff804998397204d59fe89671941164c996e1d68b0ca2fc4789651eacfdcb7",
                                                   "4678237f14aa53fd0315ea1701c907b473759815a713501b063b7f88f96fc96f",
                                                   "0f916c0efef49cff3d96bf18cd1a0abfda45773acb832174a7dfb3258c80926f"};
constexpr const char* kModuleIdentitiesJapan100[] = {"68a98296818ca37a44a99b09492b3d244b6b8084888dd720f4d41c9386d2b493",
                                                     "e9ff3637fd76b20e2693ed8c5e140af1560a846540fee144900d1b9c84814dc7",
                                                     "65364f390f328e56b45a0c07ddd6d20ef7b29fd09687db6d3cde71534e38bdd5"};
constexpr const char* kModuleIdentitiesAsia100[] = {"dd00dbf473c0cc23987f0bcad8024b833c086728ba6f0d0f4aacd0e7bafe4eab",
                                                    "5baa2493c48d099c2dc3bc3e4a1d6b09bbe5fa4e98d27b89df5b2bd95ee05d0e",
                                                    "8bcedaeb2fa6718e8f267119380a4d8fdac60ba0d1a360f06855c549f4beb599"};

constexpr const char* kBasePromptArchives[] = {"ROBO_US.CPK", "ROBO_FR.CPK", "ROBO_GE.CPK", "ROBO_IT.CPK", "ROBO_SP.CPK"};
// 1.02 reads its button atlas from the ROBO_PATCH2 archives and the manual pages from the base ones.
constexpr const char* kUpdatePromptArchives[] = {"ROBO_US.CPK",        "ROBO_FR.CPK",        "ROBO_GE.CPK",
                                                 "ROBO_IT.CPK",        "ROBO_SP.CPK",        "ROBO_PATCH2_US.CPK",
                                                 "ROBO_PATCH2_FR.CPK", "ROBO_PATCH2_GE.CPK", "ROBO_PATCH2_IT.CPK",
                                                 "ROBO_PATCH2_SP.CPK"};

constexpr const char* kJapanBasePromptArchives[] = {"ROBO.CPK"};
constexpr const char* kJapanUpdatePromptArchives[] = {"ROBO.CPK", "ROBO_PATCH.CPK"};
constexpr const char* kAsiaPromptArchives[] = {"ROBO_CN.CPK", "ROBO_TW.CPK"};

constexpr TextLanguage kLanguages[] = {
    {"english", "English", 1, "ROBO_US.CPK"}, {"french", "French", 2, "ROBO_FR.CPK"}, {"german", "German", 4, "ROBO_GE.CPK"},
    {"italian", "Italian", 5, "ROBO_IT.CPK"}, {"spanish", "Spanish", 3, "ROBO_SP.CPK"},
};

constexpr TextLanguage kJapaneseLanguages[] = {{"japanese", "Japanese", 0, "ROBO.CPK"}};
// The Asian executable mounts ROBO_CN.CPK alone for Simplified Chinese and lays ROBO_TW.CPK over it for any other
// language, Traditional Chinese being its own default.
constexpr TextLanguage kAsianLanguages[] = {
    {"tchinese", "Traditional Chinese", 10, "ROBO_TW.CPK"},
    {"schinese", "Simplified Chinese", 11, "ROBO_CN.CPK"},
};

// The game's three sceKernelIsNeoMode choices between 1920 x 1080 and 3840 x 2160: its display colour target, its depth
// target and the screen size getters every viewport and scene target reads (`mov reg, imm32`, both alternatives).
constexpr int kWidth = 0;
constexpr int kHeight = 1;

constexpr TsrResolutionSite kResolutionSites100[] = {
    {0x681781, 1, {0xb8}, 1920, kWidth},  {0x681786, 1, {0xb9}, 3840, kWidth},
    {0x68179c, 1, {0xb8}, 1080, kHeight}, {0x6817a1, 1, {0xb9}, 2160, kHeight},
    {0x6818d8, 1, {0xb8}, 1080, kHeight}, {0x6818dd, 1, {0xb9}, 2160, kHeight},
    {0x6818f3, 1, {0xb8}, 1920, kWidth},  {0x6818f8, 1, {0xb9}, 3840, kWidth},
    {0x68208c, 1, {0xb9}, 3840, kWidth},  {0x682091, 1, {0xb8}, 1920, kWidth},
    {0x6820ac, 1, {0xb9}, 2160, kHeight}, {0x6820b1, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSites101[] = {
    {0x683a11, 1, {0xb8}, 1920, kWidth},  {0x683a16, 1, {0xb9}, 3840, kWidth},
    {0x683a2c, 1, {0xb8}, 1080, kHeight}, {0x683a31, 1, {0xb9}, 2160, kHeight},
    {0x683b68, 1, {0xb8}, 1080, kHeight}, {0x683b6d, 1, {0xb9}, 2160, kHeight},
    {0x683b83, 1, {0xb8}, 1920, kWidth},  {0x683b88, 1, {0xb9}, 3840, kWidth},
    {0x68431c, 1, {0xb9}, 3840, kWidth},  {0x684321, 1, {0xb8}, 1920, kWidth},
    {0x68433c, 1, {0xb9}, 2160, kHeight}, {0x684341, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSites102[] = {
    {0x5bcfff, 1, {0xb8}, 1920, kWidth},  {0x5bd004, 1, {0xb9}, 3840, kWidth},
    {0x5bd01a, 1, {0xb8}, 1080, kHeight}, {0x5bd01f, 1, {0xb9}, 2160, kHeight},
    {0x5bd156, 1, {0xb8}, 1080, kHeight}, {0x5bd15b, 1, {0xb9}, 2160, kHeight},
    {0x5bd171, 1, {0xb8}, 1920, kWidth},  {0x5bd176, 1, {0xb9}, 3840, kWidth},
    {0x5bd8ec, 1, {0xb9}, 3840, kWidth},  {0x5bd8f1, 1, {0xb8}, 1920, kWidth},
    {0x5bd90c, 1, {0xb9}, 2160, kHeight}, {0x5bd911, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSitesJapan100[] = {
    {0x614f9f, 1, {0xb8}, 1920, kWidth},  {0x614fa4, 1, {0xb9}, 3840, kWidth},
    {0x614fba, 1, {0xb8}, 1080, kHeight}, {0x614fbf, 1, {0xb9}, 2160, kHeight},
    {0x61517e, 1, {0xb8}, 1080, kHeight}, {0x615183, 1, {0xb9}, 2160, kHeight},
    {0x615199, 1, {0xb8}, 1920, kWidth},  {0x61519e, 1, {0xb9}, 3840, kWidth},
    {0x615a6c, 1, {0xb9}, 3840, kWidth},  {0x615a71, 1, {0xb8}, 1920, kWidth},
    {0x615a8c, 1, {0xb9}, 2160, kHeight}, {0x615a91, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSitesJapan103[] = {
    {0x681eb1, 1, {0xb8}, 1920, kWidth},  {0x681eb6, 1, {0xb9}, 3840, kWidth},
    {0x681ecc, 1, {0xb8}, 1080, kHeight}, {0x681ed1, 1, {0xb9}, 2160, kHeight},
    {0x682008, 1, {0xb8}, 1080, kHeight}, {0x68200d, 1, {0xb9}, 2160, kHeight},
    {0x682023, 1, {0xb8}, 1920, kWidth},  {0x682028, 1, {0xb9}, 3840, kWidth},
    {0x6827bc, 1, {0xb9}, 3840, kWidth},  {0x6827c1, 1, {0xb8}, 1920, kWidth},
    {0x6827dc, 1, {0xb9}, 2160, kHeight}, {0x6827e1, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSitesJapan104[] = {
    {0x5bb28f, 1, {0xb8}, 1920, kWidth},  {0x5bb294, 1, {0xb9}, 3840, kWidth},
    {0x5bb2aa, 1, {0xb8}, 1080, kHeight}, {0x5bb2af, 1, {0xb9}, 2160, kHeight},
    {0x5bb3e6, 1, {0xb8}, 1080, kHeight}, {0x5bb3eb, 1, {0xb9}, 2160, kHeight},
    {0x5bb401, 1, {0xb8}, 1920, kWidth},  {0x5bb406, 1, {0xb9}, 3840, kWidth},
    {0x5bbb7c, 1, {0xb9}, 3840, kWidth},  {0x5bbb81, 1, {0xb8}, 1920, kWidth},
    {0x5bbb9c, 1, {0xb9}, 2160, kHeight}, {0x5bbba1, 1, {0xb8}, 1080, kHeight},
};

constexpr TsrResolutionSite kResolutionSitesAsia100[] = {
    {0x6878bf, 1, {0xb8}, 1920, kWidth},  {0x6878c4, 1, {0xb9}, 3840, kWidth},
    {0x6878da, 1, {0xb8}, 1080, kHeight}, {0x6878df, 1, {0xb9}, 2160, kHeight},
    {0x687a9e, 1, {0xb8}, 1080, kHeight}, {0x687aa3, 1, {0xb9}, 2160, kHeight},
    {0x687ab9, 1, {0xb8}, 1920, kWidth},  {0x687abe, 1, {0xb9}, 3840, kWidth},
    {0x68839c, 1, {0xb9}, 3840, kWidth},  {0x6883a1, 1, {0xb8}, 1920, kWidth},
    {0x6883bc, 1, {0xb9}, 2160, kHeight}, {0x6883c1, 1, {0xb8}, 1080, kHeight},
};

constexpr char kUsaContent[] = "UP0177-CUSA19610_00-13SENTINELSEFIGS";
constexpr char kEuropeContent[] = "EP0177-CUSA19620_00-13SENTINELSEFIGS";
constexpr char kJapanContent[] = "JP0005-CUSA10602_00-13K0000000000000";
constexpr char kAsiaContent[] = "HP0177-CUSA18093_00-13K0000000000000";

constexpr GameBuild kGameBuilds[] = {
    {.title_id = "CUSA19610", .content_id = kUsaContent, .version = "1.00", .folder = "CUSA19610-1.00",
     .eboot_sha256 = "cf7e90939842b3c9c02f9116e26c2e398610312217fea05d52a1595c60ed5950", .regional_archive = "ROBO_US.CPK",
     .extra_files = kBaseFiles, .label = "CUSA19610 1.00 USA", .region = "USA", .layers = kBaseLayers,
     .resolution_sites = kResolutionSites100, .text_languages = kLanguages,
     .prompt_archives = kBasePromptArchives, .english_voices = false, .prompt_patch = "1.00", .voice_archive = "ROBO_US.CPK",
     .modules = kModulesUsa100,
     .eboot_canonical_sha256 = "cbea75bb31b470b5bd21342ccdad1b652e06f8bb0ae326adf7664f08b8d4a9cf",
     .module_canonical_sha256 = kModuleIdentitiesUsa100},
    {.title_id = "CUSA19610", .content_id = kUsaContent, .version = "1.01", .folder = "CUSA19610-1.01",
     .eboot_sha256 = "dafcc5f005da0eb74f7289c6dad4e8b8079a400e4832b3bc0a47b1c26a050533", .regional_archive = "ROBO_US.CPK",
     .extra_files = kUpdate101Files, .label = "CUSA19610 1.01 USA", .region = "USA", .layers = kUpdate101Layers,
     .resolution_sites = kResolutionSites101, .text_languages = kLanguages,
     .prompt_archives = kBasePromptArchives, .english_voices = true, .prompt_patch = "1.00", .voice_archive = "ROBO_US.CPK",
     .english_voice_archive = "ROBO_PATCH_US.CPK", .modules = kModulesUsa100,
     .eboot_canonical_sha256 = "eab1790e2a612f2d679a03cc844a89d105a5d241ebb316910e5f9ab8b6c8b19c",
     .module_canonical_sha256 = kModuleIdentitiesUsa100},
    {.title_id = "CUSA19610", .content_id = kUsaContent, .version = "1.02", .folder = "CUSA19610-1.02",
     .eboot_sha256 = "075250099ba56c2e8f35b4dc8d35b25c5f98304e45c8546c790d56fe87803ff1", .regional_archive = "ROBO_US.CPK",
     .extra_files = kUpdate102Files, .label = "CUSA19610 1.02 USA", .region = "USA", .layers = kUpdate102Layers,
     .resolution_sites = kResolutionSites102, .text_languages = kLanguages,
     .prompt_archives = kUpdatePromptArchives, .english_voices = true, .prompt_patch = "1.02", .voice_archive = "ROBO_US.CPK",
     .english_voice_archive = "ROBO_PATCH_US.CPK", .update_modules = true, .modules = kModulesUsa102,
     .eboot_canonical_sha256 = "3cc2803ef88bb34f50f450d4880b8278c5c46e1a7b9bc467bcef24b6f63a69bc",
     .module_canonical_sha256 = kModuleIdentitiesUsa102},
    // The European executables are the American ones: 1.00 differs only in its build date and link fingerprint, 1.01 not at all.
    {.title_id = "CUSA19620", .content_id = kEuropeContent, .version = "1.00", .folder = "CUSA19620-1.00",
     .eboot_sha256 = "e4df1d07de8afac5f55c91ea5f54f86f8b3c9999ca7e2ac3d602d04ea11490e1", .regional_archive = "ROBO_US.CPK",
     .extra_files = kBaseFiles, .label = "CUSA19620 1.00 Europe", .region = "Europe", .layers = kEuropeBaseLayers,
     .resolution_sites = kResolutionSites100, .text_languages = kLanguages,
     .prompt_archives = kBasePromptArchives, .english_voices = false, .prompt_patch = "eu-1.00", .voice_archive = "ROBO_US.CPK",
     .code_build = "CUSA19610-1.00", .modules = kModulesUsa100,
     .eboot_canonical_sha256 = "bd385168404370a8ea89e758bf48197cfe3111947e3e74c2eb1be5a192f03cf1",
     .module_canonical_sha256 = kModuleIdentitiesUsa100, .archive_sizes = kEuropeBaseArchiveSizes},
    {.title_id = "CUSA19620", .content_id = kEuropeContent, .version = "1.01", .folder = "CUSA19620-1.01",
     .eboot_sha256 = "dafcc5f005da0eb74f7289c6dad4e8b8079a400e4832b3bc0a47b1c26a050533", .regional_archive = "ROBO_US.CPK",
     .extra_files = kUpdate101Files, .label = "CUSA19620 1.01 Europe", .region = "Europe", .layers = kEuropeUpdate101Layers,
     .resolution_sites = kResolutionSites101, .text_languages = kLanguages,
     .prompt_archives = kBasePromptArchives, .english_voices = true, .prompt_patch = "eu-1.00", .voice_archive = "ROBO_US.CPK",
     .english_voice_archive = "ROBO_PATCH_US.CPK", .code_build = "CUSA19610-1.01", .alternate_eboots = kEuropeUpdate101Alternates,
     .modules = kModulesUsa100,
     .eboot_canonical_sha256 = "eab1790e2a612f2d679a03cc844a89d105a5d241ebb316910e5f9ab8b6c8b19c",
     .alternate_canonical_sha256 = kEuropeUpdate101AlternateIdentities,
     .module_canonical_sha256 = kModuleIdentitiesUsa100, .alternate_modules = kEuropeUpdate101AlternateModules},
    {.title_id = "CUSA10602", .content_id = kJapanContent, .version = "1.00", .folder = "CUSA10602-1.00",
     .eboot_sha256 = "6d6f67ce332091875c56d211a60d1158075e6516afc0b188029ed420dee85d0c", .regional_archive = "ROBO.CPK",
     .extra_files = {}, .label = "CUSA10602 1.00 Japan", .region = "Japan", .layers = kBaseLayers,
     .resolution_sites = kResolutionSitesJapan100, .text_languages = kJapaneseLanguages,
     .prompt_archives = kJapanBasePromptArchives, .english_voices = false, .prompt_patch = "jp-1.00", .voice_archive = "ROBO.CPK",
     .modules = kModulesJapan100,
     .eboot_canonical_sha256 = "2c66fed6e23c558e32655812889dbae99a1c0514c032a81415df983c476f36cb",
     .module_canonical_sha256 = kModuleIdentitiesJapan100},
    {.title_id = "CUSA10602", .content_id = kJapanContent, .version = "1.03", .folder = "CUSA10602-1.03",
     .eboot_sha256 = "fdd1b5ad5d8a42caf81397f19dc53914bcc927fe06fd077845d425528e07c11a", .regional_archive = "ROBO.CPK",
     .extra_files = kJapanUpdate103Files, .label = "CUSA10602 1.03 Japan", .region = "Japan", .layers = kJapanUpdate103Layers,
     .resolution_sites = kResolutionSitesJapan103, .text_languages = kJapaneseLanguages,
     .prompt_archives = kJapanUpdatePromptArchives, .english_voices = false, .prompt_patch = "jp-1.03",
     .voice_archive = "ROBO_PATCH.CPK", .update_modules = true, .modules = kModulesUsa100,
     .eboot_canonical_sha256 = "60c3bfcb6e605c96c014c445980c3fb8398a443a06dba16a2e40e75af3931939",
     .module_canonical_sha256 = kModuleIdentitiesUsa100},
    {.title_id = "CUSA10602", .content_id = kJapanContent, .version = "1.04", .folder = "CUSA10602-1.04",
     .eboot_sha256 = "3bcaeac50607e4ded31b5123a4170f646bdb0441a070fe9ce6757dfd60c4fbcb", .regional_archive = "ROBO.CPK",
     .extra_files = kJapanUpdate104Files, .label = "CUSA10602 1.04 Japan", .region = "Japan", .layers = kJapanUpdate104Layers,
     .resolution_sites = kResolutionSitesJapan104, .text_languages = kJapaneseLanguages,
     .prompt_archives = kJapanUpdatePromptArchives, .english_voices = true, .prompt_patch = "jp-1.04",
     .voice_archive = "ROBO_PATCH.CPK", .english_voice_archive = "ROBO_PATCH.CPK", .update_modules = true,
     .modules = kModulesUsa102,
     .eboot_canonical_sha256 = "81f144144e15406e927a3a55a6dd0e3eff40a3fbed830824f22c1c25e6d1b20c",
     .module_canonical_sha256 = kModuleIdentitiesUsa102},
    {.title_id = "CUSA18093", .content_id = kAsiaContent, .version = "1.00", .folder = "CUSA18093-1.00",
     .eboot_sha256 = "dd6d54e99b1246dbecd1fa9556bf90e58fe6ff5cfdf01f010bfd9a4c6c572bcf", .regional_archive = "ROBO_CN.CPK",
     .extra_files = kAsiaFiles, .label = "CUSA18093 1.00 Asia", .region = "Asia", .layers = kAsiaBaseLayers,
     .resolution_sites = kResolutionSitesAsia100, .text_languages = kAsianLanguages,
     .prompt_archives = kAsiaPromptArchives, .english_voices = false, .prompt_patch = "asia-1.00", .voice_archive = "ROBO_CN.CPK",
     .modules = kModulesAsia100,
     .eboot_canonical_sha256 = "f9b55ff56b5c83716e9e67b0d84aee2ee4820d9baaa98606a3345705ca03af9a",
     .module_canonical_sha256 = kModuleIdentitiesAsia100},
};

// As its one report shows it (github issue 5).
constexpr RecognizedEdition::File kAsia102Archives[] = {
    {"ROBO_CN.CPK", 3860292400},      {"ROBO_KO.CPK", 1116175960},      {"ROBO_TW.CPK", 1124202072},
    {"ROBO_PATCH2_CN.CPK", 615448008}, {"ROBO_PATCH2_KO.CPK", 3437120}, {"ROBO_PATCH2_TW.CPK", 5012016},
};
constexpr const char* kAsia102Modules[] = {"a8a1fe7c9fe728c54a188e96f6df09e639dd79bcee09c54700bca72dfe3c220d",
                                           "70ad28f25c59f26e31f7d41c99623b6c3867a75a3c2cc0769344239aee86f5be",
                                           "c4248504d66deefd698caf38edd0f884a2e05e5839795b22dadeb2b0108ea61d"};
// As its one report shows it (13S-2HFTUB); its modules are those of the Japanese 1.00.
constexpr RecognizedEdition::File kAsia100Archives[] = {{"ROBO_CN.CPK", 3860292400}, {"ROBO_KO.CPK", 1116175960}, {"ROBO_TW.CPK", 1124202072}};
constexpr RecognizedEdition kRecognizedEditions[] = {
    {.title_id = "CUSA18093", .content_id = kAsiaContent, .layer = {"01.00", "01.02", false},
     .label = "CUSA18093 Asia, VERSION 01.02", .region = "Asia", .archives = kAsia102Archives, .eboot = {"eboot.bin", 14687079},
     .eboot_sha256 = "4efe0907a8705486ad123c938729c775fa32ed3f4875a82f75b8b5672a8ea1d6", .modules = kAsia102Modules},
    {.title_id = "CUSA18093", .content_id = kAsiaContent, .layer = {"01.00", "01.00", false},
     .label = "CUSA18093 Asia, VERSION 01.00", .region = "Asia", .archives = kAsia100Archives, .eboot = {"eboot.bin", 15999845},
     .eboot_sha256 = "3cf17364284714c4dceb711f30bf8d4e6f1d619dca670eaf13067b203fa88297", .modules = kModulesJapan100},
};

// As github issue 4 and later player reports show it; the last two modules are the registered ones.
constexpr const char* kEurope100ReportedModules[] = {"563d2245c3527c63c68aa20ab0fefd43d5be6b726701ce4e8bf73c31a15901ea",
                                                     "5c0b66d684eb83190f9d0ef487d3196d1423c8fed320ac3ff1e1cecbecd6bdc6",
                                                     "0a27321f79ce7d5c20464174c6f9d6f3a3c58909e9e8fc18c4f61839761e15d5"};
constexpr ReportedVariant kReportedVariants[] = {
    {"CUSA19620-1.00", "bcee9bea5f6a146efbdec240cfd6cf43ce8bdc63165b2d4aebc7feac9a4f8039", kEurope100ReportedModules},
};

bool SameLayer(const PackageLayer& a, const PackageLayer& b) {
    return std::string_view(a.app_ver) == b.app_ver && std::string_view(a.sfo_version) == b.sfo_version && a.update == b.update;
}

bool HasModule(const GameBuild& build, size_t module, std::string_view sha256) {
    return module < build.modules.size() && sha256 == build.modules[module];
}

std::string DisplayVersion(std::string_view version) {
    return std::string(version.size() > 1 && version.front() == '0' ? version.substr(1) : version);
}

} // namespace

std::span<const GameBuild> SupportedBuilds() {
    return kGameBuilds;
}

std::span<const RecognizedEdition> RecognizedEditions() {
    return kRecognizedEditions;
}

std::span<const ReportedVariant> ReportedVariants() {
    return kReportedVariants;
}

const ReportedVariant* ReportedVariantOf(const GameBuild& build, std::string_view eboot_sha256,
                                         std::span<const ReportedVariant> variants) {
    for (const ReportedVariant& variant : variants) {
        if (eboot_sha256 == variant.eboot_sha256 && BuildKey(build) == variant.build) {
            return &variant;
        }
    }
    return nullptr;
}

bool SameEdition(const GameBuild& a, const GameBuild& b) {
    return std::string_view(a.title_id) == b.title_id && std::string_view(a.edition) == b.edition;
}

std::string BuildKey(const GameBuild& build) {
    return std::string(build.title_id) + "-" + build.version + (build.edition[0] ? "-" : "") + build.edition;
}

const PackageLayer& FinishedLayer(const GameBuild& build) {
    return build.layers.back();
}

std::string BuildMetadataText(const GameBuild& build) {
    const PackageLayer& finished = FinishedLayer(build);
    return "APP_VER " + DisplayVersion(finished.app_ver) + " \xC2\xB7 VERSION " + DisplayVersion(finished.sfo_version);
}

const GameBuild* BaseBuildOf(const GameBuild& build, std::span<const GameBuild> builds) {
    if (!IsUpdateBuild(build)) {
        return nullptr;
    }
    for (const GameBuild& candidate : builds) {
        if (SameEdition(candidate, build) && candidate.layers.size() == 1 &&
            SameLayer(candidate.layers.front(), build.layers.front())) {
            return &candidate;
        }
    }
    return nullptr;
}

const GameBuild* UpdateOf(const GameBuild& base, std::span<const GameBuild> builds) {
    for (const GameBuild& candidate : builds) {
        if (BaseBuildOf(candidate, builds) == &base) {
            return &candidate;
        }
    }
    return nullptr;
}

std::string BuildsWithModule(size_t module, std::string_view sha256, std::span<const GameBuild> builds) {
    std::string labels;
    for (const GameBuild& build : builds) {
        if (HasModule(build, module, sha256)) {
            labels += (labels.empty() ? "" : ", ") + std::string(build.label);
        }
    }
    return labels;
}

std::span<const TextLanguage> TextLanguagesOf(const GameBuild* build) {
    return build ? build->text_languages : std::span<const TextLanguage>(kLanguages);
}

bool RestrictedToNativeResolution(const GameBuild* build) {
    return build && build->resolution_sites.empty();
}

const TextLanguage& ResolveTextLanguage(std::span<const TextLanguage> languages, std::string_view key) {
    for (const TextLanguage& language : languages) {
        if (language.key == key) {
            return language;
        }
    }
    return languages.front();
}

std::string SupportedBuildsText() {
    const std::span<const GameBuild> builds = SupportedBuilds();
    std::string text;
    for (size_t i = 0; i < builds.size(); ++i) {
        if (i > 0 && std::string_view(builds[i].title_id) == builds[i - 1].title_id) {
            text += ", ";
        } else {
            text += i == 0 ? "" : "; ";
            text += std::string(builds[i].title_id) + " " + builds[i].region + " ";
        }
        text += builds[i].version;
    }
    return text;
}

bool IsBuildExecutable(const GameBuild& build, std::string_view sha256) {
    if (sha256 == build.eboot_sha256) {
        return true;
    }
    for (const char* alternate : build.alternate_eboots) {
        if (sha256 == alternate) {
            return true;
        }
    }
    return false;
}

bool IsBuildCanonical(const GameBuild& build, std::string_view canonical_sha256) {
    const std::span<const char* const> alternates = build.alternate_canonical_sha256;
    return !canonical_sha256.empty() && (canonical_sha256 == build.eboot_canonical_sha256 ||
                                         std::find(alternates.begin(), alternates.end(), canonical_sha256) != alternates.end());
}

std::string CodeBuildKey(const GameBuild& build) {
    return build.code_build[0] ? std::string(build.code_build) : BuildKey(build);
}

} // namespace tsr
