#include "ThumbnailLineMask.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::editor {

namespace {

constexpr usize LineMaskChannels = 4;

// point에서 선분까지의 거리다(길이 0이면 점까지의 거리).
double DistanceToSegment(Vec2d point, Vec2d from, Vec2d to) noexcept {
    const double alongX = to.x - from.x;
    const double alongY = to.y - from.y;
    const double lengthSquared = alongX * alongX + alongY * alongY;
    double at = 0.0;
    if (lengthSquared > 0.0) {
        at = ((point.x - from.x) * alongX + (point.y - from.y) * alongY) / lengthSquared;
        at = math::Clamp(at, 0.0, 1.0);
    }

    const double awayX = point.x - (from.x + alongX * at);
    const double awayY = point.y - (from.y + alongY * at);
    return math::Sqrt(awayX * awayX + awayY * awayY);
}

// value를 담는 픽셀 번호다([0, count]로 자른다).
uint32 PixelBound(double value, uint32 count) noexcept {
    return static_cast<uint32>(math::Clamp(value, 0.0, static_cast<double>(count)));
}

uint8 MixByte(uint8 under, uint8 over, float amount) noexcept {
    const float mixed =
        static_cast<float>(under) + (static_cast<float>(over) - static_cast<float>(under)) * amount;
    return static_cast<uint8>(mixed + 0.5f);
}

} // namespace

Result<void> ThumbnailLineMask::Reset(uint32 width, uint32 height) noexcept {
    coverage_.Clear();
    width_ = 0;
    height_ = 0;
    const usize count = static_cast<usize>(width) * height;
    if (auto sized = coverage_.TryResize(count); !sized) {
        return sized;
    }

    width_ = width;
    height_ = height;
    return Result<void>::Success();
}

void ThumbnailLineMask::AddSegment(Vec2d from, Vec2d to, double thickness) noexcept {
    // 픽셀 가운데가 선의 가장자리에서 반 픽셀 안이면 일부만 덮는다.
    const double reach = thickness * 0.5 + 0.5;
    const uint32 left = PixelBound(math::Min(from.x, to.x) - reach, width_);
    const uint32 right = PixelBound(math::Max(from.x, to.x) + reach + 1.0, width_);
    const uint32 top = PixelBound(math::Min(from.y, to.y) - reach, height_);
    const uint32 bottom = PixelBound(math::Max(from.y, to.y) + reach + 1.0, height_);
    for (uint32 y = top; y < bottom; ++y) {
        for (uint32 x = left; x < right; ++x) {
            const double distance = DistanceToSegment(Vec2d(x + 0.5, y + 0.5), from, to);
            const float covered = static_cast<float>(math::Clamp(reach - distance, 0.0, 1.0));
            float& kept = coverage_[static_cast<usize>(y) * width_ + x];
            kept = math::Max(kept, covered);
        }
    }
}

void ThumbnailLineMask::Blend(Color color, raster::RasterImage& image) const noexcept {
    ROCKS_ASSERT(image.width == width_ && image.height == height_);
    for (usize at = 0; at < coverage_.Size(); ++at) {
        const float covered = coverage_[at];
        if (covered <= 0.0f) {
            continue;
        }

        uint8* pixel = image.pixels.Data() + at * LineMaskChannels;
        pixel[0] = MixByte(pixel[0], color.r, covered);
        pixel[1] = MixByte(pixel[1], color.g, covered);
        pixel[2] = MixByte(pixel[2], color.b, covered);
    }
}

} // namespace rocks::editor
