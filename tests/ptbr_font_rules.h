// Portuguese (Brazil) beside mods that replace a font of the game: whose font is used, which letters it gets and what stays on.
#pragma once

#include "localization/font_choice.h"
#include "ptbr_rules.h"

namespace ptbr {

inline constexpr char kFont[] = "other/font.ftx", kBoldFont[] = "other/fontbt.ftx", kFontMod[] = "fonts";
inline constexpr int kSignLeft = 30, kSignRight = 33, kSignTop = 28, kSignBottom = 34; // right of every made-up letter

// The game's font with a sign beside each letter, which tells whose letters are drawn, and these left blank.
inline std::string FontOfAMod(const Fonts& fonts, const std::set<uint32_t>& blank = {}, bool full = false) {
    Picture picture = PictureOf(Bytes(fonts.made.texture));
    for (uint32_t code = 0x21; code <= 0xFF; ++code) {
        const int cell = RecordAt(Bytes(fonts.made.page), code).cell;
        if (!cell) continue;
        picture.Fill(cell, kSignLeft, kSignRight, kSignTop, kSignBottom);
        if (!blank.contains(code)) continue;
        for (int y = 0; y < kCellHigh; ++y) {
            for (int x = 0; x < kCellWide; ++x) picture.At(cell, x, y) = 0;
        }
    }
    const int cells = full ? kAtlasHeight / kCellHigh * kCellsAcross : 0;
    for (int cell = kFirstFreeRow * kCellsAcross; cell < cells; ++cell) picture.Fill(cell, 10, 20, 20, 40);
    return AtlasFile(picture);
}
inline bool HasSign(const Picture& picture, int cell) { return picture.At(cell, kSignLeft + 1, kSignTop + 2) != 0; }

inline ModSource FontMod(const Game& game, const std::string& texture, const std::string& id = kFontMod, const std::string& path = kFont) {
    ModSource mod = EmptyMod(id);
    AddFile(mod, path, texture, game.fonts.made.texture);
    return mod;
}
inline void StartWithMods(Game& game, const std::string& mods) { game.Start(CorpusFor(), {{kTextLanguageKey, "portuguese_brazil"}, {kEnabledModsKey, mods}}); }

// Every letter of the translation is drawn in the first font as the game sees it, and `signed_ones` says whose they are.
inline std::string LettersOfTheFirstFont(const Game& game, bool signed_ones) {
    const Picture picture = PictureOf(Bytes(game.Entry(kFont)));
    std::set<uint32_t> codes = LettersOf(kBrazilian);
    codes.insert({'A', 'a', 'z', '9'});
    for (const uint32_t code : codes) {
        const int cell = RecordAt(game.fonts.Page(0, game.image), code).cell;
        const std::vector<uint8_t> drawn = picture.Cell(cell);
        WANT(cell > 0 && std::ranges::any_of(drawn, [](uint8_t value) { return value != 0; }));
        if (code != 0xAA && code != 0xBA) WANT(HasSign(picture, cell) == signed_ones);
    }
    return {};
}

// The running game holds the files of its mods, so a mod goes once the game has ended.
inline std::string TakeOut(Game& game, const std::string& id) {
    game.Stop();
    installfs::FsError error;
    return RemoveMod(game.mods, id, error) ? std::string() : "the mod stays: " + error.Describe();
}

// A mod's font that has every letter is used byte for byte.
inline std::string WholeFontOfAModIsUsed() {
    Game game("CUSA19620-1.00", Fonts(std::set<uint32_t>()));
    const std::string theirs = FontOfAMod(game.fonts);
    PutMod(game.mods, FontMod(game, theirs));
    StartWithMods(game, kFontMod);
    WANT(game.Entry(kFont) == theirs && game.Entry(kBoldFont) == game.fonts.made.texture && game.image == game.fonts.image);
    const std::vector<std::string> told = LinesOf(game.log, "PTBR_FONT_OF_MOD");
    WANT(told.size() == 1 && FieldOf(told[0], "mod") == kFontMod && FieldOf(told[0], "added") == "0");
    return ShowsTranslation(game, "English");
}
// The letters a mod's font lacks are added to a copy of it: no other cell changes, and the mod's file stays.
inline std::string FontOfAModIsCompleted() {
    Game game;
    const std::string theirs = FontOfAMod(game.fonts);
    PutMod(game.mods, FontMod(game, theirs));
    const Snapshot before = Take(game.mods / kFontMod);
    StartWithMods(game, kFontMod);
    if (const std::string wrong = LettersOfTheFirstFont(game, true); !wrong.empty()) return wrong;
    const Picture mod = PictureOf(Bytes(theirs)), seen = PictureOf(Bytes(game.Entry(kFont)));
    std::set<int> added;
    for (const uint32_t code : kWesternAbsent) added.insert(RecordAt(game.fonts.Page(0, game.image), code).cell);
    WANT(added.size() == kWesternAbsent.size());
    for (int cell = 0; cell < kCellsAcross * (kAtlasHeight / kCellHigh); ++cell) WANT(added.contains(cell) || seen.Cell(cell) == mod.Cell(cell));
    const std::vector<std::string> told = LinesOf(game.log, "PTBR_FONT_OF_MOD");
    WANT(told.size() == 1 && FieldOf(told[0], "added") == std::to_string(kWesternAbsent.size()) && LinesOf(game.log, "PTBR_FONT_LEFT_OUT").empty());
    WANT(Take(game.mods / kFontMod) == before);
    return ShowsTranslation(game, "English");
}
// A letter that the mod's font leaves blank is a missing one, whatever the letter table says.
inline std::string BlankLettersOfAModAreAdded() {
    Game game;
    PutMod(game.mods, FontMod(game, FontOfAMod(game.fonts, {0xE9, 0xED})));
    StartWithMods(game, kFontMod);
    const std::vector<std::string> told = LinesOf(game.log, "PTBR_FONT_OF_MOD");
    WANT(told.size() == 1 && FieldOf(told[0], "added") == std::to_string(kWesternAbsent.size() + 2));
    if (const std::string wrong = LettersOfTheFirstFont(game, true); !wrong.empty()) return wrong;
    return ShowsTranslation(game, "English");
}
// A font that cannot take the letters is left out for the game's own, and nothing else is: neither the translation nor what
// else the same mod changes.
inline std::string UnfitFontsAreLeftOut() {
    Game game;
    const std::string ours = game.fonts.made.texture;
    const std::pair<const char*, std::string> unfit[] = {
        {"its picture is of another kind", "FTEX" + std::string(ours.size() - 4, 'x')},
        {"it lacks characters that the game's own font has", FontOfAMod(game.fonts, {'A'})},
        {"no room", FontOfAMod(game.fonts, {}, true)},
    };
    for (const auto& [why, theirs] : unfit) {
        ModSource mod = FontMod(game, theirs);
        AddFile(mod, kButtons, Texture("drawn by a player"), Texture("buttons"));
        PutMod(game.mods, mod);
        StartWithMods(game, kFontMod);
        const std::vector<std::string> told = LinesOf(game.log, "PTBR_FONT_LEFT_OUT");
        WANT(told.size() == 1 && FieldOf(told[0], "mod") == kFontMod && FieldOf(told[0], "font") == kFont);
        if (FieldOf(told[0], "reason").find(why) == std::string::npos) return "the reason is " + told[0];
        WANT(LinesOf(game.log, "PTBR_FALLBACK").empty() && FieldOf(SummaryOf(game.Report()), "Conflicts") == "1");
        if (const std::string wrong = LettersOfTheFirstFont(game, false); !wrong.empty()) return wrong;
        WANT(game.Entry(kButtons) == Texture("drawn by a player"));
        if (const std::string wrong = ShowsTranslation(game, "English"); !wrong.empty()) return wrong;
        if (const std::string wrong = TakeOut(game, kFontMod); !wrong.empty()) return wrong;
    }
    return {};
}
// Turned on, replaced by another version, turned off and removed, with a start of the game after each and no installation.
inline std::string FontModsComeAndGo() {
    Game game;
    game.Start(CorpusFor());
    const std::string alone = game.Entry(kFont);
    const std::vector<uint8_t> letters = game.image;
    const auto as_without = [&] { return game.Entry(kFont) == alone && game.image == letters && LinesOf(game.log, "PTBR_FONT").empty(); };
    PutMod(game.mods, FontMod(game, FontOfAMod(game.fonts)));
    game.Start(CorpusFor());
    WANT(as_without());
    StartWithMods(game, kFontMod);
    const std::string first = game.Entry(kFont);
    WANT(first != alone);
    StartWithMods(game, kFontMod);
    WANT(game.Entry(kFont) == first);
    if (const std::string wrong = TakeOut(game, kFontMod); !wrong.empty()) return wrong;
    PutMod(game.mods, FontMod(game, FontOfAMod(game.fonts, {0xE9})));
    StartWithMods(game, kFontMod);
    WANT(game.Entry(kFont) != first && game.Entry(kFont) != alone);
    StartWithMods(game, "");
    WANT(as_without());
    StartWithMods(game, kFontMod);
    if (const std::string wrong = TakeOut(game, kFontMod); !wrong.empty()) return wrong;
    StartWithMods(game, kFontMod);
    WANT(as_without() && game.FilesIntact());
    return ShowsTranslation(game, "English");
}
// A mod updated or removed while the game runs stays whole where the system keeps held files, and the game goes on with it.
inline std::string ModsOfARunningGameStayWhole() {
    Game game;
    ModSource mod = FontMod(game, FontOfAMod(game.fonts));
    AddFile(mod, kButtons, Texture("drawn by a player"), Texture("buttons"));
    PutMod(game.mods, mod);
    StartWithMods(game, kFontMod);
    const Snapshot before = Take(game.mods / kFontMod);
    Write(StagingFolder(game.mods, kFontMod) / "new.txt", "another version");
    installfs::FsError error;
    const bool updated = ActivateStagedMod(game.mods, kFontMod, error);
    const bool removed = RemoveMod(game.mods, kFontMod, error);
#ifdef _WIN32
    WANT(!updated && !removed && Take(game.mods / kFontMod) == before);
#else
    WANT(updated && removed);
#endif
    WANT(game.Entry(kButtons) == Texture("drawn by a player"));
    game.Stop();
    WANT(!fs::exists(game.mods / kFontMod) || RemoveMod(game.mods, kFontMod, error));
    WANT(!fs::exists(game.mods / kFontMod));
    StartWithMods(game, kFontMod);
    WANT(game.Entry(kButtons) == Texture("buttons"));
    return {};
}
// Two mods with a font each are both used. Of two with the same font the one with the higher priority is, in whatever order
// they were turned on.
inline std::string SeveralFontMods() {
    Game game;
    const std::string regular = FontOfAMod(game.fonts), blank = FontOfAMod(game.fonts, {0xE9});
    PutMod(game.mods, FontMod(game, regular, "a"));
    PutMod(game.mods, FontMod(game, regular, "b", kBoldFont));
    StartWithMods(game, "a,b");
    WANT(LinesOf(game.log, "PTBR_FONT_OF_MOD").size() == 2 && game.Entry(kFont) == game.Entry(kBoldFont));
    if (const std::string wrong = LettersOfTheFirstFont(game, true); !wrong.empty()) return wrong;
    ModSource rival = FontMod(game, blank, "c");
    rival.manifest.priority = 5;
    PutMod(game.mods, rival);
    std::string seen;
    for (const char* order : {"a,c", "c,a"}) {
        StartWithMods(game, order);
        const std::vector<std::string> told = LinesOf(game.log, "PTBR_FONT_OF_MOD");
        WANT(told.size() == 1 && FieldOf(told[0], "mod") == "c");
        WANT(seen.empty() || seen == game.Entry(kFont));
        seen = game.Entry(kFont);
    }
    return ShowsTranslation(game, "English");
}
// A translation mod with a font of its own is used whole, and nothing of Portuguese (Brazil) is mixed with it.
inline std::string TranslationModsKeepTheirFont() {
    Game game;
    ModSource mod = MadeUpTranslation();
    const std::string theirs = FontOfAMod(game.fonts);
    AddFile(mod, kFont, theirs, game.fonts.made.texture);
    PutMod(game.mods, mod);
    StartWithMods(game, "made-up-translation");
    WANT(game.Entry(kFont) == theirs && game.image == game.fonts.image && game.Texts(kMessages) == Messages("Synthetic"));
    WANT(LinesOf(game.log, "PTBR_FONT").empty() && LinesOf(game.log, "PTBR_MOD_CONFLICT").size() == 1);
    return {};
}
// The letter records of a mod count as its font's letters; those of a font that is left out are not written.
inline std::string LetterRecordsOfAMod() {
    Game game;
    const GameBuild& build = RealBuild(game.build);
    const FontPlace& place = game.fonts.places[0];
    Picture picture = PictureOf(Bytes(FontOfAMod(game.fonts)));
    const int cell = kFirstFreeRow * kCellsAcross + 1;
    picture.Fill(cell, 8, 20, 6, 40);
    ModSource mod = FontMod(game, AtlasFile(picture));
    GlyphRecord record{0, 0xE3, {}};
    record.data = {uint8_t(cell), uint8_t(cell >> 8), 20, 0, 1, 6, 34, 0};
    mod.manifest.glyphs = {record};
    PutMod(game.mods, mod);
    const std::vector<InstalledMod> installed = ListMods(game.mods);
    WANT(installed.size() == 1 && installed[0].usable());
    const std::vector<const InstalledMod*> mods = {&installed[0]};
    LanguageArchives archives;
    std::string error;
    WANT(archives.Open(game.port.Paths(game.build).app0, build, *LanguageNamed(build, "english"), &error));
    const std::span<const uint8_t> image(game.fonts.image);
    const FontPages pages{game.fonts.Page(0, image), image.subspan(size_t(place.address + place.geometry.punctuation), kGlyphPageSize)};
    const FontChoice choice = ChooseFont(place, pages, archives, mods, build, LettersOf(kBrazilian));
    WANT(choice.mod == mods[0] && !choice.left_out && choice.added && choice.added->records.size() == kWesternAbsent.size() - 1);
    WANT(!choice.added->records.contains(0xE3) && RecordAt(choice.page, 0xE3).cell == cell);
    WANT(PictureOf(choice.added->texture).Cell(cell) == picture.Cell(cell));
    for (const bool left_out : {false, true}) {
        ModOverlay overlay;
        MadeFiles made;
        if (left_out) made.left_out = {kFont};
        WANT(ComposeOverlay(mods, build, archives, overlay, &error, std::move(made)));
        WANT(overlay.glyphs.size() == (left_out ? 0u : 1u) && overlay.archives.empty() == left_out);
    }
    return {};
}
// What the launcher tells about a font is what the game does at its start.
inline std::string TheLauncherKnowsWhichFont() {
    Game game;
    const GameBuild& build = RealBuild(game.build);
    const fs::path image_dir = game.port.Paths(game.build).image_dir;
    std::string boot(kBootImageMagic);
    AppendLe(boot, uint64_t(game.fonts.image.size()));
    Write(image_dir / "boot.bin", boot + Text(game.fonts.image));
    const std::vector<std::string> enabled = {kFontMod};
    for (const bool fits : {true, false}) {
        PutMod(game.mods, FontMod(game, FontOfAMod(game.fonts, fits ? std::set<uint32_t>() : std::set<uint32_t>{'A'})));
        StartWithMods(game, kFontMod);
        SessionOptions options;
        options.enabled = enabled;
        options.text_language = "english";
        options.image_dir = image_dir;
        const std::unique_ptr<ModSession> session = OpenModSession(game.mods, game.port.Paths(game.build).app0, build, options);
        WANT(session->plan.applied.size() == 1);
        const std::vector<FontLeftOut> found = FontsLeftOut(*session, build, image_dir);
        WANT(found.size() == LinesOf(game.log, "PTBR_FONT_LEFT_OUT").size() && found.empty() == fits);
        if (!fits) WANT(found[0].texture == kFont && found[0].mod == "Mod " + std::string(kFontMod) && !found[0].why.empty());
        if (const std::string wrong = TakeOut(game, kFontMod); !wrong.empty()) return wrong;
    }
    return {};
}

} // namespace ptbr
