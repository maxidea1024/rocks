#include <Core/Containers/Array.h>
#include <RasterCodec/RasterDistanceField.h>
#include "TextureBuildSteps.h"

#include <math.h>

// 텍스처 거리장 쿠킹 단계다(Docs/Design/AssetSystem 12.18 TP8 — Rocks 확장, UI 유리 임의 모양이
// 쓴다). 거리 계산은 RasterCodec raster::BuildSignedDistanceField 하나다(쿠킹에서 다시 구현하지
// 않는다).
namespace rocks::texture_build_detail::build_distance_field {

namespace {

// 모양 경계 덮임이다(RasterCodec과 같다 — 이보다 크면 안쪽).
constexpr float DistanceFieldBoundary = 0.5f;

// 덮임으로 읽을 작업 픽셀 채널 번호다.
usize ChannelIndex(TextureDistanceFieldChannel channel) noexcept {
    switch (channel) {
    case TextureDistanceFieldChannel::Red:
        return Red;
    case TextureDistanceFieldChannel::Green:
        return Green;
    case TextureDistanceFieldChannel::Blue:
        return Blue;
    case TextureDistanceFieldChannel::Alpha:
    default:
        return Alpha;
    }
}

} // namespace

Result<void> BuildDistanceFieldLevel(Allocator& allocator, Level& level, uint32 spread,
                                     TextureDistanceFieldChannel channel) noexcept {
    if (level.depth != 1 || level.layers != 1 || level.width == 0 || level.height == 0 ||
        spread == 0 || spread > TextureDistanceFieldMaxSpread ||
        channel > TextureDistanceFieldChannel::Blue) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 넓힌 격자 한 변은 상한 이하다(spread는 상한 이하라 64비트 합이 넘치지 않는다).
    const uint64 margin = uint64{spread} * 2;
    const uint64 wideX = uint64{level.width} + margin;
    const uint64 wideY = uint64{level.height} + margin;
    if (wideX > raster::MaxDistanceFieldDimension || wideY > raster::MaxDistanceFieldDimension) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 width = static_cast<uint32>(wideX);
    const uint32 height = static_cast<uint32>(wideY);
    const usize count = usize{width} * height;
    // 둘레는 덮임 0이다(TryResize가 0으로 채운다).
    Array<float> coverage(allocator);
    if (auto sized = coverage.TryResize(count); !sized) {
        return sized;
    }

    // 안쪽(덮임 > 0.5 — 경계 0.5) texel 수를 센다. 하나도 없으면 빈 모양이다(부분 덮임만 있어도
    // RasterCodec은 유한한 양수 거리를 내므로 결과 값으로는 판정할 수 없다).
    const usize source = ChannelIndex(channel);
    usize inside = 0;
    for (uint32 y = 0; y < level.height; ++y) {
        float* row = coverage.Data() + (usize{y} + spread) * width + spread;
        for (uint32 x = 0; x < level.width; ++x) {
            row[x] = build_encode::Clamp01NansTo0(level.At(0, 0, y, x)[source]);
            inside += row[x] > DistanceFieldBoundary ? 1 : 0;
        }
    }

    if (inside == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<float> distances(allocator);
    if (auto sized = distances.TryResize(count); !sized) {
        return sized;
    }

    if (auto built =
            raster::BuildSignedDistanceField(coverage.View(), width, height, distances.View());
        !built) {
        return built;
    }

    // 안쪽 texel이 있고 둘레가 덮임 0이라 경계는 늘 있다. 그래도 닿지 않은 값(바깥 +, 안쪽 −)이
    // 남으면 계약 위반이라 빈 거리장을 내지 않는다.
    for (const float distance : distances) {
        if (!(fabsf(distance) < raster::DistanceFieldUnreached)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Level field(allocator);
    if (auto allocated = field.Allocate(width, height, 1, 1); !allocated) {
        return allocated;
    }

    for (usize index = 0; index < count; ++index) {
        float* texel = field.texels.Data() + index * Channels;
        texel[Red] = distances[index];
        texel[Green] = 0.0f;
        texel[Blue] = 0.0f;
        texel[Alpha] = 1.0f;
    }

    level = rocks::Move(field);
    return Result<void>::Success();
}

} // namespace rocks::texture_build_detail::build_distance_field
