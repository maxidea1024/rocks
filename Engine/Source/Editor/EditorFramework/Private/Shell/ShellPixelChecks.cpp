#include "ShellPixelChecks.h"

namespace rocks::editor {

namespace {

// 캡처 RGBA 한 화소의 byte 수다.
constexpr usize RgbaBytes = 4;
// 바탕 표본을 안쪽 모서리에서 잡을 때 필요한 최소 한 변(테두리 1 + 표본 1 + 나머지 1)이다.
constexpr uint32 MinimumMarkedExtent = 3;

uint32 ClampToExtent(float value, uint32 extent) noexcept {
    if (!(value > 0.0f)) {
        return 0;
    }

    return value >= static_cast<float>(extent) ? extent : static_cast<uint32>(value);
}

bool IsNearColor(Color a, Color b, int32 tolerance) noexcept {
    const auto near = [tolerance](uint8 x, uint8 y) noexcept {
        const int32 difference = static_cast<int32>(x) - static_cast<int32>(y);
        return difference <= tolerance && difference >= -tolerance;
    };
    return near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b);
}

} // namespace

Color ShellImageView::At(uint32 x, uint32 y) const noexcept {
    const usize offset = (static_cast<usize>(y) * width + x) * RgbaBytes;
    return Color{rgba[offset], rgba[offset + 1], rgba[offset + 2], rgba[offset + 3]};
}

PixelRect ToPixelRect(const Box2<float>& bounds, uint32 width, uint32 height) noexcept {
    return {ClampToExtent(bounds.min.x, width), ClampToExtent(bounds.min.y, height),
            ClampToExtent(bounds.max.x, width), ClampToExtent(bounds.max.y, height)};
}

bool SameShellColor(Color a, Color b) noexcept {
    return IsNearColor(a, b, ShellPixelTolerance);
}

uint32 CountChangedPixels(const ShellImageView& left, const ShellImageView& right,
                          int32 tolerance) noexcept {
    if (left.width != right.width || left.height != right.height) {
        return right.width * right.height;
    }

    uint32 changed = 0;
    for (uint32 y = 0; y < right.height; ++y) {
        for (uint32 x = 0; x < right.width; ++x) {
            changed += IsNearColor(left.At(x, y), right.At(x, y), tolerance) ? 0u : 1u;
        }
    }

    return changed;
}

bool IsPaintedOver(const ShellImageView& image, const PixelRect& rect, Color background) noexcept {
    if (rect.IsEmpty()) {
        return false;
    }

    const Color center = image.At((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    return !SameShellColor(center, background);
}

bool HasMarksOnOwnBackground(const ShellImageView& image, const PixelRect& rect) noexcept {
    if (rect.right < rect.left + MinimumMarkedExtent ||
        rect.bottom < rect.top + MinimumMarkedExtent) {
        return false;
    }

    const Color background = image.At(rect.left + 1, rect.top + 1);
    for (uint32 y = rect.top; y < rect.bottom; ++y) {
        for (uint32 x = rect.left; x < rect.right; ++x) {
            if (!SameShellColor(image.At(x, y), background)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks::editor
