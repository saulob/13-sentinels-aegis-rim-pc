# inject(<source> <code> <code with the defect behind its switch>)
set(translation launcher/localization/game_translation.cpp)
inject(${translation} [=[records[i] = text;]=]
    [=[records[ptbr_defect == PTBR_NEXT_RECORD && i + 1 < records.size() ? i + 1 : i] = text;
                if (ptbr_defect == PTBR_NEIGHBOUR_CHANGED && i + 1 < records.size()) records[i + 1] += "x";]=])
inject(${translation} [=[return link == held->second.end() ? std::string() : link->second;]=]
    [=[return link == held->second.end() ? std::string() : ptbr_defect == PTBR_WRONG_REGION_MAP ? held->second.begin()->second : link->second;]=])
inject(${translation} [=[if (own && own->contains(table.ids[i])) {]=] [=[if (ptbr_defect != PTBR_OWN_TEXT_IGNORED && own && own->contains(table.ids[i])) {]=])
inject(${translation} [=[std::string english = english_of(here, table.ids[i]);]=]
    [=[std::string english = ptbr_defect == PTBR_VERSION_LINK_IGNORED ? std::string() : english_of(here, table.ids[i]);]=])
inject(${translation} [=[if (!entry) return unlinked ? kUnlinked : kPending;]=]
    [=[if (ptbr_defect == PTBR_MISSING_NOT_EXPLAINED) return kPending;
        if (!entry) return unlinked ? kUnlinked : kPending;]=])
inject(${translation} [=[|| Sha256Hex(font.own.letters) != place.page_sha256)]=] [=[|| (ptbr_defect != PTBR_ANY_FONT && Sha256Hex(font.own.letters) != place.page_sha256))]=])
inject(${translation} [=[            if (choice.left_out) LeaveOut(texture, choice);]=]
    [=[            if (choice.left_out && ptbr_defect == PTBR_UNFIT_FONT_REFUSES_ALL) return false;
            if (choice.left_out && ptbr_defect != PTBR_LEFT_OUT_NOT_TOLD) LeaveOut(texture, choice);]=])
inject(${translation} [=[++counts_.visual_replacements;]=] [=[++counts_.visual_replacements;
            if (ptbr_defect == PTBR_PICTURE_DROPPED) continue;]=])
inject(${translation} [=[icons == PictureIcons::kXbox ? archive.installed]=] [=[icons == PictureIcons::kXbox && ptbr_defect != PTBR_REFUSED_LOSES_ICONS ? archive.installed]=])
inject(${translation} [=[if (own.size() != entry.extract_size) {]=] [=[if (ptbr_defect != PTBR_UNREADABLE_TOLD_AS_OTHER && own.size() != entry.extract_size) {]=])
inject(${translation} [=[if (!problem) {]=] [=[if (!problem || ptbr_defect == PTBR_REFUSED_TOLD_APPLIED) {]=])
inject(${translation} [=[log_.Add(event, id, {{"table", table}]=] [=[if (ptbr_defect != PTBR_REFUSAL_NOT_LOGGED) log_.Add(event, id, {{"table", table}]=])
inject(${translation} [=[counts_.prepared_records += translated;]=] [=[counts_.prepared_records += translated + (ptbr_defect == PTBR_WRONG_COUNT);]=])
inject(${translation} [=[{"reason", problem.reason}, {"action"]=]
    [=[{"reason", problem.reason + (ptbr_defect == PTBR_TEXT_IN_LOG ? source_.corpus.texts.at(table).at(id).text : std::string())}, {"action"]=])
inject(${translation} [=[if (!mod) return false;]=] [=[if (!mod || ptbr_defect == PTBR_MOD_OVERWRITTEN) return false;]=])
inject(${translation} [=[if (path == kTitleLayout)]=] [=[if (ptbr_defect != PTBR_LAYOUT_REPLACED && path == kTitleLayout)]=])
inject(${translation} [=[if (path == kTitlePicture && !Title]=] [=[if (ptbr_defect != PTBR_TITLE_REPLACED && path == kTitlePicture && !Title]=])
inject(${translation} [=[Composed(entry->For(key_))]=] [=[Composed(ptbr_defect == PTBR_BUILD_TEXT_IGNORED ? entry->text : entry->For(key_))]=])
inject(${translation} [=['\n') > most_lines)]=] [=['\n') > most_lines + (ptbr_defect == PTBR_LINES_NOT_COUNTED ? 99 : 0))]=])
inject(${translation} [=[OpenOne(path, *home, true);]=] [=[if (ptbr_defect != PTBR_OWN_TABLES_IGNORED) OpenOne(path, *home, true);]=])
inject(${translation} [=[if (!letter && !mark) return shown_.contains(code);]=]
    [=[if (ptbr_defect == PTBR_SHOWN_LETTER_TAKEN && shown_.contains(code)) return true;
        if (!letter && !mark) return ptbr_defect != PTBR_ONLY_KNOWN_PAGES && shown_.contains(code);]=])
inject(${translation} [=[        LendDashes();]=] [=[        if (ptbr_defect != PTBR_DASHES_NOT_LENT) LendDashes();]=])
inject(${translation} [=[size_t(drawn.code & 0xFF) * mods::kGlyphRecordSize, record.size()]=]
    [=[size_t((drawn.code & 0xFF) + (ptbr_defect == PTBR_DASH_OF_ANOTHER_MARK)) * mods::kGlyphRecordSize, record.size()]=])

inject(${translation} [=[PictureIcons icons = IconsOf(*own.archive, pack->path);]=]
    [=[PictureIcons icons = ptbr_defect == PTBR_OWN_ICONS_ONLY ? PictureIcons::kOwn : IconsOf(*own.archive, pack->path);]=])

set(pictures launcher/localization/picture_pack.cpp)
inject(${pictures} [=[t.crc_before == crc;]=] [=[(ptbr_defect == PTBR_SOURCE_NOT_COMPARED || t.crc_before == crc);]=])
inject(${pictures} [=[if (Crc32(redrawn) != target->crc_after)]=] [=[if (ptbr_defect != PTBR_SOURCE_NOT_COMPARED && Crc32(redrawn) != target->crc_after)]=])
inject(${pictures} [=[|| Crc32(plain) != crc)]=] [=[|| (ptbr_defect != PTBR_DAMAGED_PACK_USED && Crc32(plain) != crc))]=])
inject(launcher/mods/generated_file.cpp [=[while (kept.size() > 1 && TotalBytes() > kKeptBytes)]=] [=[while (ptbr_defect != PTBR_PICTURES_ALL_KEPT && kept.size() > 1 && TotalBytes() > kKeptBytes)]=])

set(corpus launcher/localization/text_corpus.cpp)
inject(${corpus} [=[bool IsShownState(std::string_view state) { return]=] [=[bool IsShownState(std::string_view state) { return (ptbr_defect == PTBR_BLOCKED_SHOWN && state == "blocked") ||]=])
inject(${corpus} [=[    return ids;
}]=] [=[    if (ptbr_defect == PTBR_SHIFTED_IDS && !ids.empty()) std::rotate(ids.begin(), ids.begin() + 1, ids.end());
    return ids;
}]=])
inject(${corpus} [=[return corpus.released && corpus.errors.empty()]=]
    [=[return (corpus.released || ptbr_defect == PTBR_OFFERED_UNFINISHED) && ptbr_defect != PTBR_ONLY_IN_DEVELOPMENT && corpus.errors.empty()]=])

inject(${corpus} [=[    return EmbeddedLanguage().released && ]=] [=[    if (ptbr_defect == PTBR_TEXTS_FOR_EVERYONE) return PortugueseBrazilOffered(ActiveTextCorpus());
    return EmbeddedLanguage().released && ]=])
inject(${corpus} [=[return whole ? plain :]=] [=[return whole || ptbr_defect == PTBR_DAMAGED_TEXTS_USED ? plain :]=])

set(rules launcher/localization/text_rules.cpp)
inject(${rules} [=[if (FilledIn(source, rules) != FilledIn(text, rules)) return]=]
    [=[const auto wanted = FilledIn(source, rules), got = FilledIn(text, rules);
    if (ptbr_defect == PTBR_ARGUMENTS_IGNORED ? false : ptbr_defect == PTBR_ARGUMENT_TYPES_IGNORED ? wanted.size() != got.size() : wanted != got) return]=])
inject(${rules} [=[if (rules.translated_from_source && Kept]=] [=[if (ptbr_defect != PTBR_TOKENS_IGNORED && rules.translated_from_source && Kept]=])
inject(${rules} [=[if (rules.drawable) {]=] [=[if (rules.drawable && ptbr_defect != PTBR_GLYPHS_IGNORED) {]=])

inject(${rules} [=[if (!rules.translated_from_source) std::erase(values, "%%");]=] [=[if (!rules.translated_from_source && ptbr_defect != PTBR_PERCENT_COUNTED) std::erase(values, "%%");]=])
inject(${rules} [=[if (text.substr(at).starts_with("##(")) {]=] [=[if (ptbr_defect != PTBR_NUMBERS_NOT_MARKUP && text.substr(at).starts_with("##(")) {]=])

set(ui launcher/localization/ui_text.cpp)
inject(${ui} [=[    return Sentences(english, depth);]=] [=[    return ptbr_defect == PTBR_SENTENCES_LEFT ? english : Sentences(english, depth);]=])
inject(${ui} [=[    return depth > 0 && value.find(' ')]=] [=[    return depth > 0 && ptbr_defect != PTBR_NESTED_VALUE_LEFT && value.find(' ')]=])
inject(${ui} [=[    return row.fixed >= kFewestFixedLetters ||]=] [=[    return row.fixed >= kFewestFixedLetters || ptbr_defect == PTBR_ANY_VALUE_TAKEN ||]=])

set(choice launcher/localization/font_choice.cpp)
inject(${choice} [=[    if (mod) {]=] [=[    if (mod && ptbr_defect != PTBR_FONT_OF_MOD_IGNORED) {]=])
inject(${choice} [=[if (code != ' ' && code <= 0xFF && !drawn]=] [=[if (ptbr_defect != PTBR_BLANK_LETTER_KEPT && code != ' ' && code <= 0xFF && !drawn]=])
inject(${choice} [=[    if (lost(pages.letters]=] [=[    if (ptbr_defect == PTBR_UNFIT_FONT_USED) return true;
    if (lost(pages.letters]=])
inject(${choice} [=[            if (IsOf(glyph, place)) std::copy(]=] [=[            if (ptbr_defect != PTBR_MOD_RECORDS_IGNORED && IsOf(glyph, place)) std::copy(]=])

set(letters launcher/localization/latin_letters.cpp)
inject(${letters} [=[            record[0] = uint8_t(cell);
            record[1] = uint8_t(cell >> 8);]=] [=[            if (ptbr_defect != PTBR_ACCENT_LOST) record[0] = uint8_t(cell), record[1] = uint8_t(cell >> 8);]=])
inject(${letters} [=[moved = std::max(0, std::min(bottom - room, top - 1));]=] [=[moved = ptbr_defect == PTBR_LETTER_FLATTENED ? 0 : std::max(0, std::min(bottom - room, top - 1));]=])
inject(${letters} [=[uint8_t(int8_t(record[4]) + moved)]=] [=[uint8_t(int8_t(record[4]) + (ptbr_defect == PTBR_LETTER_OFF_THE_LINE ? 0 : moved))]=])
inject(${letters} [=[if (mark == kCedilla) {]=] [=[if (mark == kCedilla && ptbr_defect != PTBR_CEDILLA_ABOVE) {]=])
inject(${letters} [=[out.records.emplace(uint8_t(code), record);]=] [=[if (ptbr_defect != PTBR_LETTER_LEFT_OUT || code != 0xF5) out.records.emplace(uint8_t(code), record);]=])
inject(${letters} [=[atlas.Write(cell, drawn);]=] [=[atlas.Write(ptbr_defect == PTBR_ATLAS_OVERWRITTEN ? 5 : cell, drawn);]=])
inject(${letters} [=[while (!atlas.IsBlank(cell)) ++cell;]=] [=[while (ptbr_defect != PTBR_ATLAS_LIMIT_IGNORED && !atlas.IsBlank(cell)) ++cell;]=])

set(table launcher/mods/text_table.cpp)
inject(${table} [=[out.insert(out.end(), record.begin(), record.end());]=]
    [=[out.insert(out.end(), record.begin(), record.begin() + std::ptrdiff_t(ptbr_defect == PTBR_TEXT_CUT ? std::min<size_t>(record.size(), 24) : record.size()));]=])
inject(${table} [=[PutLe32(out, 0x14, uint32_t(records.size()));]=] [=[PutLe32(out, 0x14, uint32_t(records.size() - (ptbr_defect == PTBR_WRONG_RECORD_COUNT)));]=])

inject(launcher/mods/mod_game.cpp [=[if (taken.contains(resource->path)) continue;]=] [=[if (ptbr_defect != PTBR_MOD_FILE_FIRST && taken.contains(resource->path)) continue;]=])
inject(launcher/mods/mod_game.cpp [=[    for (MemoryEntry& entry : made.entries) {]=] [=[    for (MemoryEntry& entry : made.entries) {
        if (ptbr_defect == PTBR_MOD_FILE_FIRST && std::any_of(replacements.begin(), replacements.end(), [&](const Replacement& held) { return held.path == entry.path; })) continue;]=])
inject(launcher/mods/mod_game.cpp [=[GlyphFonts()[glyph.font].texture) == made.left_out.end();]=] [=[GlyphFonts()[glyph.font].texture) == made.left_out.end() || ptbr_defect == PTBR_LEFT_OUT_RECORDS_KEPT;]=])
inject(launcher/mods/mod_game.cpp [=[OverlayPiece piece{placement->offsets[i],]=]
    [=[OverlayPiece piece{placement->offsets[i] - (ptbr_defect == PTBR_WRONG_OFFSET && placement->offsets[i] >= 16 ? 16 : 0),]=])

set(page launcher/mods_page.cpp)
inject(${page} [=[checked_->fonts_told = true;]=] [=[checked_->fonts_told = ptbr_page_defect != PTBR_PAGE_TELLS_EVERY_FRAME;]=])
inject(${page} [=[checked_ = done;]=]
    [=[checked_ = done;
            if (ptbr_page_defect == PTBR_PAGE_TELLS_ONLY_AT_THE_END && !localization::PortugueseBrazilSelected()) checked_->fonts_told = true;]=])
inject(${page} [=[!checked_->fonts_told && localization::PortugueseBrazilSelected()]=]
    [=[!checked_->fonts_told && (ptbr_page_defect == PTBR_PAGE_TELLS_ANY_LANGUAGE || localization::PortugueseBrazilSelected())]=])
inject(${page} [=[checked_->language != GameLanguagePreference(settings_)]=]
    [=[ptbr_page_defect != PTBR_PAGE_KEEPS_THE_CHECK && checked_->language != GameLanguagePreference(settings_)]=])
set(runtime launcher/mods/mod_runtime.cpp)
inject(${runtime} [=[(chosen && localization::LogRequested())]=] [=[((chosen || ptbr_defect == PTBR_LOG_IN_ANY_LANGUAGE) && localization::LogRequested())]=])
inject(${runtime} [=[options.text_language = game_language;]=] [=[options.text_language = ptbr_defect == PTBR_OTHER_CHINESE ? std::string_view(text_language) : std::string_view(game_language);]=])
inject(${runtime} [=[        ready = start.overlay(]=] [=[        if (ptbr_defect == PTBR_ONE_ARCHIVE_ONLY && &archive != &overlay.archives.front()) continue;
        if (ptbr_defect == PTBR_ARCHIVE_TWICE) start.overlay(("/app0/" + archive.archive).c_str(), archive.length, patches.data(), patches.size());
        ready = ptbr_defect == PTBR_FULL_TABLE_IGNORED ? (start.overlay(("/app0/" + archive.archive).c_str(), archive.length, patches.data(), patches.size()), true) : start.overlay(]=])
inject(${runtime} [=[    start.clear_overlays();
    overlay = {};]=] [=[    if (ptbr_defect != PTBR_FAILURE_NOT_UNDONE) start.clear_overlays();
    if (ptbr_defect != PTBR_FAILED_OVERLAY_KEPT) overlay = {};]=])
inject(${runtime} [=[        std::printf("mods: the game's reads]=] [=[        if (ptbr_defect == PTBR_WATCH_STOPS_THE_START) throw;
        std::printf("mods: the game's reads]=])
inject(${runtime} [=[                made.entries.push_back({file.path, std::move(file.data), std::move(file.generated)});]=]
    [=[                if (ptbr_defect == PTBR_PREPARED_NOT_USED && file.records && translation.files.size() == 1) continue;
                made.entries.push_back({file.path, std::move(file.data), std::move(file.generated)});]=])
inject(${runtime} [=[for (const localization::PreparedLetter& letter : letters) std::memcpy(]=]
    [=[for (const localization::PreparedLetter& letter : letters) if (ptbr_defect != PTBR_LETTERS_NOT_WRITTEN) std::memcpy(]=])
inject(${runtime} [=[    WriteGlyphs(start, *build, session->language->key, overlay.glyphs);]=]
    [=[    WriteGlyphs(start, *build, session->language->key, overlay.glyphs);
    if (ptbr_defect == PTBR_BUFFER_GONE) for (std::vector<uint8_t>& held : overlay.memory) std::fill(held.begin(), held.end(), uint8_t(0xDD));
    if (ptbr_defect == PTBR_GAME_FILE_WRITTEN) std::filesystem::resize_file(session->game.archives().front().file, std::filesystem::file_size(session->game.archives().front().file) + 1);]=])

inject(${runtime} [=[~Release() { localization::ReleaseTextCorpus(); }]=] [=[~Release() { if (ptbr_defect != PTBR_TEXTS_KEPT) localization::ReleaseTextCorpus(); }]=])
inject(launcher/mods/generated_file.cpp [=[++made_files;]=] [=[made_files += ptbr_defect != PTBR_LOADS_NOT_COUNTED;]=])

inject(launcher/localization/translation_log.cpp [=[if (!seen || detail_) Print(]=] [=[if (!seen || detail_ || ptbr_defect == PTBR_LOG_FLOOD) Print(]=])
inject(launcher/localization/translation_log.cpp [=[if (read.load(std::memory_order_relaxed) ||]=]
    [=[if (ptbr_defect != PTBR_LOG_FLOOD && (read.load(std::memory_order_relaxed) ||]=])
inject(launcher/localization/translation_log.cpp [=[read.exchange(true, std::memory_order_relaxed)) continue;]=] [=[read.exchange(true, std::memory_order_relaxed))) continue;]=])

inject(launcher/localization/translation_log.cpp [=[text(name, texts.asked ? std::to_string(value) : "unknown")]=]
    [=[text(name, texts.asked || ptbr_defect == PTBR_OBSERVED_CLAIMED ? std::to_string(value) : "unknown")]=])
set(log launcher/localization/translation_log.cpp)
inject(${log} [=[observed("RequestedUntranslated", problems]=] [=[observed("RequestedUntranslated", ptbr_defect == PTBR_UNTRANSLATED_HIDDEN ? 0 : problems]=])
inject(${log} [=[if (requests_ && held.scenes[number])]=] [=[if (requests_ && held.scenes[number] && ptbr_defect != PTBR_SCENE_NOT_NOTED)]=])
inject(${log} [=[    size_t told = 0, unknown = 0;]=] [=[    size_t told = 0, unknown = 0;
    if (partial && ptbr_defect == PTBR_PROBLEMS_ONLY_AT_THE_END) return;]=])
inject(${log} [=[if (++count > (explained ?]=] [=[if (++count > (ptbr_defect == PTBR_REPORT_WITHOUT_END ? SIZE_MAX : explained ?]=])
inject(${log} [=[request : requests_->UnknownRequests()) {]=] [=[request : requests_->UnknownRequests()) {
        if (ptbr_defect == PTBR_REQUESTS_NOT_IDENTIFIED) break;]=])
inject(${log} [=[requests_ && translating_) TellTexts]=] [=[requests_ && (translating_ || ptbr_defect == PTBR_OTHER_LANGUAGES_TOLD)) TellTexts]=])

set(requests launcher/localization/text_requests.cpp)
inject(${requests} [=[if (table.classes[record] != twin.classes[record])]=] [=[if (ptbr_defect != PTBR_TWINS_KEPT && table.classes[record] != twin.classes[record])]=])
inject(${requests} [=[seen.records.drawn += Has(drawn, table, record);]=] [=[seen.records.drawn += ptbr_defect != PTBR_DRAWS_NOT_COUNTED && (ptbr_defect == PTBR_REQUESTED_AS_OBSERVED || Has(drawn, table, record));]=])
inject(${requests} [=[return owner.original ? TextClass::kRenderedOriginal]=] [=[return owner.original && ptbr_defect != PTBR_ENGLISH_AS_TRANSLATED ? TextClass::kRenderedOriginal]=])
inject(${requests} [=[(owner->original ? 200 :]=] [=[(owner->original ? (ptbr_defect == PTBR_ENGLISH_BEFORE_PORTUGUESE ? -200 : 200) :]=])
inject(${requests} [=[if (const auto found = FromPattern(OneLine(text), cut)) return]=] [=[if (const auto found = FromPattern(OneLine(text), cut); found && ptbr_defect != PTBR_FILLED_IN_UNKNOWN) return]=])
inject(${requests} [=[if (inside.owner && IsProblem(]=] [=[if (inside.owner && ptbr_defect != PTBR_VALUES_NOT_READ && IsProblem(]=])
inject(${requests} [=[return Drawn(TextClass::kUnknown) || times]=] [=[return (Drawn(TextClass::kUnknown) && ptbr_defect != PTBR_STRANGE_TEXTS_HIDDEN) || times]=])

inject(launcher/localization/translation_session.cpp [=[return path.ends_with(".fms") &&]=] [=[if (ptbr_defect == PTBR_ONE_FOLDER_WATCHED) return folder == "fms" && path.ends_with(".fms");
    return path.ends_with(".fms") &&]=])

inject(${translation} [=[classes[i] = TextClass::kEmpty;]=] [=[classes[i] = ptbr_defect == PTBR_EMPTY_AS_UNTRANSLATED ? TextClass::kUntranslated : TextClass::kEmpty;]=])
inject(${translation} [=[classes[i] = ClassWithout(]=] [=[classes[i] = ptbr_defect == PTBR_KEPT_AS_UNTRANSLATED ? TextClass::kUntranslated : ClassWithout(]=])
inject(${translation} [=[classes[i] = TextClass::kRefused;]=] [=[classes[i] = ptbr_defect == PTBR_REFUSED_AS_TRANSLATED ? TextClass::kTranslated : TextClass::kRefused;]=])
inject(${translation} [=[        const bool other_script = ScriptOf(text) != nullptr;]=] [=[        const bool other_script = ScriptOf(text) != nullptr;
        if (ptbr_defect == PTBR_DECISIONS_IN_ONE && why == kKept) return TextClass::kIntentionalOriginal;]=])
inject(${translation} [=[(linked && other_script)]=] [=[(linked && other_script && ptbr_defect != PTBR_ENGLISH_DECISION_FOR_JAPANESE)]=])
inject(${translation} [=[if (entry) batches[i]]=] [=[if (entry && ptbr_defect != PTBR_BATCH_NOT_TOLD) batches[i]]=])
inject(${translation} [=[if (own == source_.corpus.own.end()) return;]=] [=[if (own == source_.corpus.own.end() || ptbr_defect == PTBR_ONLY_LINKED_TABLES) return;]=])
inject(${corpus} [=[ != table->second.size())) continue;]=] [=[ != table->second.size())) { if (ptbr_defect == PTBR_OLD_OWNERS_STOP) return false; continue; }]=])
inject(${requests} [=[if (const auto found = FromParts(text, cut)) return]=] [=[if (const auto found = FromParts(text, cut); found && ptbr_defect != PTBR_PARTS_NOT_READ) return]=])
inject(${requests} [=[return {ScriptOf(text) ?]=] [=[return {ScriptOf(text) && ptbr_defect != PTBR_SCRIPTS_NOT_READ ?]=])
inject(${requests} [=[line.dropped = Load(seen->dropped);]=] [=[line.dropped = ptbr_defect == PTBR_DROPPED_AS_DRAWN ? 0 : Load(seen->dropped);]=])
inject(${requests} [=[line.presented = line.Queued() && (]=] [=[line.presented = line.Queued() && (ptbr_defect == PTBR_PRESENTED_BY_DEFAULT || ]=])
inject(${requests} [=[|| times.strangers_lost || times.seen_lost || times.unreadable ?]=] [=[|| ((times.strangers_lost || times.seen_lost || times.unreadable) && ptbr_defect != PTBR_LOST_IS_SUCCESS) ?]=])
inject(${requests} [=[if (!DrawnTexts()) return]=] [=[if (!DrawnTexts() && ptbr_defect != PTBR_NOTHING_DRAWN_AS_CLEAN) return]=])
inject(${translation} [=[if (common) return common->width;]=] [=[if (common && ptbr_defect != PTBR_WIDTH_OF_ONE_TABLE) return common->width;]=])
inject(${translation} [=[return &held.second == table.texts; });]=] [=[return ptbr_defect != PTBR_WIDTH_OF_THE_REGION && &held.second == table.texts; });]=])
inject(${translation} [=[if (sizes && source_.language.key != kSourceLanguage)]=] [=[if (ptbr_defect != PTBR_LINES_OF_THE_REGION && sizes && source_.language.key != kSourceLanguage)]=])
inject(${translation} [=[Advance(code) * part.size;]=] [=[Advance(code) * (ptbr_defect == PTBR_SIZES_NOT_MEASURED ? 1 : part.size);]=])

inject(${corpus} [=[if (!found.empty() || set != kTrophySet ||]=] [=[if (!found.empty() || ptbr_defect == PTBR_TROPHIES_BY_TEXT_ONLY || set != kTrophySet ||]=])
inject(${log} [=[{"Note", seen.times.given ||]=] [=[{"Note", ptbr_defect == PTBR_TITLE_NOT_EXPLAINED || seen.times.given ||]=])

inject(src/runtime_file.c [=[memcpy(out,p->data+(lo-p->offset),hi-lo);]=] [=[memcpy(out,p->data+(ptbr_defect==PTBR_PARTIAL_READ ? 0 : lo-p->offset),hi-lo);]=])
inject(src/runtime_file.c [=[p->read(p->context,lo-p->offset,out,hi-lo)]=] [=[p->read(p->context,ptbr_defect==PTBR_PARTIAL_READ ? 0 : lo-p->offset,out,hi-lo)]=])
inject(src/runtime_file.c [=[    count_read(fd,"pread",offset,n);]=]
    [=[    if (ptbr_defect==PTBR_SHARED_POSITION && size<=16) files[fd].position=offset+n;
    count_read(fd,"pread",offset,n);]=])
