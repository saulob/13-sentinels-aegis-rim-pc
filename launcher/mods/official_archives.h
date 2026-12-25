// The archives of the official packages, by the SHA-256 of the table of contents as each stores it. An archive with another
// table is not an official one, whatever the package around it says.
#pragma once

#include <string_view>

namespace tsr::mods {

struct OfficialArchive {
    std::string_view name;
    std::string_view toc_sha256;
};

inline constexpr OfficialArchive kOfficialArchives[] = {
    // USA and Europe 1.00; the French archive is the only one that differs.
    {"ROBO_US.CPK", "b887828a174f825c8c5888ffbd6fd22232dd34b6a92a2dcfae5a9256aa5fa271"},
    {"ROBO_FR.CPK", "3b1568002980632a215fb686cc2be324645934260dd54f60fac1136bd3b26ce3"},
    {"ROBO_FR.CPK", "3a1cd2cde27b27fdd42e00bb84c5c417b8b80565dd89b43f7aecfb829a6aee73"},
    {"ROBO_GE.CPK", "80c9df467bcbcc665994dfc6d8177dc85fa36881ac750ca8361362f7577ead62"},
    {"ROBO_IT.CPK", "887c290661ef7173a45ac3b26001d24a28b7d334768ea38e2072b18a592cdbf1"},
    {"ROBO_SP.CPK", "2b6be2fc9d668f483954a1eeba0f2bbac5132ecbffe0cd70139a5bcb46d08339"},
    // USA and Europe 1.01, and USA 1.02.
    {"ROBO_PATCH_US.CPK", "067c56d7196ea396daeb7450167c1181c5f3401d3ccda238934d14c23bd83d91"},
    {"ROBO_PATCH2_US.CPK", "2c3f2501856a4e58c63501ca318a35a72be0f580ab0e22c509e4edf188180d0d"},
    {"ROBO_PATCH2_FR.CPK", "a3774e7670d41820bdc7ac0003d14539774fdfb3c8f50689fe13b1df23f4d0d3"},
    {"ROBO_PATCH2_GE.CPK", "a0bd432a52dfe141f1819a8bd8bcf3be60928e0b38077d58a498ff017161632a"},
    {"ROBO_PATCH2_IT.CPK", "ba69e947b37a8195a2ade3a5e64305a044494ba20497ca3df8c52b7c60b91d3a"},
    {"ROBO_PATCH2_SP.CPK", "5bf5fb72f402cab0510776c8b5df340a1ff055a62734a0aa9cbb5cf6684330d0"},
    // Japan 1.00, 1.03 and 1.04.
    {"ROBO.CPK", "ccd48af95ea8239d783e85d0e335963e3eefda43fdca04b9d1054079cf56ffa8"},
    {"ROBO_PATCH.CPK", "2ffeb9cf2303cbaa7e098301933a508075ccc15615ecadd74cea312e1e1970ef"},
    {"ROBO_PATCH2.CPK", "982ba0cfa832c4d4f0985b06ccc7536d75cb2950a80f5f3aea442ce37cf9eaa9"},
    {"ROBO_PATCH.CPK", "5b19c461c43b8ce213027da97be662e78d7783633073711411642dc3e2d647bf"},
    // Asia 1.00.
    {"ROBO_CN.CPK", "d2c3c891fd3539dc567ca532243667e3894c3dc8d9afe747863877d2c0a3ed1f"},
    {"ROBO_TW.CPK", "668aa8b282c7fbc09242bf629436d12ff7ca0b7d103beceba4d06fe6e9e4b703"},
};

} // namespace tsr::mods
