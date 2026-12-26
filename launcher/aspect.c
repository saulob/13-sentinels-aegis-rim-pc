#include "tsr_aspect.h"

#include <string.h>

const TsrAspect tsr_aspects[TSR_ASPECT_COUNT] = {
    {"16:9", "16:9 Original", 16, 9, {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}}},
    {"auto", "Automatic (Match Display)", 0, 0, {{0, 0}}},
    {"16:10", "16:10", 16, 10, {{1280, 800}, {1920, 1200}, {2560, 1600}, {3840, 2400}}},
    {"21:9", "21:9 Ultrawide", 64, 27, {{2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 2160}}},
    {"32:9", "32:9 Super Ultrawide", 32, 9, {{3840, 1080}, {5120, 1440}, {7680, 2160}}},
    {"4:3", "4:3", 4, 3, {{1024, 768}, {1280, 960}, {1600, 1200}}},
    {"5:4", "5:4", 5, 4, {{1280, 1024}}},
};

int tsr_aspect_index(const char *key) {
    for (int i = 0; key && i < TSR_ASPECT_COUNT; ++i)
        if (!strcmp(key, tsr_aspects[i].key)) return i;
    return TSR_ASPECT_ORIGINAL;
}

static double ratio(TsrSize size) { return size.width > 0 && size.height > 0 ? (double)size.width / size.height : 0; }

/* Whether two shapes differ by no more than a share of the second. */
static int close_to(double a, double b, double share) { return a >= b * (1 - share) && a <= b * (1 + share); }

/* Tells 1366 x 768 and 854 x 480 from a different shape. */
static const double kSameShape = 0.005;
/* Displays sold as 21:9 are 2.37 to 2.4. */
static const double kSameClass = 0.03;

TsrAspectKind tsr_aspect_kind(int width, int height) {
    const double shape = ratio((TsrSize){width, height}), original = 16.0 / 9.0;
    if (shape <= 0 || close_to(shape, original, kSameShape)) return TSR_ASPECT_NONE;
    return shape > original ? TSR_ASPECT_WIDER : TSR_ASPECT_TALLER;
}

TsrSize tsr_aspect_shape(int aspect, TsrSize display, TsrSize window, const char **source) {
    const char *unused;
    if (!source) source = &unused;
    if (aspect < 0 || aspect >= TSR_ASPECT_COUNT) aspect = TSR_ASPECT_ORIGINAL;
    if (aspect == TSR_ASPECT_AUTOMATIC) {
        *source = "display";
        return display;
    }
    const TsrSize nominal = {tsr_aspects[aspect].width, tsr_aspects[aspect].height};
    if (aspect != TSR_ASPECT_ORIGINAL) {
        if (close_to(ratio(window), ratio(nominal), kSameClass)) {
            *source = "window";
            return window;
        }
        if (close_to(ratio(display), ratio(nominal), kSameClass)) {
            *source = "display";
            return display;
        }
    }
    *source = "nominal";
    return nominal;
}

/* The game's 4K target with its padding, and the smallest texture limit OpenGL ES 3 allows (Direct3D 11 through ANGLE). */
enum { kMostTexels = 3840 * 2176, kMostSide = 4096 };

static int padded(int value, int block) { return (value + block - 1) / block * block; }

int tsr_render_target_fits(int width, int height) {
    return width > 0 && height > 0 && width <= kMostSide && height <= kMostSide &&
           padded(width, 128) * padded(height, 128) <= kMostTexels;
}

static int even(double value) { return (int)(value / 2 + 0.5) * 2; }

static TsrView original(const TsrResolution *resolution, TsrSize shape, const char *source, const char *reason) {
    return (TsrView){TSR_ASPECT_NONE, shape, {resolution->width, resolution->height}, resolution->pro_memory, 0, source, reason};
}

TsrView tsr_view_select(const TsrViewChoice *choice, const TsrResolution *resolution, TsrSize display, TsrSize window) {
    const char *source = "";
    const TsrSize shape = tsr_aspect_shape(choice->aspect, display, window, &source);
    const double most = 32.0 / 9.0, least = 5.0 / 4.0;
    double wanted = ratio(shape);
    if (wanted <= 0) return original(resolution, shape, source, "the display's size is not known");
    const TsrAspectKind kind = tsr_aspect_kind(shape.width, shape.height);
    if (kind == TSR_ASPECT_NONE) return original(resolution, shape, source, "the picture is 16:9");
    if (wanted < least * (1 - kSameShape)) return original(resolution, shape, source, "the display is narrower than 5:4");
    if (kind == TSR_ASPECT_WIDER && !choice->true_ultrawide) return original(resolution, shape, source, "True Ultrawide is off");
    if (kind == TSR_ASPECT_TALLER && !choice->true_aspect_ratio)
        return original(resolution, shape, source, "True Aspect Ratio is off");
    if (wanted > most) wanted = most;

    TsrView view = {kind, shape, {0, 0}, 0, 0, source, ""};
    /* The original side stays as it is; the 854 of 480p is rounded, so a taller picture starts from the height. */
    double width = kind == TSR_ASPECT_WIDER ? resolution->height * wanted : resolution->height * 16.0 / 9.0;
    double height = kind == TSR_ASPECT_WIDER ? resolution->height : width / wanted;
    TsrSize target = {even(width), even(height)};
    while (!tsr_render_target_fits(target.width, target.height)) {
        view.reduced = 1;
        height -= 8;
        width = height * wanted;
        target = (TsrSize){even(width), even(height)};
    }
    view.target = target;
    view.pro_memory = (long long)target.width * target.height > 1920LL * 1080;
    return view;
}

TsrFrame tsr_original_frame(int width, int height) {
    TsrFrame frame = {0, 0, width, height};
    const TsrAspectKind kind = tsr_aspect_kind(width, height);
    if (kind == TSR_ASPECT_WIDER) {
        frame.width = (int)(height * 16.0 / 9.0 + 0.5);
        frame.x = (width - frame.width) / 2;
    } else if (kind == TSR_ASPECT_TALLER) {
        frame.height = (int)(width * 9.0 / 16.0 + 0.5);
        frame.y = (height - frame.height) / 2;
    }
    return frame;
}
