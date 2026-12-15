#include "PixelMask.h"

#include "PixelCompare.h"

namespace rocks::ui {

namespace {

// 화소 중심 오프셋이다.
constexpr float PixelMaskCenter = 0.5f;
// 마스크 화소 값이다(빈 화소는 0). 회전 경계 화소 둘레만 띠로 봐준다.
constexpr uint8 PixelMaskExact = 1;
constexpr uint8 PixelMaskBanded = 2;

// 2차원 외적(b − a) × (p − a)다.
float PixelMaskCross(Vec2 a, Vec2 b, Vec2 p) noexcept {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

} // namespace

PixelMask::PixelMask(Allocator& allocator) noexcept : filled_(allocator) {
}

Result<void> PixelMask::Reset(uint32 width, uint32 height) noexcept {
    if (width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    filled_.Clear();
    if (auto sized = filled_.TryResize(static_cast<usize>(width) * height); !sized) {
        return sized;
    }

    for (usize index = 0; index < filled_.Size(); ++index) {
        filled_[index] = 0;
    }

    width_ = width;
    height_ = height;
    return Result<void>::Success();
}

uint32 PixelMask::Width() const noexcept {
    return width_;
}

uint32 PixelMask::Height() const noexcept {
    return height_;
}

void PixelMask::AddRect(float x, float y, float width, float height) noexcept {
    for (uint32 row = 0; row < height_; ++row) {
        const float centerY = static_cast<float>(row) + PixelMaskCenter;
        if (centerY < y || centerY >= y + height) {
            continue;
        }

        for (uint32 column = 0; column < width_; ++column) {
            const float centerX = static_cast<float>(column) + PixelMaskCenter;
            uint8& filled = filled_[static_cast<usize>(row) * width_ + column];
            if (centerX >= x && centerX < x + width && filled == 0) {
                filled = PixelMaskExact;
            }
        }
    }
}

void PixelMask::AddConvexQuad(const Vec2 (&corners)[4]) noexcept {
    constexpr usize CornerCount = 4;
    for (uint32 row = 0; row < height_; ++row) {
        for (uint32 column = 0; column < width_; ++column) {
            const Vec2 center(static_cast<float>(column) + PixelMaskCenter,
                              static_cast<float>(row) + PixelMaskCenter);
            bool positive = false;
            bool negative = false;
            for (usize edge = 0; edge < CornerCount; ++edge) {
                const float side =
                    PixelMaskCross(corners[edge], corners[(edge + 1) % CornerCount], center);
                positive = positive || side > 0;
                negative = negative || side < 0;
            }

            if (!(positive && negative)) {
                filled_[static_cast<usize>(row) * width_ + column] = PixelMaskBanded;
            }
        }
    }
}

bool PixelMask::IsNearBanded(uint32 x, uint32 y, uint32 band) const noexcept {
    const uint32 left = x > band ? x - band : 0;
    const uint32 top = y > band ? y - band : 0;
    const uint32 right = x + band < width_ ? x + band : width_ - 1;
    const uint32 bottom = y + band < height_ ? y + band : height_ - 1;
    for (uint32 row = top; row <= bottom; ++row) {
        for (uint32 column = left; column <= right; ++column) {
            if (filled_[static_cast<usize>(row) * width_ + column] == PixelMaskBanded) {
                return true;
            }
        }
    }

    return false;
}

Result<PixelLeaks> PixelMask::CountLeaks(Span<const uint8> rgba, Span<const uint8> background,
                                         uint32 band, uint8 tolerance,
                                         Array<uint8>* marks) const noexcept {
    const usize pixels = static_cast<usize>(width_) * height_;
    if (rgba.Size() != pixels * PixelRgbaBytes || background.Size() != PixelRgbaBytes) {
        return Result<PixelLeaks>::Failure(ErrorCode::InvalidArgument);
    }

    if (marks != nullptr) {
        marks->Clear();
        if (auto sized = marks->TryResize(pixels); !sized) {
            return Result<PixelLeaks>::Failure(sized.Error());
        }

        for (usize index = 0; index < pixels; ++index) {
            (*marks)[index] = 0;
        }
    }

    PixelLeaks leaks;
    for (uint32 y = 0; y < height_; ++y) {
        for (uint32 x = 0; x < width_; ++x) {
            if (filled_[static_cast<usize>(y) * width_ + x] != 0 || IsNearBanded(x, y, band)) {
                continue;
            }

            const usize offset = (static_cast<usize>(y) * width_ + x) * PixelRgbaBytes;
            bool differs = false;
            for (usize channel = 0; channel < PixelRgbaBytes; ++channel) {
                const uint8 a = rgba[offset + channel];
                const uint8 b = background[channel];
                differs = differs || (a > b ? a - b : b - a) > tolerance;
            }

            if (!differs) {
                continue;
            }

            if (leaks.count == 0) {
                leaks.firstX = x;
                leaks.firstY = y;
            }

            ++leaks.count;
            if (marks != nullptr) {
                (*marks)[static_cast<usize>(y) * width_ + x] = 1;
            }
        }
    }

    return Result<PixelLeaks>::Success(leaks);
}

} // namespace rocks::ui
