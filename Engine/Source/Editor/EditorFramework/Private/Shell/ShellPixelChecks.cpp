#include "ShellPixelChecks.h"

namespace rocks::editor {

namespace {

// 캡처 RGBA 한 화소의 byte 수다.
constexpr usize RgbaBytes = 4;
// 바탕 표본을 안쪽 모서리에서 잡을 때 필요한 최소 한 변(테두리 1 + 표본 1 + 나머지 1)이다.
constexpr uint32 MinimumMarkedExtent = 3;

// 그리기가 꼭짓점을 맞추는 정수 자리다(.5는 올림 — UiCore DrawBatch.cpp SnapCoordinate).
uint32 SnapToExtent(float value, uint32 extent) noexcept {
    const float snapped = value + 0.5f;
    if (!(snapped > 0.0f)) {
        return 0;
    }

    return snapped >= static_cast<float>(extent) ? extent : static_cast<uint32>(snapped);
}

bool IsNearColor(Color a, Color b, int32 tolerance) noexcept {
    const auto near = [tolerance](uint8 x, uint8 y) noexcept {
        const int32 difference = static_cast<int32>(x) - static_cast<int32>(y);
        return difference <= tolerance && difference >= -tolerance;
    };
    return near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b);
}

// 그림 견주기의 칸 수(한 변 — 맨 바깥 칸은 보지 않는다)와 칸 평균의 채널 차이 상한이다.
constexpr uint32 PictureCells = 8;
constexpr uint32 MinimumPictureCellExtent = 2;
constexpr int32 PictureCellTolerance = 14;

bool HasPictureCells(const PixelRect& rect) noexcept {
    return rect.right - rect.left >= PictureCells * MinimumPictureCellExtent &&
           rect.bottom - rect.top >= PictureCells * MinimumPictureCellExtent;
}

// rect를 PictureCells × PictureCells로 나눈 칸 하나의 평균 색이다.
Color CellAverage(const ShellImageView& image, const PixelRect& rect, uint32 column,
                  uint32 row) noexcept {
    const uint32 width = rect.right - rect.left;
    const uint32 height = rect.bottom - rect.top;
    const uint32 right = rect.left + width * (column + 1) / PictureCells;
    const uint32 bottom = rect.top + height * (row + 1) / PictureCells;
    uint64 red = 0;
    uint64 green = 0;
    uint64 blue = 0;
    uint64 count = 0;
    for (uint32 y = rect.top + height * row / PictureCells; y < bottom; ++y) {
        for (uint32 x = rect.left + width * column / PictureCells; x < right; ++x) {
            const Color color = image.At(x, y);
            red += color.r;
            green += color.g;
            blue += color.b;
            ++count;
        }
    }

    return Color{static_cast<uint8>(red / count), static_cast<uint8>(green / count),
                 static_cast<uint8>(blue / count), 255};
}

} // namespace

Color ShellImageView::At(uint32 x, uint32 y) const noexcept {
    const usize offset = (static_cast<usize>(y) * width + x) * RgbaBytes;
    return Color{rgba[offset], rgba[offset + 1], rgba[offset + 2], rgba[offset + 3]};
}

PixelRect ToPixelRect(const Box2<float>& bounds, uint32 width, uint32 height) noexcept {
    return {SnapToExtent(bounds.min.x, width), SnapToExtent(bounds.min.y, height),
            SnapToExtent(bounds.max.x, width), SnapToExtent(bounds.max.y, height)};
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

bool ShowsScaledPicture(const ShellImageView& image, const PixelRect& rect,
                        const ShellImageView& picture) noexcept {
    const PixelRect whole{0, 0, picture.width, picture.height};
    if (rect.IsEmpty() || whole.IsEmpty() || rect.right > image.width ||
        rect.bottom > image.height || !HasPictureCells(rect) || !HasPictureCells(whole)) {
        return false;
    }

    for (uint32 row = 1; row + 1 < PictureCells; ++row) {
        for (uint32 column = 1; column + 1 < PictureCells; ++column) {
            if (!IsNearColor(CellAverage(image, rect, column, row),
                             CellAverage(picture, whole, column, row), PictureCellTolerance)) {
                return false;
            }
        }
    }

    return true;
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
