#include "localization/latin_letters.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>

namespace tsr::localization {
namespace {

constexpr int kCellWidth = 46, kColumns = 44, kSide = 2048;
constexpr uint32_t kBc4 = 38;
constexpr size_t kRecord = mods::kGlyphRecordSize;

struct At {
    int y = 0, x = 0;
    auto operator<=>(const At&) const = default;
};
using Pixels = std::map<At, int>; // of the pixels that are not blank

struct Refused {
    std::string why;
};

struct Letter {
    int cell = 0, width = 0, offset = 0, top = 0, height = 0;
};

std::optional<Letter> RecordOf(std::span<const uint8_t> page, uint32_t code) {
    if (code > 0xFF || (size_t(code) + 1) * kRecord > page.size()) return std::nullopt;
    const uint8_t* r = page.data() + code * kRecord;
    const Letter letter{r[0] | r[1] << 8, r[2], int8_t(r[3]), r[5], r[6]};
    return letter.cell ? std::optional(letter) : std::nullopt;
}

uint32_t Word(std::span<const uint8_t> bytes, uint64_t at) {
    if (at + 4 > bytes.size()) throw Refused{"the font's texture is cut off"};
    uint32_t value;
    std::memcpy(&value, bytes.data() + at, 4);
    return value;
}

struct Surface {
    uint32_t width = 0, height = 0, pitch = 0;
    uint64_t data = 0, size = 0;
};

std::vector<Surface> Surfaces(std::span<const uint8_t> file) {
    constexpr uint32_t kMost = 16;
    if (file.size() < 0x20 || std::memcmp(file.data(), "FTEX", 4) != 0) throw Refused{"the font is not a texture"};
    const uint32_t count = Word(file, 12);
    if (!count || count > kMost) throw Refused{"the font's texture has an unknown layout"};
    std::vector<Surface> surfaces;
    uint64_t at = Word(file, 8);
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t size = Word(file, at + 4), gnf = at + Word(file, at + 8);
        if (std::memcmp(file.data() + at, "FTX0", 4) != 0 || size < 0x100 || gnf + size > file.size()) throw Refused{"the font's texture is cut off"};
        const auto descriptor = [&](int word) { return Word(file, gnf + 16 + 4 * uint64_t(word)); };
        const Surface surface{(descriptor(2) & 0x3FFF) + 1, (descriptor(2) >> 14 & 0x3FFF) + 1, (descriptor(4) >> 13 & 0x3FFF) + 1, gnf + 0x100, size - 0x100};
        const uint64_t needed = uint64_t(surface.pitch) / 4 * ((uint64_t(surface.height) / 4 + 7) / 8 * 8) * 8;
        if ((descriptor(1) >> 20 & 0x3F) != kBc4 || surface.width != kSide || surface.pitch < kSide || surface.pitch % 32 || surface.height > kSide || needed > surface.size) {
            throw Refused{"the font's texture is of another kind"};
        }
        surfaces.push_back(surface);
        at = gnf + size;
    }
    return surfaces;
}

std::array<int, 8> Palette(int a, int b) {
    std::array<int, 8> values{a, b};
    if (a > b) {
        for (int i = 1; i < 7; ++i) values[size_t(i) + 1] = ((7 - i) * a + i * b) / 7;
    } else {
        for (int i = 1; i < 5; ++i) values[size_t(i) + 1] = ((5 - i) * a + i * b) / 5;
        values[6] = 0;
        values[7] = 255;
    }
    return values;
}

class Atlas {
public:
    Atlas(std::span<const uint8_t> file, int cell_height)
        : bytes(file.begin(), file.end()), surfaces_(Surfaces(file)), height_(cell_height), cells_(kColumns * (kSide / cell_height)) {}

    bool Has(int cell) const {
        return cell >= 0 && size_t(cell / cells_) < surfaces_.size() && PlaceOf(cell).y + height_ <= int(PlaceOf(cell).surface->height);
    }

    Pixels Read(int cell) const {
        const Place p = PlaceOf(cell);
        Pixels found;
        ForBlocks(p, [&](int bx, int by, size_t at) {
            const std::array<int, 8> palette = Palette(bytes[at], bytes[at + 1]);
            uint64_t bits = 0;
            std::memcpy(&bits, bytes.data() + at + 2, 6);
            for (int i = 0; i < 16; ++i) {
                const int x = bx * 4 + i % 4 - p.x, y = by * 4 + i / 4 - p.y, value = palette[bits >> (3 * i) & 7];
                if (value && x >= 0 && x < kCellWidth && y >= 0 && y < height_) found[{y, x}] = value;
            }
        });
        return found;
    }

    // Also the parts of its blocks that belong to the neighbours.
    bool IsBlank(int cell) const {
        const Place p = PlaceOf(cell);
        if (p.y + height_ > int(p.surface->height)) return false;
        bool blank = true;
        ForBlocks(p, [&](int, int, size_t at) {
            const std::array<int, 8> palette = Palette(bytes[at], bytes[at + 1]);
            uint64_t bits = 0;
            std::memcpy(&bits, bytes.data() + at + 2, 6);
            for (int i = 0; i < 16; ++i) blank = blank && !palette[bits >> (3 * i) & 7];
        });
        return blank;
    }

    void Write(int cell, const Pixels& pixels) {
        const Place p = PlaceOf(cell);
        ForBlocks(p, [&](int bx, int by, size_t at) {
            std::array<int, 16> block{};
            for (int i = 0; i < 16; ++i) {
                const auto pixel = pixels.find({by * 4 + i / 4 - p.y, bx * 4 + i % 4 - p.x});
                block[size_t(i)] = pixel == pixels.end() ? 0 : pixel->second;
            }
            const int high = *std::max_element(block.begin(), block.end()), low = *std::min_element(block.begin(), block.end());
            uint64_t bits = 0;
            if (high != low) {
                const std::array<int, 8> palette = Palette(high, low);
                for (int i = 0; i < 16; ++i) {
                    const auto nearest = std::min_element(palette.begin(), palette.end(), [&](int a, int b) { return std::abs(a - block[size_t(i)]) < std::abs(b - block[size_t(i)]); });
                    bits |= uint64_t(nearest - palette.begin()) << (3 * i);
                }
            }
            bytes[at] = uint8_t(high);
            bytes[at + 1] = uint8_t(low);
            std::memcpy(bytes.data() + at + 2, &bits, 6);
        });
    }

    int height() const { return height_; }

    std::vector<uint8_t> bytes;

private:
    struct Place {
        const Surface* surface;
        int x, y;
    };
    Place PlaceOf(int cell) const {
        const size_t index = size_t(cell / cells_);
        if (cell < 0 || index >= surfaces_.size()) throw Refused{"the font has no room for more letters"};
        return {&surfaces_[index], cell % cells_ % kColumns * kCellWidth, cell % cells_ / kColumns * height_};
    }
    template <typename Visit> void ForBlocks(const Place& p, Visit visit) const {
        const int rows = std::min((p.y + height_ + 3) / 4, int(p.surface->height) / 4);
        for (int by = p.y / 4; by < rows; ++by) {
            for (int bx = p.x / 4; bx < (p.x + kCellWidth + 3) / 4; ++bx) {
                const int tile = by / 8 * int(p.surface->pitch / 32) + bx / 8, x = bx & 7, y = by & 7;
                const int micro = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
                visit(bx, by, size_t(p.surface->data) + size_t(tile) * 64 * 8 + size_t(micro) * 8);
            }
        }
    }

    std::vector<Surface> surfaces_;
    int height_, cells_;
};

struct Range {
    int first = 0, last = 0;
};
Range Rows(const Pixels& pixels) {
    if (pixels.empty()) throw Refused{"a letter of the font is blank"};
    return {pixels.begin()->first.y, pixels.rbegin()->first.y};
}
double Middle(const Pixels& pixels) {
    if (pixels.empty()) throw Refused{"a letter of the font is blank"};
    const auto [left, right] = std::minmax_element(pixels.begin(), pixels.end(), [](const auto& a, const auto& b) { return a.first.x < b.first.x; });
    return (left->first.x + right->first.x) / 2.0;
}
int Round(double value) { return int(std::nearbyint(value)); }

struct Parts {
    uint32_t letter, base, mark;
};
constexpr uint32_t kGrave = 0x300, kAcute = 0x301, kCircumflex = 0x302, kTilde = 0x303, kDiaeresis = 0x308, kRing = 0x30A, kCedilla = 0x327;
constexpr Parts kParts[] = {
    {0xC0, 'A', kGrave}, {0xC1, 'A', kAcute}, {0xC2, 'A', kCircumflex}, {0xC3, 'A', kTilde}, {0xC4, 'A', kDiaeresis}, {0xC5, 'A', kRing}, {0xC7, 'C', kCedilla},
    {0xC8, 'E', kGrave}, {0xC9, 'E', kAcute}, {0xCA, 'E', kCircumflex}, {0xCB, 'E', kDiaeresis}, {0xCC, 'I', kGrave}, {0xCD, 'I', kAcute}, {0xCE, 'I', kCircumflex},
    {0xCF, 'I', kDiaeresis}, {0xD1, 'N', kTilde}, {0xD2, 'O', kGrave}, {0xD3, 'O', kAcute}, {0xD4, 'O', kCircumflex}, {0xD5, 'O', kTilde}, {0xD6, 'O', kDiaeresis},
    {0xD9, 'U', kGrave}, {0xDA, 'U', kAcute}, {0xDB, 'U', kCircumflex}, {0xDC, 'U', kDiaeresis}, {0xDD, 'Y', kAcute},
    {0xE0, 'a', kGrave}, {0xE1, 'a', kAcute}, {0xE2, 'a', kCircumflex}, {0xE3, 'a', kTilde}, {0xE4, 'a', kDiaeresis}, {0xE5, 'a', kRing}, {0xE7, 'c', kCedilla},
    {0xE8, 'e', kGrave}, {0xE9, 'e', kAcute}, {0xEA, 'e', kCircumflex}, {0xEB, 'e', kDiaeresis}, {0xEC, 'i', kGrave}, {0xED, 'i', kAcute}, {0xEE, 'i', kCircumflex},
    {0xEF, 'i', kDiaeresis}, {0xF1, 'n', kTilde}, {0xF2, 'o', kGrave}, {0xF3, 'o', kAcute}, {0xF4, 'o', kCircumflex}, {0xF5, 'o', kTilde}, {0xF6, 'o', kDiaeresis},
    {0xF9, 'u', kGrave}, {0xFA, 'u', kAcute}, {0xFB, 'u', kCircumflex}, {0xFC, 'u', kDiaeresis}, {0xFD, 'y', kAcute}, {0xFF, 'y', kDiaeresis}};

// Letters whose mark can be taken, with the letter each stands on.
struct Donor {
    uint32_t mark;
    bool capital;
    uint32_t marked, plain;
};
constexpr Donor kDonors[] = {{kTilde, false, 0xF1, 'n'}, {kTilde, true, 0xD1, 'N'}, {kCircumflex, false, 0xEA, 'e'}, {kCircumflex, false, 0xE2, 'a'},
                             {kCircumflex, false, 0xF4, 'o'}, {kCircumflex, true, 0xC2, 'A'}, {kCircumflex, true, 0xCA, 'E'}, {kCircumflex, true, 0xD4, 'O'},
                             {kAcute, false, 0xE9, 'e'}, {kAcute, false, 0xE1, 'a'}, {kAcute, false, 0xF3, 'o'}, {kAcute, true, 0xC9, 'E'}, {kAcute, true, 0xC1, 'A'},
                             {kAcute, true, 0xD3, 'O'}, {kGrave, false, 0xE8, 'e'}, {kGrave, false, 0xE0, 'a'}, {kGrave, true, 0xC8, 'E'}, {kGrave, true, 0xC0, 'A'}};

struct Mark {
    Pixels pixels;
    double middle = 0;
    int top = 0;
};
std::optional<Mark> MarkOf(const Atlas& atlas, std::span<const uint8_t> page, uint32_t mark, bool capital) {
    for (const Donor& donor : kDonors) {
        if (donor.mark != mark || donor.capital != capital) continue;
        const std::optional<Letter> marked = RecordOf(page, donor.marked), plain = RecordOf(page, donor.plain);
        if (!marked || !plain) continue;
        const Pixels letter = atlas.Read(plain->cell);
        Pixels pixels = atlas.Read(marked->cell);
        const int top = Rows(letter).first;
        std::erase_if(pixels, [&](const auto& pixel) { return pixel.first.y >= top - 1; });
        if (pixels.empty() || Rows(pixels).last >= top - 1) continue;
        const double middle = Middle(pixels) - Middle(letter);
        return Mark{std::move(pixels), middle, marked->top};
    }
    return std::nullopt;
}

struct Point {
    double x, y;
};
using Stroke = std::vector<Point>;
struct Drawing {
    double width, height;
    std::vector<Stroke> strokes; // in units of the mark's size
};
void Arc(Stroke& stroke, double x, double y, double rx, double ry, int first, int last) {
    for (int a = first * 2; a <= last * 2; ++a) stroke.push_back({x + rx * std::cos(a * std::numbers::pi / 8), y + ry * std::sin(a * std::numbers::pi / 8)});
}
Drawing DrawingOf(uint32_t mark) {
    switch (mark) {
    case kGrave: return {0.9, 0.9, {{{0, 0}, {0.9, 0.9}}}};
    case kAcute: return {0.9, 0.9, {{{0, 0.9}, {0.9, 0}}}};
    case kCircumflex: return {1.6, 0.9, {{{0, 0.9}, {0.8, 0}, {1.6, 0.9}}}};
    case kTilde: {
        Stroke wave{{0, 0.6}};
        Arc(wave, 0.5, 0.5, 0.45, 0.4, 4, 7);
        wave.insert(wave.end(), {{1.4, 0.55}, {1.9, 0}});
        return {1.9, 0.6, {wave}};
    }
    case kDiaeresis: return {1.4, 0.2, {{{0, 0.1}, {0, 0.1}}, {{1.4, 0.1}, {1.4, 0.1}}}};
    case kRing: {
        Stroke ring;
        Arc(ring, 0.5, 0.5, 0.5, 0.5, 0, 8);
        return {1.0, 1.0, {ring}};
    }
    default: {
        Stroke hook{{0.4, 0}};
        Arc(hook, 0.3, 0.65, 0.4, 0.3, 6, 10);
        return {0.7, 1.0, {hook}};
    }
    }
}

double Distance(double px, double py, Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const double along = std::max(0.0, std::min(1.0, ((px - a.x) * dx + (py - a.y) * dy) / (length == 0 ? 1 : length)));
    return std::hypot(px - a.x - along * dx, py - a.y - along * dy);
}

struct Drawn {
    Pixels pixels;
    int width, height;
};
Drawn DrawMark(uint32_t mark, double size, double weight) {
    const Drawing drawing = DrawingOf(mark);
    std::vector<std::pair<Point, Point>> lines;
    for (const Stroke& stroke : drawing.strokes) {
        const auto scaled = [&](Point p) { return Point{p.x * size + weight / 2, p.y * size + weight / 2}; };
        for (size_t i = 0; i + 1 < stroke.size(); ++i) lines.emplace_back(scaled(stroke[i]), scaled(stroke[i + 1]));
    }
    Drawn drawn{{}, int(std::ceil(drawing.width * size + weight)), int(std::ceil(drawing.height * size + weight))};
    for (int y = 0; y < drawn.height; ++y) {
        for (int x = 0; x < drawn.width; ++x) {
            double nearest = 1e9;
            for (const auto& [a, b] : lines) nearest = std::min(nearest, Distance(x + 0.5, y + 0.5, a, b));
            const double cover = weight / 2 + 0.5 - nearest;
            if (cover > 0) drawn.pixels[{y, x}] = Round(255 * std::min(cover, 1.0));
        }
    }
    return drawn;
}

// The picture between two rows, both included.
Pixels Squeezed(const Pixels& pixels, int top, int bottom) {
    if (bottom < top) throw Refused{"a letter leaves no room for its mark"};
    const auto [first, last] = Rows(pixels);
    const double scale = double(last - first + 1) / (bottom - top + 1);
    std::set<int> columns;
    for (const auto& [at, value] : pixels) columns.insert(at.x);
    Pixels out;
    for (const int x : columns) {
        for (int y = top; y <= bottom; ++y) {
            const double start = first + (y - top) * scale, end = first + (y - top + 1) * scale;
            double value = 0;
            for (int row = int(start); row < int(std::ceil(end)); ++row) {
                const auto pixel = pixels.find({row, x});
                if (pixel != pixels.end()) value += pixel->second * (std::min(end, row + 1.0) - std::max(start, double(row)));
            }
            if (const int rounded = Round(value / scale)) out[{y, x}] = rounded;
        }
    }
    return out;
}

Pixels WithoutDot(Pixels pixels) {
    const auto [first, last] = Rows(pixels);
    std::set<int> filled;
    for (const auto& [at, value] : pixels) filled.insert(at.y);
    for (int y = first; y < last; ++y) {
        if (filled.contains(y)) continue;
        std::erase_if(pixels, [y](const auto& pixel) { return pixel.first.y <= y; });
        break;
    }
    return pixels;
}

void Lay(Pixels& onto, const Pixels& pixels, int right, int down) {
    for (const auto& [at, value] : pixels) {
        if (at.x + right < 0 || at.x + right >= kCellWidth) continue;
        int& pixel = onto[{at.y + down, at.x + right}];
        pixel = std::max(pixel, value);
    }
}

Pixels Lowered(const Pixels& pixels, int rows) {
    Pixels out;
    for (const auto& [at, value] : pixels) out[{at.y + rows, at.x}] = value;
    return out;
}

// `moved`: how many rows lower the game has to draw the letter, because it moved in its cell to make room for the mark.
Pixels WithDrawnMark(const Atlas& atlas, std::span<const uint8_t> page, uint32_t base_code, const Letter& base, uint32_t mark, int& moved) {
    Pixels body = atlas.Read(base.cell);
    const std::optional<Letter> capital_h = RecordOf(page, 'H');
    if (!capital_h) throw Refused{"the font lacks the letter H"};
    const Pixels capital = atlas.Read(capital_h->cell);
    const Range tall = Rows(capital);
    const double size = (tall.last - tall.first + 1) * 0.17;
    int64_t across = 0;
    for (const auto& [at, value] : capital) across += at.y == tall.first + 4 ? value : 0;
    const double stem = double(across) / 255 / 2;
    const Drawn drawn = DrawMark(mark, size, std::max(2.0, std::min(stem * 0.8, size * 0.7)));
    int down;
    if (mark == kCedilla) {
        const auto [top, bottom] = Rows(body);
        const int room = atlas.height() - 1 - drawn.height;
        moved = std::max(0, std::min(bottom - room, top - 1));
        body = Lowered(body, -moved);
        const int low = std::min(bottom - moved, room + drawn.height / 2); // the mark may start over the letter
        if (low < bottom - moved) body = Squeezed(body, top - moved, low);
        down = std::min(low, room);
    } else {
        if (base_code == 'i' || base_code == 'j') body = WithoutDot(std::move(body));
        const auto [top, bottom] = Rows(body);
        const int start = std::max(top, drawn.height + 2);
        moved = -std::max(0, std::min(start - top, atlas.height() - 2 - bottom));
        body = Lowered(body, -moved);
        if (start > top - moved) body = Squeezed(body, start, bottom - moved);
        down = start - 1 - drawn.height;
    }
    const int shift = std::max(0, std::min(kCellWidth - drawn.width, Round(Middle(body) + 0.5 - drawn.width / 2.0)));
    Lay(body, drawn.pixels, shift, down);
    return body;
}

Pixels Turned(const Pixels& pixels) {
    Pixels out;
    for (const auto& [at, value] : pixels) out[{at.x, at.y}] = value;
    return out;
}

constexpr double kOrdinalScale = 0.6;
int OrdinalSize(int size) { return std::max(1, Round(size * kOrdinalScale)); }

// The letter an ordinal is a small raised copy of, 0 for any other character.
uint32_t OrdinalBase(uint32_t code) { return code == 0xAA ? 'a' : code == 0xBA ? 'o' : 0; }

// The letter made smaller, its top where the capital H has its own.
Pixels Ordinal(const Atlas& atlas, std::span<const uint8_t> page, const Letter& base) {
    const std::optional<Letter> capital = RecordOf(page, 'H');
    if (!capital) throw Refused{"the font lacks the letter H"};
    const Pixels turned = Turned(atlas.Read(base.cell));
    const auto [left, right] = Rows(turned);
    const Pixels body = Turned(Squeezed(turned, left, left + OrdinalSize(right - left + 1) - 1));
    const auto [first, last] = Rows(body);
    const int top = Rows(atlas.Read(capital->cell)).first;
    return Squeezed(body, top, top + OrdinalSize(last - first + 1) - 1);
}

} // namespace

std::optional<LetterGeometry> GeometryOf(std::string_view page_sha256) {
    struct Known {
        std::string_view sha256;
        LetterGeometry geometry;
    };
    static constexpr Known kKnown[] = {
        {"7946902f658f8bf611eac3022ead4037f004a76dc480eb95ebc09bd45bc8f956", {56, 7, 0x2000}}, {"0851e5a1e076a8338ab605dd74bfbf1ca804c6e8bb9d4edc694e1cd936933e5e", {56, 7, 0x2000}},
        {"df9b14cddb65bf3ce7a3dbdf75545d5364e243f24c03e141c0d8b72ee4cc62db", {56, 7, 0}}, {"d6ea1f3eaaaded352ab579925298d1152ca5f416187cab170bacb53907b52ec4", {46, 81, 0x1000}},
        {"406b80788031c676d4ee53705bee51814d2c73bdcbcf087b9df9f3f2b68903a0", {54, 81, 0x1000}}, {"9cd2dfe9c9ef46073a5059b6d7efaf07f527b71947c816a019f5be3f5771a51b", {46, 63, 0x1000}},
        {"ba2764bf25f66590b46c4f273b0138d21fe2a8d16705157610552466030cf910", {54, 63, 0x1000}}, {"ed89ff9c1ce9bec983a73f40dcdb9ad79b9945e2f8ce5d994b0e6a522044a0de", {46, 63, 0x1000}},
        {"e5bd979b1596b6e2243b500555461c4b65fa2e9fd140f1009d295854ea1717ed", {46, 63, 0x1000}}};
    const auto known = std::find_if(std::begin(kKnown), std::end(kKnown), [&](const Known& k) { return k.sha256 == page_sha256; });
    return known == std::end(kKnown) ? std::nullopt : std::optional(known->geometry);
}

bool HasLetter(std::span<const uint8_t> page, uint32_t code) { return code == ' ' || RecordOf(page, code & 0xFF).has_value(); }

int LetterWidth(std::span<const uint8_t> page, uint32_t code) {
    const uint32_t low = code & 0xFF;
    const int width = (size_t(low) + 1) * kRecord <= page.size() ? page[low * kRecord + 2] : 0;
    if (width || code > 0xFF) return width;
    const auto parts = std::find_if(std::begin(kParts), std::end(kParts), [&](const Parts& p) { return p.letter == code; });
    return parts == std::end(kParts) ? 0 : LetterWidth(page, parts->base);
}

bool IsLetterAtlas(std::span<const uint8_t> texture) {
    try {
        return !Surfaces(texture).empty();
    } catch (const Refused&) {
        return false;
    }
}

std::set<uint32_t> LettersDrawn(std::span<const uint8_t> texture, std::span<const uint8_t> page, const std::set<uint32_t>& codes, int cell_height) {
    std::set<uint32_t> drawn;
    try {
        const Atlas atlas(texture, cell_height);
        for (const uint32_t code : codes) {
            const std::optional<Letter> letter = RecordOf(page, code & 0xFF);
            if (letter && atlas.Has(letter->cell) && !atlas.Read(letter->cell).empty()) drawn.insert(code);
        }
    } catch (const Refused&) {
        drawn.clear();
    }
    return drawn;
}

std::optional<ComposedLetters> ComposeLetters(std::span<const uint8_t> texture, std::span<const uint8_t> page, const std::set<uint32_t>& letters,
                                              const LetterGeometry& geometry, std::string& error) {
    try {
        if (page.size() != mods::kGlyphPageSize) throw Refused{"the font's letter table is not whole"};
        Atlas atlas(texture, geometry.cell_height);
        ComposedLetters out;
        int cell = geometry.free_row * kColumns;
        for (const uint32_t code : letters) {
            if (code <= 0xFF && HasLetter(page, code)) continue;
            const auto parts = std::find_if(std::begin(kParts), std::end(kParts), [&](const Parts& p) { return p.letter == code; });
            char name[16];
            std::snprintf(name, sizeof(name), "U+%04X", unsigned(code));
            const uint32_t ordinal = OrdinalBase(code), base_code = ordinal ? ordinal : parts == std::end(kParts) ? 0 : parts->base;
            if (!base_code) throw Refused{std::string(name) + " cannot be composed"};
            const std::optional<Letter> base = RecordOf(page, base_code);
            if (!base) throw Refused{std::string(name) + " cannot be composed: the font lacks its parts"};
            const std::optional<Mark> mark = ordinal ? std::nullopt : MarkOf(atlas, page, parts->mark, base_code < 'a');
            Pixels drawn;
            int top, bottom, moved = 0;
            if (mark) {
                drawn = atlas.Read(base->cell);
                Lay(drawn, mark->pixels, Round(Middle(drawn) + mark->middle - Middle(mark->pixels)), 0);
                top = mark->top;
                bottom = base->top + base->height;
            } else {
                drawn = ordinal ? Ordinal(atlas, page, *base) : WithDrawnMark(atlas, page, base_code, *base, parts->mark, moved);
                top = std::max(0, Rows(drawn).first + moved);
                bottom = Rows(drawn).last + 1 + moved;
            }
            while (!atlas.IsBlank(cell)) ++cell;
            atlas.Write(cell, drawn);
            std::array<uint8_t, kRecord> record;
            std::memcpy(record.data(), page.data() + base_code * kRecord, kRecord);
            record[0] = uint8_t(cell);
            record[1] = uint8_t(cell >> 8);
            if (ordinal) record[2] = uint8_t(OrdinalSize(base->width));
            record[4] = uint8_t(int8_t(record[4]) + moved);
            record[5] = base->height ? uint8_t(top) : 0;
            record[6] = base->height ? uint8_t(bottom - top) : 0;
            out.records.emplace(uint8_t(code), record);
            cell += 2; // neighbours share blocks
        }
        out.texture = std::move(atlas.bytes);
        return out;
    } catch (const Refused& refused) {
        error = refused.why;
        return std::nullopt;
    }
}

std::optional<std::vector<uint32_t>> CodePoints(std::string_view text) {
    std::vector<uint32_t> found;
    for (size_t i = 0; i < text.size();) {
        const uint8_t lead = uint8_t(text[i]);
        const int more = lead < 0x80 ? 0 : lead >= 0xC2 && lead < 0xE0 ? 1 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xF0 && lead < 0xF5 ? 3 : -1;
        if (more < 0 || i + size_t(more) >= text.size() + (more ? 0 : 1)) return std::nullopt;
        uint32_t code = more ? lead & (0x3F >> more) : lead;
        for (int k = 1; k <= more; ++k) {
            const uint8_t next = uint8_t(text[i + size_t(k)]);
            if ((next & 0xC0) != 0x80) return std::nullopt;
            code = code << 6 | (next & 0x3F);
        }
        constexpr uint32_t kLeast[] = {0, 0x80, 0x800, 0x10000};
        if (code < kLeast[more] || (code >= 0xD800 && code < 0xE000) || code > 0x10FFFF) return std::nullopt;
        found.push_back(code);
        i += size_t(more) + 1;
    }
    return found;
}

std::string Composed(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        // The combining marks used here are two bytes: CC 80 to CC BF, CD 80 to CD AF.
        const uint8_t lead = i + 2 < text.size() ? uint8_t(text[i + 1]) : 0;
        if (lead == 0xCC) {
            const uint32_t mark = 0x300 + (uint8_t(text[i + 2]) & 0x3F);
            const auto parts = std::find_if(std::begin(kParts), std::end(kParts), [&](const Parts& p) { return p.base == uint8_t(text[i]) && p.mark == mark; });
            if (parts != std::end(kParts)) {
                out += char(0xC0 | parts->letter >> 6);
                out += char(0x80 | (parts->letter & 0x3F));
                i += 2;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

} // namespace tsr::localization
