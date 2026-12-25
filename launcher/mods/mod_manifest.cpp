#include "mods/mod_manifest.h"

#include <algorithm>
#include <cctype>
#include <set>

#include "json_lite.h"

namespace tsr::mods {
namespace {

constexpr size_t kMostResources = 4096;
constexpr size_t kMostText = 2000, kMostName = 60; // characters
constexpr int kMostPriority = 1000;

bool IsLowerHex(std::string_view text, size_t length) {
    return text.size() == length &&
           std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool IsReservedName(std::string_view part) {
    const std::string_view stem = part.substr(0, part.find('.'));
    std::string name(stem);
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (name == "con" || name == "prn" || name == "aux" || name == "nul") return true;
    return name.size() == 4 && (name.starts_with("com") || name.starts_with("lpt")) && name[3] >= '0' && name[3] <= '9';
}

bool IsKeyText(std::string_view text) {
    return !text.empty() && text.size() <= 64 && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c < 0x80 && (std::isalnum(c) || c == '-' || c == '.' || c == '_');
    });
}

// Text shown to the player: one line without control characters.
bool IsPlainText(std::string_view text, size_t most) {
    const auto characters = std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; });
    return size_t(characters) <= most && std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; });
}

bool ReadStrings(const json::Value& root, std::string_view key, std::vector<std::string>& out) {
    const json::Value* list = root.Find(key);
    if (!list) return true;
    if (!list->IsArray()) return false;
    for (const json::Value& item : list->array) {
        if (!item.IsString()) return false;
        out.push_back(item.string);
    }
    return true;
}

bool HexBytes(std::string_view text, std::span<uint8_t> out) {
    if (!IsLowerHex(text, out.size() * 2)) return false;
    const auto digit = [](char c) { return uint8_t(c <= '9' ? c - '0' : c - 'a' + 10); };
    for (size_t i = 0; i < out.size(); ++i) out[i] = uint8_t(digit(text[i * 2]) << 4 | digit(text[i * 2 + 1]));
    return true;
}

// The items between the commas without the spaces around them; empty ones are left out.
std::vector<std::string_view> ListItems(std::string_view text) {
    std::vector<std::string_view> items;
    while (!text.empty()) {
        const size_t comma = std::min(text.find(','), text.size());
        const std::string_view part = text.substr(0, comma);
        const size_t first = part.find_first_not_of(" \t"), last = part.find_last_not_of(" \t");
        if (first != std::string_view::npos) items.push_back(part.substr(first, last - first + 1));
        text.remove_prefix(std::min(comma + 1, text.size()));
    }
    return items;
}

std::string HexText(std::span<const uint8_t> bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text;
    for (const uint8_t b : bytes) {
        text += kDigits[b >> 4];
        text += kDigits[b & 15];
    }
    return text;
}

bool Contains(const std::vector<std::string>& list, std::string_view value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

std::string ReadResource(const json::Value& item, const std::vector<std::string>& mod_builds, ModResource& out) {
    out.path = item.StringOr("path");
    out.file = item.StringOr("file");
    out.sha256 = item.StringOr("sha256");
    const int64_t size = item.NumberOr("size");
    if (!IsReplaceablePath(out.path)) return "it replaces \"" + out.path.substr(0, 100) + "\", which a mod cannot replace";
    if (!IsSafeRelativePath(out.file) || !out.file.starts_with("resources/")) return "the file of " + out.path + " is not in its resources folder";
    if (size <= 0 || uint64_t(size) > kMostResourceBytes || !IsLowerHex(out.sha256, 64)) return "the size or SHA-256 of " + out.path + " is not valid";
    out.size = uint32_t(size);
    if (!ReadStrings(item, "builds", out.builds)) return "the builds of " + out.path + " are not valid";
    for (const std::string& build : out.builds) {
        if (!Contains(mod_builds, build)) return out.path + " is for a build the mod is not for";
    }
    if (const json::Value* sources = item.Find("sources")) {
        if (!sources->IsObject()) return "the sources of " + out.path + " are not valid";
        for (const json::Member& source : sources->object) {
            if (!source.second.IsString() || !IsLowerHex(source.second.string, 64)) return "the sources of " + out.path + " are not valid";
            out.sources.emplace_back(source.first, source.second.string);
        }
    }
    return {};
}

} // namespace

bool ModResource::For(std::string_view build) const {
    return builds.empty() || Contains(builds, build);
}

bool ModManifest::Supports(const GameBuild& build) const {
    return Contains(builds, BuildKey(build));
}

std::vector<const ModResource*> ModManifest::ResourcesFor(const GameBuild& build) const {
    std::vector<const ModResource*> found;
    const std::string key = BuildKey(build);
    for (const ModResource& resource : resources) {
        if (resource.For(key)) found.push_back(&resource);
    }
    return found;
}

bool IsModId(std::string_view id) {
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return !id.empty() && id.size() <= 64 && plain(id.front()) && plain(id.back()) && !IsReservedName(id) &&
           std::all_of(id.begin(), id.end(), [&](char c) { return plain(c) || c == '-'; });
}

bool IsSafeRelativePath(std::string_view path) {
    if (path.empty() || path.size() > 200) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = std::min(path.find('/', start), path.size());
        const std::string_view part = path.substr(start, slash - start);
        if (part.empty() || part.front() == '.' || part.back() == '.' || IsReservedName(part)) return false;
        for (const unsigned char c : part) {
            if (c >= 0x80 || !(std::isalnum(c) || c == '-' || c == '_' || c == '.')) return false;
        }
        start = slash + 1;
    }
    return true;
}

bool IsReplaceablePath(std::string_view path) {
    if (!IsSafeRelativePath(path) || path.find('/') == std::string_view::npos ||
        std::any_of(path.begin(), path.end(), [](char c) { return c >= 'A' && c <= 'Z'; })) {
        return false;
    }
    return path.ends_with(".fms") || path.ends_with(".ftx") || path.ends_with(".otf") || path.ends_with(".ttf");
}

std::optional<ModManifest> ParseManifest(std::string_view text, std::string* error) {
    const auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (text.size() > kMostManifestBytes) return fail("manifest.json is too large");
    const std::optional<json::Value> root = json::Parse(text);
    if (!root || !root->IsObject()) return fail("manifest.json is not valid JSON");
    const json::Value* format = root->Find("format");
    if (!format || !format->IsNumber() || format->number < 1) return fail("manifest.json does not say its format");
    if (format->number > kManifestFormat) {
        return fail("the mod uses manifest format " + std::to_string(format->number) + ", which this version of the port does not know");
    }
    ModManifest mod;
    mod.id = root->StringOr("id");
    mod.name = root->StringOr("name");
    mod.version = root->StringOr("version");
    mod.author = root->StringOr("author");
    mod.description = root->StringOr("description");
    mod.language = root->StringOr("language");
    mod.language_name = root->StringOr("language_name");
    mod.replaces_language = root->StringOr("replaces_language");
    if (!IsModId(mod.id)) return fail("the mod's id is not valid");
    if (mod.name.empty() || mod.version.empty()) return fail("the mod has no name or no version");
    for (const std::string* shown : {&mod.name, &mod.version, &mod.author, &mod.language_name}) {
        if (!IsPlainText(*shown, kMostName)) return fail("the mod's name, version, author or language is too long or not plain text");
    }
    if (!IsPlainText(mod.description, kMostText)) return fail("the mod's description is too long or not plain text");
    const std::string type = root->StringOr("type");
    if (type != "translation" && type != "resources") return fail("the mod's type is not known");
    mod.type = type == "translation" ? ModType::kTranslation : ModType::kResources;
    if (mod.type == ModType::kTranslation && (!IsKeyText(mod.language) || !IsKeyText(mod.replaces_language) || mod.language_name.empty())) {
        return fail("the translation does not name its language or the language it replaces");
    }
    if (const json::Value* priority = root->Find("priority")) {
        if (!priority->IsNumber() || priority->number < -kMostPriority || priority->number > kMostPriority) return fail("the mod's priority is not valid");
        mod.priority = int(priority->number);
    }
    if (!ReadStrings(*root, "builds", mod.builds) || mod.builds.empty() || !std::all_of(mod.builds.begin(), mod.builds.end(), IsKeyText)) {
        return fail("the mod does not name the game builds it is for");
    }
    if (!ReadStrings(*root, "requires", mod.requires_mods) || !ReadStrings(*root, "conflicts", mod.conflicts) ||
        !std::all_of(mod.requires_mods.begin(), mod.requires_mods.end(), IsModId) ||
        !std::all_of(mod.conflicts.begin(), mod.conflicts.end(), IsModId)) {
        return fail("the mods it requires or conflicts with are not valid ids");
    }
    const json::Value* resources = root->Find("resources");
    if (!resources || !resources->IsArray() || resources->array.empty() || resources->array.size() > kMostResources) {
        return fail("the mod has no resources");
    }
    std::set<std::string> files, targets;
    for (const json::Value& item : resources->array) {
        ModResource resource;
        if (std::string problem = ReadResource(item, mod.builds, resource); !problem.empty()) return fail(std::move(problem));
        std::string file = resource.file;
        for (char& c : file) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (!files.insert(std::move(file)).second) return fail(resource.file + " is listed twice");
        for (const std::string& build : resource.builds.empty() ? mod.builds : resource.builds) {
            if (!targets.insert(build + ":" + resource.path).second) return fail(resource.path + " is replaced twice for " + build);
        }
        mod.resources.push_back(std::move(resource));
    }
    if (const json::Value* glyphs = root->Find("glyphs")) {
        if (!glyphs->IsArray() || glyphs->array.size() > GlyphFonts().size() * 256) return fail("the mod's glyph records are not valid");
        std::set<std::pair<int, int>> seen;
        for (const json::Value& item : glyphs->array) {
            const std::optional<size_t> font = GlyphFontNamed(item.StringOr("font"));
            const json::Value* code = item.Find("code");
            GlyphRecord record;
            if (!font || !code || !code->IsNumber() || code->number < 0x20 || code->number > 0xFF || !HexBytes(item.StringOr("record"), record.data) ||
                !seen.emplace(int(*font), int(code->number)).second) {
                return fail("the mod's glyph records are not valid");
            }
            record.font = uint8_t(*font);
            record.code = uint8_t(code->number);
            mod.glyphs.push_back(record);
        }
    }
    return mod;
}

std::string WriteManifest(const ModManifest& mod) {
    std::string out = "{\n";
    const auto list = [](const std::vector<std::string>& items) {
        std::string text = "[";
        for (const std::string& item : items) text += (text.size() > 1 ? ", " : "") + json::Quote(item);
        return text + "]";
    };
    const auto line = [&](const char* key, const std::string& value) { out += "  \"" + std::string(key) + "\": " + value + ",\n"; };
    const auto text = [&](const char* key, const std::string& value) {
        if (!value.empty()) line(key, json::Quote(value));
    };
    line("format", std::to_string(kManifestFormat));
    text("id", mod.id);
    text("name", mod.name);
    text("version", mod.version);
    text("author", mod.author);
    text("description", mod.description);
    text("type", mod.type == ModType::kTranslation ? "translation" : "resources");
    text("language", mod.language);
    text("language_name", mod.language_name);
    text("replaces_language", mod.replaces_language);
    line("builds", list(mod.builds));
    line("priority", std::to_string(mod.priority));
    if (!mod.requires_mods.empty()) line("requires", list(mod.requires_mods));
    if (!mod.conflicts.empty()) line("conflicts", list(mod.conflicts));
    if (!mod.glyphs.empty()) {
        out += "  \"glyphs\": [\n";
        for (size_t i = 0; i < mod.glyphs.size(); ++i) {
            const GlyphRecord& glyph = mod.glyphs[i];
            out += "    {\"font\": " + json::Quote(GlyphFonts()[glyph.font].name) + ", \"code\": " + std::to_string(glyph.code) +
                   ", \"record\": \"" + HexText(glyph.data) + "\"}" + (i + 1 < mod.glyphs.size() ? ",\n" : "\n");
        }
        out += "  ],\n";
    }
    out += "  \"resources\": [\n";
    for (size_t i = 0; i < mod.resources.size(); ++i) {
        const ModResource& resource = mod.resources[i];
        out += "    {\"path\": " + json::Quote(resource.path) + ", \"file\": " + json::Quote(resource.file) +
               ", \"size\": " + std::to_string(resource.size) + ", \"sha256\": \"" + resource.sha256 + "\"";
        if (!resource.builds.empty()) out += ", \"builds\": " + list(resource.builds);
        if (!resource.sources.empty()) {
            out += ", \"sources\": {";
            for (size_t s = 0; s < resource.sources.size(); ++s) {
                out += (s ? ", " : "") + json::Quote(resource.sources[s].first) + ": \"" + resource.sources[s].second + "\"";
            }
            out += "}";
        }
        out += i + 1 < mod.resources.size() ? "},\n" : "}\n";
    }
    return out + "  ]\n}\n";
}

std::vector<std::string> ParseModList(std::string_view text) {
    std::vector<std::string> ids;
    for (const std::string_view item : ListItems(text)) {
        if (IsModId(item) && !Contains(ids, item)) ids.emplace_back(item);
    }
    return ids;
}

bool IsModList(std::string_view text) {
    const std::vector<std::string_view> items = ListItems(text);
    return std::all_of(items.begin(), items.end(), IsModId);
}

std::string FormatModList(const std::vector<std::string>& ids) {
    std::string text;
    for (const std::string& id : ids) text += (text.empty() ? "" : ",") + id;
    return text;
}

} // namespace tsr::mods
