#include <Renderer/VirtualShadowTerrainLod.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainSharedGeometry.h>

namespace rocks::render {

namespace virtual_shadow_terrain_lod {

// 마지막 LOD 바로 아래로 자를 때 빼는 값이다.
constexpr float LastLodMargin = 1.0e-4f;

// LOD source에서 target으로 바뀔 때의 가장 큰 높이 차(local)다. lodCount는 표가 다루는 LOD 수다.
// 배치는 TerrainTools의 TerrainComponentTexels::MipToMipMaxDeltaIndex와 같다.
double HeightDelta(const TerrainRenderDesc& desc, int32 lodCount, int32 source,
                   int32 target) noexcept {
    usize offset = 0;
    for (int32 lod = 0; lod < source; ++lod) {
        offset += static_cast<usize>(lodCount - 1 - lod);
    }

    return desc.mipToMipMaxDeltas[offset + static_cast<usize>(target - source - 1)];
}

} // namespace virtual_shadow_terrain_lod

using namespace virtual_shadow_terrain_lod;

bool VirtualShadowTerrainLodsDiffer(const TerrainRenderDesc& desc, float first,
                                    float second) noexcept {
    const int32 lodCount = TerrainMaxLodIndex(desc.subsectionSizeQuads) + 1;
    if (desc.mipToMipMaxDeltas.IsEmpty() || desc.lastLodIndex < 1) {
        return false;
    }

    // UE FLandscapeComponentSceneProxy::ShouldInvalidateShadows의 식이다. 두 LOD를 작은 쪽의
    // mip에서 잰 높이 차로 바꿔 견준다.
    const float last = static_cast<float>(desc.lastLodIndex) - LastLodMargin;
    const float source = math::Clamp(math::Min(first, second), 0.0f, last);
    const float target = math::Clamp(math::Max(first, second), 0.0f, last);
    const int32 sourceLod = math::FloorToInt32(source);
    const int32 targetLod = math::FloorToInt32(target);
    const double sourceDelta = HeightDelta(desc, lodCount, sourceLod, sourceLod + 1) *
                               static_cast<double>(source - static_cast<float>(sourceLod));
    const double targetDelta = HeightDelta(desc, lodCount, sourceLod, targetLod + 1) *
                               static_cast<double>(target - static_cast<float>(sourceLod)) /
                               static_cast<double>(targetLod + 1 - sourceLod);
    const Vec3d up(desc.localToWorld.At(2, 0), desc.localToWorld.At(2, 1),
                   desc.localToWorld.At(2, 2));
    const double error = math::Abs(targetDelta - sourceDelta) * up.Length();
    if (error <= VirtualShadowTerrainHeightError) {
        return false;
    }

    // 성긴 LOD일수록 오차가 크지만 화면에서는 작아 덜 보인다.
    const float limit =
        math::Min(ComputeTerrainLodFromScreenSize(desc, VirtualShadowTerrainScreenSize *
                                                            VirtualShadowTerrainScreenSize),
                  static_cast<float>(desc.lastLodIndex));
    const double fade =
        limit > 0.0f ? math::Clamp(1.0 - static_cast<double>(source / limit), 0.0, 1.0) : 1.0;
    return error * fade * fade > VirtualShadowTerrainHeightError;
}

bool AddVirtualShadowTerrainLod(const TerrainRenderDesc& desc, float lod,
                                VirtualShadowTerrainLods& drawn) noexcept {
    if (drawn.IsEmpty()) {
        drawn = VirtualShadowTerrainLods{lod, lod};
        return false;
    }

    if (VirtualShadowTerrainLodsDiffer(desc, drawn.low, lod) ||
        VirtualShadowTerrainLodsDiffer(desc, drawn.high, lod)) {
        drawn = VirtualShadowTerrainLods{lod, lod};
        return true;
    }

    drawn.low = math::Min(drawn.low, lod);
    drawn.high = math::Max(drawn.high, lod);
    return false;
}

} // namespace rocks::render
