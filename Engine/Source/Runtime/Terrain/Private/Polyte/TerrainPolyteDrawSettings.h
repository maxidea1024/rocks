#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/ShadowCacheBehavior.h>

namespace rocks {

class StaticMeshComponent;
class TerrainComponent;

// 묶음의 component가 모두 같아야 하는 그리기 설정이다(Docs/Design/Terrain 16.7절).
// TerrainRenderDesc에 싣는 값과 짝이다: 거기에 설정을 더하면 여기에도 더한다.
struct TerrainPolyteDrawSettings {
    bool isVisible = true;
    bool castShadow = true;
    bool castContactShadow = true;
    bool castVolumetricTranslucentShadow = false;
    bool castShadowAsTwoSided = false;
    ShadowCacheBehavior shadowCacheBehavior = ShadowCacheBehavior::Auto;
    bool receivesDecals = true;
    bool holdout = false;
    bool renderCustomDepth = false;
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;
    int32 customDepthStencilValue = 0;
    float maxDrawDistance = 0.0f;

    friend bool operator==(const TerrainPolyteDrawSettings&,
                           const TerrainPolyteDrawSettings&) noexcept = default;

    static TerrainPolyteDrawSettings Of(const TerrainComponent& component) noexcept;

    // 메시에 넣는다. 그리기 거리는 넣지 않는다: 거리가 있는 묶음은 메시로 그리지 않는다.
    Result<void> ApplyTo(StaticMeshComponent& mesh) const noexcept;
};

} // namespace rocks
