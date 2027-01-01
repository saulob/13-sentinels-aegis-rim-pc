// SPDX-License-Identifier: GPL-2.0-or-later
// Where the game's picture lies in the window, and which part of a wider or taller one is the original 16:9 picture.
#pragma once

#include <algorithm>
#include <cmath>

namespace TsrPicture {

struct Area {
    int x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Area&) const = default;
};

inline constexpr float kOriginalShape = 16.0f / 9.0f;

/// 854 x 480 counts as 16:9.
inline bool IsOriginal(float shape) {
    return std::abs(shape - kOriginalShape) <= kOriginalShape * 0.005f;
}

/// Render targets have even sides, so their shape is a few pixels off the display's: no thin margin for those.
inline int Snap(int size, int window, float shape) {
    return !IsOriginal(shape) && size < window && window - size <= window / 200 ? window : size;
}

/// The largest area of the picture's shape in the window, centred.
inline Area Fit(int picture_width, int picture_height, int window_width, int window_height) {
    const float shape = float(picture_width) / float(picture_height);
    int width = window_width, height = window_height;
    if (shape > float(window_width) / float(window_height)) {
        height = Snap(int(float(window_width) / shape), window_height, shape);
    } else {
        width = Snap(int(float(window_height) * shape), window_width, shape);
    }
    return {(window_width - width) / 2, (window_height - height) / 2, width, height};
}

/// The original 16:9 picture inside an area that shows a picture of this shape.
inline Area Original(const Area& shown, float shape) {
    Area area = shown;
    if (IsOriginal(shape)) {
        return area;
    }
    if (shape > kOriginalShape) {
        area.width = int(std::lround(float(shown.width) * kOriginalShape / shape));
        area.x += (shown.width - area.width) / 2;
    } else {
        area.height = int(std::lround(float(shown.height) * shape / kOriginalShape));
        area.y += (shown.height - area.height) / 2;
    }
    return area;
}

/// The size of the frame the Vulkan presenter draws a picture of this shape into, for a window.
inline Area Frame(float shape, int window_width, int window_height) {
    int width = window_width, height = window_height;
    if (float(window_width) / float(window_height) > shape) {
        width = Snap(int(window_height * shape), window_width, shape);
    } else {
        height = Snap(int(window_width / shape), window_height, shape);
    }
    return {0, 0, std::max(width, 1), std::max(height, 1)};
}

/// Where the Vulkan presenter blits that frame. One made for this window keeps its size: its rounded shape would make
/// it a line smaller.
inline Area Blit(int frame_width, int frame_height, int window_width, int window_height) {
    if ((frame_width == window_width && frame_height <= window_height) ||
        (frame_height == window_height && frame_width <= window_width)) {
        return {(window_width - frame_width) / 2, (window_height - frame_height) / 2, frame_width, frame_height};
    }
    const float shape = float(frame_width) / float(frame_height);
    int width = window_width, height = window_height;
    if (shape > float(window_width) / float(window_height)) {
        height = int(float(window_width) / shape);
    } else {
        width = int(float(window_height) * shape);
    }
    return {(window_width - width) / 2, (window_height - height) / 2, width, height};
}

struct Outside {
    Area areas[2];
    bool any = false;
};

/// What an area that shows a picture of this shape has beside or above and below its middle part of the `kept` shape, with
/// the pixels that both share.
inline Outside OutsideOriginal(const Area& shown, float shape, float kept = kOriginalShape) {
    const auto margin = [](int size, float original_share) {
        return int(std::ceil(float(size) * (1.0f - original_share) / 2.0f - 0.05f));
    };
    Outside outside;
    if (IsOriginal(shape) || (shape > kOriginalShape ? kept >= shape : kept <= shape)) {
        return outside;
    }
    if (shape > kOriginalShape) {
        const int side = margin(shown.width, kept / shape);
        outside.areas[0] = {shown.x, shown.y, side, shown.height};
        outside.areas[1] = {shown.x + shown.width - side, shown.y, side, shown.height};
    } else {
        const int side = margin(shown.height, shape / kept);
        outside.areas[0] = {shown.x, shown.y, shown.width, side};
        outside.areas[1] = {shown.x, shown.y + shown.height - side, shown.width, side};
    }
    outside.any = true;
    return outside;
}

/// What the overlay covers in a window while only the `kept` middle of the picture has something to show; 0 keeps all of it.
inline Outside Cover(int picture_width, int picture_height, int window_width, int window_height, bool stretched, float kept) {
    if (kept <= 0.0f || picture_width <= 0 || picture_height <= 0) {
        return {};
    }
    const Area shown = stretched ? Area{0, 0, window_width, window_height}
                                 : Fit(picture_width, picture_height, window_width, window_height);
    return OutsideOriginal(shown, float(picture_width) / float(picture_height), kept);
}

/// The sides are covered at once and uncovered only after the pictures already on their way, which have nothing there, were
/// shown. The game asks while it makes a picture; both functions are the presenting thread's.
class SideCover {
public:
    static constexpr int kPicturesOnTheirWay = 2;

    /// The middle part to keep now; `picture` is the picture's shape.
    float Kept(float asked, float picture) const { return Uncovers(asked, picture) ? kept_ : asked; }
    /// After each picture that was shown.
    void Shown(float asked, float picture) {
        if (Uncovers(asked, picture) && ++waited_ < kPicturesOnTheirWay) {
            return;
        }
        kept_ = asked;
        waited_ = 0;
    }

private:
    bool Uncovers(float asked, float picture) const {
        return kept_ > 0.0f && (asked <= 0.0f || std::abs(asked - picture) < std::abs(kept_ - picture));
    }
    float kept_ = 0.0f;
    int waited_ = 0;
};

} // namespace TsrPicture
