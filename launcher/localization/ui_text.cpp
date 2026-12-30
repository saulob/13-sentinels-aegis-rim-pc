#include "localization/ui_text.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>

namespace tsr {
namespace localization {

extern const char kPortugueseBrazilUiTextTsv[];

namespace {

constexpr std::string_view kValueMark = "%s";
constexpr size_t kFewestFixedLetters = 6;
constexpr int kMostNestedValues = 2;

std::optional<std::string> Decoded(std::string_view escaped) {
    std::string out;
    for (size_t i = 0; i < escaped.size(); ++i) {
        if (escaped[i] != '\\') {
            out += escaped[i];
            continue;
        }
        switch (++i < escaped.size() ? escaped[i] : '\0') {
        case 'n': out += '\n'; break;
        case 's': out += ' '; break;
        case 't': out += '\t'; break;
        case '\\': out += '\\'; break;
        default: return std::nullopt;
        }
    }
    return out;
}

std::vector<std::string_view> SplitAtValues(std::string_view text) {
    std::vector<std::string_view> parts;
    size_t from = 0;
    for (size_t at; (at = text.find(kValueMark, from)) != std::string_view::npos; from = at + kValueMark.size()) parts.push_back(text.substr(from, at - from));
    parts.push_back(text.substr(from));
    return parts;
}

// The conversions of a text in order, as text: "%s%d".
std::string Values(std::string_view text) {
    std::string found;
    for (size_t at = text.find('%'); at != std::string_view::npos && at + 1 < text.size(); at = text.find('%', at + 2)) {
        size_t end = text.find_first_not_of("-+#0123456789.lhz", at + 1);
        if (end == std::string_view::npos) break;
        found += text.substr(at, end + 1 - at);
    }
    return found;
}

struct ValueRow {
    std::vector<std::string_view> english, text;
    size_t fixed = 0;
};

struct Lookup {
    std::unordered_map<std::string_view, const std::string*> exact;
    std::vector<ValueRow> values; // the most specific first

    explicit Lookup(const UiTextTable& table) {
        for (const UiTextRow& row : table.rows) {
            exact.emplace(row.english, &row.text);
            ValueRow value{SplitAtValues(row.english), SplitAtValues(row.text)};
            if (value.english.size() < 2) continue;
            for (const std::string_view part : value.english) value.fixed += part.size();
            if (value.fixed) values.push_back(std::move(value));
        }
        std::stable_sort(values.begin(), values.end(), [](const ValueRow& a, const ValueRow& b) { return a.fixed > b.fixed; });
    }
};

std::atomic<bool> portuguese_brazil{false};
std::atomic<const Lookup*> replaced{nullptr};

const Lookup& Active() {
    if (const Lookup* other = replaced.load(std::memory_order_acquire)) return *other;
    static const Lookup own(PortugueseBrazilUiText());
    return own;
}

// Where the sentence or paragraph that begins there ends.
size_t SentenceEnd(std::string_view text, size_t begin) {
    size_t end = text.size();
    for (const std::string_view mark : {". ", ".\n", "\n\n"}) {
        const size_t at = text.find(mark, begin);
        if (at != std::string_view::npos) end = std::min(end, at + (mark.front() == '.' ? 1 : 0));
    }
    return end;
}

bool MatchValues(const ValueRow& row, std::string_view text, std::vector<std::string_view>& values) {
    const std::vector<std::string_view>& parts = row.english;
    if (text.size() < row.fixed + parts.size() - 1 || !text.starts_with(parts.front()) || !text.ends_with(parts.back())) return false;
    values.clear();
    size_t at = parts.front().size();
    const size_t end = text.size() - parts.back().size();
    for (size_t i = 1; i + 1 < parts.size(); ++i) {
        const size_t found = text.find(parts[i], at + 1);
        if (found == std::string_view::npos || found + parts[i].size() > end) return false;
        values.push_back(text.substr(at, found - at));
        at = found + parts[i].size();
    }
    if (end <= at) return false;
    values.push_back(text.substr(at, end - at));
    // Several sentences are translated one by one, and "%s of %s" is for "2 of 3" alone.
    if (std::ranges::any_of(values, [](std::string_view value) { return SentenceEnd(value, 0) < value.size(); })) return false;
    return row.fixed >= kFewestFixedLetters || std::ranges::all_of(values, [](std::string_view value) { return value.front() >= '0' && value.front() <= '9'; });
}

std::string Composite(const std::string& english, int depth);

// A value that is a sentence of the port in turn; a name or a path stays as it is.
std::string ValueText(std::string_view value, int depth) {
    return depth > 0 && value.find(' ') != std::string_view::npos ? Composite(std::string(value), depth - 1) : std::string(value);
}

// The sentences and paragraphs of a text, one by one.
std::string Sentences(const std::string& english, int depth) {
    std::string out;
    for (size_t from = 0; from < english.size();) {
        const size_t begin = std::min(english.find_first_not_of(" \n", from), english.size());
        const size_t end = SentenceEnd(english, begin);
        out.append(english, from, begin - from);
        const std::string sentence = english.substr(begin, end - begin);
        out += begin == 0 && end == english.size() ? sentence : Composite(sentence, depth);
        from = std::max(end, begin);
    }
    return out;
}

std::string Composite(const std::string& english, int depth) {
    const Lookup& active = Active();
    if (const auto found = active.exact.find(english); found != active.exact.end()) return *found->second;
    std::vector<std::string_view> values;
    for (const ValueRow& row : active.values) {
        if (!MatchValues(row, english, values)) continue;
        std::string out(row.text.front());
        for (size_t i = 0; i < values.size(); ++i) out.append(ValueText(values[i], depth)).append(row.text[i + 1]);
        return out;
    }
    return Sentences(english, depth);
}

} // namespace

void SetActiveLanguage(std::string_view key) { portuguese_brazil = key == kPortugueseBrazilKey; }
bool PortugueseBrazilSelected() { return portuguese_brazil; }

UiTextTable ParseUiTextTable(std::string_view tsv) {
    UiTextTable table;
    std::set<std::string> seen;
    for (size_t number = 1; !tsv.empty(); ++number) {
        const size_t end = std::min(tsv.find('\n'), tsv.size());
        std::string_view line = tsv.substr(0, end);
        tsv.remove_prefix(std::min(end + 1, tsv.size()));
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty()) continue;
        const auto refuse = [&](const char* why) { table.errors.push_back("row " + std::to_string(number) + ": " + why); };
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos || line.find('\t', tab + 1) != std::string_view::npos) {
            refuse("expected english and text columns");
            continue;
        }
        const std::optional<std::string> english = Decoded(line.substr(0, tab)), text = Decoded(line.substr(tab + 1));
        if (!english || !text) {
            refuse("unknown escape");
        } else if (english->empty() || text->empty()) {
            refuse("empty english or text");
        } else if (Values(*english) != Values(*text)) {
            refuse("other values than the english text");
        } else if (!seen.insert(*english).second) {
            refuse("the english text appears twice");
        } else {
            table.rows.push_back({*english, *text});
        }
    }
    return table;
}

const UiTextTable& PortugueseBrazilUiText() {
    static const UiTextTable table = ParseUiTextTable(kPortugueseBrazilUiTextTsv);
    return table;
}

void UseUiTextForTests(const UiTextTable* table) {
    static std::unique_ptr<const Lookup> kept;
    replaced.store(nullptr, std::memory_order_release);
    kept = table ? std::make_unique<const Lookup>(*table) : nullptr;
    replaced.store(kept.get(), std::memory_order_release);
}

const char* TranslateLauncherText(const char* english) {
    if (!english || !PortugueseBrazilSelected()) return english;
    const char* exact = Tr(english);
    if (exact != english) return exact;
    // Kept, so that the pointer outlives the frame it is drawn in. Only composed texts a row matches are kept.
    static std::mutex mutex;
    static std::unordered_map<std::string, std::unique_ptr<const std::string>> composed;
    std::string translated = TrValue(std::string(english));
    if (translated == english) return english;
    const std::lock_guard<std::mutex> lock(mutex);
    std::unique_ptr<const std::string>& kept = composed[english];
    if (!kept || *kept != translated) kept = std::make_unique<const std::string>(std::move(translated));
    return kept->c_str();
}

} // namespace localization

const char* Tr(const char* english) {
    if (!english || !localization::PortugueseBrazilSelected()) return english;
    const auto& exact = localization::Active().exact;
    const auto found = exact.find(english);
    return found == exact.end() ? english : found->second->c_str();
}

std::string Tr(const std::string& english) { return Tr(english.c_str()); }

std::string TrValue(const std::string& english) {
    if (!localization::PortugueseBrazilSelected()) return english;
    return localization::Composite(english, localization::kMostNestedValues);
}

} // namespace tsr
