// How the files of the title menu are made, for Exit Game: its label art and its layout edits only fit files of a known
// arrangement. Sizes, formats and fingerprints only; no picture is told. Reads copies and changes nothing.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tsr {

// A line for each texture of a Title.ftx, then which language's art fits it.
// What the facts of a stored title file hang on: its kind and its whole content, never its name or size.
std::string TitleKey(std::span<const uint8_t> stored, bool texture);

std::vector<std::string> TitleTextureFacts(std::span<const uint8_t> file);
// Whether a redrawn Title.ftx differs in the atlas of its letters alone, where Exit Game's art goes in as before. The
// painting, which True Ultrawide continues, and a file of another kind may not differ.
bool TitleTextureStaysComposable(std::span<const uint8_t> own, std::span<const uint8_t> redrawn);
// The sections of a Title.mbs, then which language's edits fit it.
std::vector<std::string> TitleLayoutFacts(std::span<const uint8_t> file);

} // namespace tsr
