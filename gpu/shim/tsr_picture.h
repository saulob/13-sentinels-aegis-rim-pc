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

struct Outside {
    Area areas[2];
    bool any = false;
};

/// What an area that shows a picture of this shape has beside or above and below the original one, with the pixels that
/// both share.
inline Outside OutsideOriginal(const Area& shown, float shape) {
    const auto margin = [](int size, float original_share) {
        return int(std::ceil(float(size) * (1.0f - original_share) / 2.0f - 0.05f));
    };
    Outside outside;
    if (IsOriginal(shape)) {
        return outside;
    }
    if (shape > kOriginalShape) {
        const int side = margin(shown.width, kOriginalShape / shape);
        outside.areas[0] = {shown.x, shown.y, side, shown.height};
        outside.areas[1] = {shown.x + shown.width - side, shown.y, side, shown.height};
    } else {
        const int side = margin(shown.height, shape / kOriginalShape);
        outside.areas[0] = {shown.x, shown.y, shown.width, side};
        outside.areas[1] = {shown.x, shown.y + shown.height - side, shown.width, side};
    }
    outside.any = true;
    return outside;
}

} // namespace TsrPicture
