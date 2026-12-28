#pragma once

#include <Collision/BodyCollisionDefaults.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveTypes.h>

namespace rocks {

// 지형 spline의 점이나 segment가 만드는 메시 컴포넌트에 적는 값이다(Docs/Design/Terrain 8.13.2절 —
// UE ULandscapeSplineControlPoint와 ULandscapeSplineSegment의 같은 이름 필드).
// TerrainSplinePoint::rendering과 TerrainSplineSegment::rendering이다. 컴포넌트를 바로 고치지 않고
// 여기를 고친다: 다시 만들 때 이 값이 들어간다.
//
// 사용 예:
//   TerrainSplineMeshSettings settings(allocator);
//   settings.castShadow = false;
//   (void)settings.collision.profileName.TryAssign("NoCollision");
ROCKS_STRUCT()
struct TerrainSplineMeshSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainSplineMeshSettings(Allocator& allocator) noexcept : collision(allocator) {
    }

    // 값이 유한하고 아래 필드의 범위 안인지다. 글에서 읽은 값을 검사할 때 쓴다.
    bool IsValid() const noexcept {
        constexpr int32 MaxStencil = 255;
        return math::IsFinite(maxDrawDistance) && maxDrawDistance >= 0.0f &&
               customDepthStencilValue >= 0 && customDepthStencilValue <= MaxStencil;
    }

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes",
                   Help = "Whether the meshes cast shadows.")
    bool castShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes",
                   Help = "Whether the meshes are hidden in game.")
    bool hiddenInGame = false;

    // 켜면 만든 메시를 그 자리의 칸에 두어 지형 region처럼 스트리밍한다. 끄면 늘 로드된다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   DisplayName = "Place Spline Meshes in Streaming Levels",
                   Help = "Whether the meshes are streamed with the terrain region they are in. If "
                          "off, they are always loaded.")
    bool placesInRegions = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes", DisplayName = "Max Draw Distance",
                   Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which the meshes are not drawn. 0 means no limit.")
    float maxDrawDistance = 0.0f;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   Help = "Sort order among translucent primitives. Higher values draw later.")
    int32 translucencySortPriority = 0;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   DisplayName = "Render CustomDepth Pass",
                   Help = "Draw the meshes into the custom depth buffer.")
    bool renderCustomDepth = false;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   EnableIf = "renderCustomDepth", Help = "Stencil bits written with custom depth.")
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   EnableIf = "renderCustomDepth", Min = 0, Max = 255,
                   DisplayName = "CustomDepth Stencil Value",
                   Help = "Stencil value written with custom depth.")
    int32 customDepthStencilValue = 0;

    ROCKS_PROPERTY(Edit, Category = "Collision", FlattenStruct)
    BodyCollisionDefaults collision;
};

} // namespace rocks
