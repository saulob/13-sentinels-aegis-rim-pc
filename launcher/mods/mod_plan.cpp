#include "mods/mod_plan.h"

#include <algorithm>
#include <map>
#include <set>

namespace tsr::mods {
namespace {

bool Names(const std::vector<std::string>& ids, std::string_view id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

bool RequiresItself(const std::map<std::string, const InstalledMod*, std::less<>>& mods, const std::string& id) {
    std::set<std::string> seen;
    std::vector<std::string> open = mods.at(id)->manifest.requires_mods;
    while (!open.empty()) {
        const std::string next = open.back();
        open.pop_back();
        if (next == id) return true;
        const auto mod = mods.find(next);
        if (mod == mods.end() || !seen.insert(next).second) continue;
        open.insert(open.end(), mod->second->manifest.requires_mods.begin(), mod->second->manifest.requires_mods.end());
    }
    return false;
}

} // namespace

std::string ConflictBetween(const ModManifest& a, const ModManifest& b, const GameBuild& build) {
    if (Names(a.conflicts, b.id)) return a.name + " says it does not work together with " + b.name;
    if (Names(b.conflicts, a.id)) return b.name + " says it does not work together with " + a.name;
    if (a.type == ModType::kTranslation && b.type == ModType::kTranslation) return "only one translation can be used at a time";
    std::set<std::string> paths;
    for (const ModResource* resource : a.ResourcesFor(build)) paths.insert(resource->path);
    for (const ModResource* resource : b.ResourcesFor(build)) {
        if (paths.contains(resource->path)) return "both replace " + resource->path;
    }
    for (const GlyphRecord& glyph : a.glyphs) {
        for (const GlyphRecord& other : b.glyphs) {
            if (glyph.font == other.font && glyph.code == other.code && glyph.data != other.data) {
                return "both change the same letters of the game's fonts";
            }
        }
    }
    return {};
}

ModPlan PlanMods(std::span<const InstalledMod> installed, std::span<const std::string> enabled, const GameBuild& build,
                 const ModFitCheck& fits) {
    ModPlan plan;
    std::map<std::string, const InstalledMod*, std::less<>> candidates;
    const auto skip = [&](const std::string& id, std::string reason) {
        candidates.erase(id);
        plan.skipped.push_back({id, std::move(reason)});
    };
    for (const std::string& id : enabled) {
        const auto mod = std::find_if(installed.begin(), installed.end(), [&](const InstalledMod& m) { return m.id == id; });
        if (mod == installed.end()) {
            skip(id, "it is not installed any more");
        } else if (!mod->usable()) {
            skip(id, mod->problem);
        } else if (!mod->manifest.Supports(build)) {
            skip(id, std::string("it is not for ") + build.label);
        } else {
            candidates.emplace(id, &*mod);
        }
    }
    const auto order = [&] {
        std::vector<const InstalledMod*> mods;
        for (const auto& [id, mod] : candidates) mods.push_back(mod);
        std::stable_sort(mods.begin(), mods.end(), [](const InstalledMod* a, const InstalledMod* b) {
            return a->manifest.priority > b->manifest.priority;
        });
        return mods;
    };
    for (const InstalledMod* mod : order()) {
        if (RequiresItself(candidates, mod->id)) skip(mod->id, "the mods it requires require it in turn");
    }
    if (fits) {
        for (const InstalledMod* mod : order()) {
            if (std::string problem = fits(*mod); !problem.empty()) skip(mod->id, std::move(problem));
        }
    }
    // Leaving a mod out can leave out the mods that require it, and those can no longer be in anyone's way.
    for (bool changed = true; changed;) {
        changed = false;
        for (const InstalledMod* mod : order()) {
            for (const std::string& needed : mod->manifest.requires_mods) {
                if (candidates.contains(needed)) continue;
                skip(mod->id, "it requires the mod \"" + needed + "\", which is not in use");
                changed = true;
                break;
            }
        }
        if (changed) continue;
        std::vector<const InstalledMod*> kept;
        for (const InstalledMod* mod : order()) {
            for (const InstalledMod* other : kept) {
                const std::string conflict = ConflictBetween(other->manifest, mod->manifest, build);
                if (conflict.empty()) continue;
                skip(mod->id, "conflict with " + other->manifest.name + ": " + conflict);
                changed = true;
                break;
            }
            if (changed) break;
            kept.push_back(mod);
        }
    }
    plan.applied = order();
    for (const InstalledMod* mod : plan.applied) {
        if (mod->manifest.type == ModType::kTranslation) plan.translation = mod;
    }
    return plan;
}

std::string EnableProblem(std::span<const InstalledMod> installed, std::span<const std::string> enabled, std::string_view id,
                          const GameBuild& build) {
    std::vector<std::string> wanted(enabled.begin(), enabled.end());
    if (!Names(wanted, id)) wanted.emplace_back(id);
    const ModPlan before = PlanMods(installed, enabled, build);
    const ModPlan after = PlanMods(installed, wanted, build);
    for (const SkippedMod& skipped : after.skipped) {
        if (skipped.id == id) return skipped.reason;
    }
    for (const InstalledMod* mod : before.applied) {
        const auto lost = std::find_if(after.skipped.begin(), after.skipped.end(), [&](const SkippedMod& s) { return s.id == mod->id; });
        if (lost != after.skipped.end()) return mod->manifest.name + " would stop working: " + lost->reason;
    }
    return {};
}

} // namespace tsr::mods
