#include <Renderer/RadiaLightingUpdate.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RadiaScene.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaSceneLayout.h>

namespace rocks::render {

namespace {

constexpr float RadiaMaxUpdateFactor = 1024.0f;
// 쓰지 않는 평면의 거리다. 어느 상자도 이 평면의 바깥이 아니다.
constexpr float RadiaUnusedPlaneDistance = 1.0e8f;

} // namespace

uint32 RadiaLightingUpdateTiles(const RadiaSettings& settings, uint32 atlasSize) noexcept {
    if (settings.freeze) {
        return 0;
    }

    const float speed = math::Clamp(settings.lighting.updateSpeed, 0.5f, 16.0f);
    const float ratio =
        platform::PlatformMath::Floor(settings.lighting.directUpdateFactor / speed + 0.5f);
    const float factor =
        settings.lighting.updateAll ? 1.0f : math::Clamp(ratio, 1.0f, RadiaMaxUpdateFactor);
    const uint32 side = static_cast<uint32>(
        platform::PlatformMath::Ceil(static_cast<float>(atlasSize) / math::Sqrt(factor) + 0.5f));
    const uint32 tiles = (side + RadiaLightingTileSize - 1) / RadiaLightingTileSize;
    // 적어도 페이지 하나는 들어간다.
    const uint32 least = RadiaPhysicalPageSize / RadiaLightingTileSize;
    const uint32 most = math::Max(atlasSize / RadiaLightingTileSize, least);
    const uint32 bounded = math::Clamp(tiles, least, most);
    return bounded * bounded;
}

float RadiaUpdateSpeed(double distance, double firstClipmapExtent, bool nearFrustum) noexcept {
    const double speed = 1.0 / (1.0 + math::Max(distance / firstClipmapExtent, 0.0));
    return static_cast<float>(nearFrustum ? 2.0 * speed : speed);
}

uint32 RadiaUpdateBucket(uint32 frames, float speed) noexcept {
    const float importance =
        platform::PlatformMath::Log2(math::Max(4.0f * static_cast<float>(frames) * speed, 1.0f));
    const float last = static_cast<float>(RadiaLightingBucketCount - 1);
    return static_cast<uint32>(last - math::Clamp(importance, 0.0f, last));
}

RadiaUpdateLimit SelectRadiaUpdateLimit(Span<const uint32> tilesOfBucket, uint32 budget) noexcept {
    uint32 sum = 0;
    for (uint32 bucket = 0; bucket < tilesOfBucket.Size(); ++bucket) {
        if (sum + tilesOfBucket[bucket] >= budget) {
            return RadiaUpdateLimit{bucket, budget - sum};
        }

        sum += tilesOfBucket[bucket];
    }

    return RadiaUpdateLimit{RadiaLightingBucketCount, budget};
}

void PackRadiaLightingView(const RenderView& view, float frustumDistance,
                           Span<shader::ShaderFloat4> out) noexcept {
    shader::ShaderFloat3 high{};
    shader::ShaderFloat3 low{};
    SplitDoubleFloat(view.cameraLocation, high, low);
    out[RadiaLightingViewCameraHigh] = shader::ShaderFloat4{high.x, high.y, high.z, 0.0f};
    out[RadiaLightingViewCameraLow] = shader::ShaderFloat4{low.x, low.y, low.z, 0.0f};
    for (uint32 index = 0; index < RadiaLightingViewPlaneCount; ++index) {
        shader::ShaderFloat4& row = out[RadiaLightingViewPlanes + index];
        row = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, RadiaUnusedPlaneDistance};
        if (frustumDistance < 0.0f) {
            // 법선이 0이므로 상자의 크기와 상관없이 늘 바깥이다.
            row.w = -RadiaUnusedPlaneDistance;
        } else if (index < view.frustum.planeCount) {
            const auto& plane = view.frustum.planes[index];
            row = shader::ShaderFloat4{static_cast<float>(plane.normal.x),
                                       static_cast<float>(plane.normal.y),
                                       static_cast<float>(plane.normal.z),
                                       static_cast<float>(-plane.distance) + frustumDistance};
        }
    }
}

} // namespace rocks::render
