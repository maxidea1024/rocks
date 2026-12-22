#pragma once

#include <Base/Types.h>

// 공급이 계산하는 굽기 값의 종류다(Docs/Design/Ignis 14.9.3절). 출처가 Geometry·Primitive·View인
// 문맥 값마다 하나다. 결과 형(Float·Double)은 문맥 값의 형을 따르므로, 같은 값의 Double 판과
// translated world 판(굽기 view의 PreViewTranslation은 0)은 한 종류다.
namespace rocks::bake_material {

enum class BakeContextField : uint8 {
    None = 0,

    // Geometry — 표본점 값.
    TexCoord,
    LightmapUv,
    VertexColor,
    VertexNormal,
    VertexTangent,
    TangentToWorld,
    TangentSign,
    LocalPosition,
    LocalNormal,
    WorldPosition,
    // Geometry — 접선 기저 변환(인자 0).
    TangentVectorToWorld,
    TangentNormalToWorld,
    WorldVectorToTangent,

    // Primitive — 인스턴스 상수.
    ObjectPosition,
    ActorPosition,
    ObjectBounds,
    ObjectRadius,
    ObjectOrientation,
    LocalBoundsHalf,
    LocalBoundsFull,
    LocalBoundsMin,
    LocalBoundsMax,
    LocalToWorld,
    WorldToLocal,
    // Primitive — 인스턴스 행렬 변환(인자 0).
    LocalPositionToWorld,
    LocalVectorToWorld,
    WorldPositionToLocal,
    WorldVectorToLocal,

    // View — 격자 값.
    ViewSize,
    SceneTexelSize,
    PixelPosition,
    SvPosition,
    ViewportUv,
    ScreenPosition,
    // View — 번역 대상 값.
    RenderPathDeferred,
    RenderPathForwardPlus,
    CapabilityTierSm5,
    CapabilityTierSm6
};

} // namespace rocks::bake_material
