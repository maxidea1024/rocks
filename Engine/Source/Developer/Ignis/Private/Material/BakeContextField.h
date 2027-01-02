#pragma once

#include <Base/Types.h>

// 공급이 계산하는 굽기 값의 종류다(Docs/Design/Ignis 14.9.3절). 출처가 Geometry·Primitive·View인
// 문맥 값마다 하나다. 출처가 Cloud·Sky인 값은 끝의 두 묶음이다(14.13.4·14.14.4절). 결과
// 형(Float·Double)은 문맥 값의 형을 따르므로, 같은 값의 Double 판과 translated world 판(굽기 view의
// PreViewTranslation은 0)은 한 종류다.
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
    // Primitive — 인자 0번부터의 custom primitive data.
    CustomPrimitiveData,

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
    CapabilityTierSm6,

    // Cloud — 표본점 값(14.13.4절).
    CloudWorldPosition,
    CloudTranslatedPosition,
    CloudCameraVector,
    CloudReflectionVector,
    CloudAltitude,
    CloudAltitudeInLayer,
    CloudNormAltitude,
    CloudShadowDistance,
    CloudConservativeDensity,
    CloudSkippingRadius,
    // Cloud — 관측 위치에서 정해지는 값.
    CloudCameraPosition,
    CloudPreViewTranslation,
    // Cloud — 인자 0을 받는 값: −관측 위치를 주기 s로 나눈 나머지, 정규화한 접선 노멀.
    CloudPeriodicOrigin,
    CloudTangentNormal,

    // Sky — 표본점 값(14.14.4절).
    SkyTranslatedPosition,
    SkyCameraVector,
    SkyTwoSidedSign,
    SkyPixelDepth,
    SkyViewportUv,
    SkyPixelPosition,
    SkySvPosition,
    SkyScreenPosition,
    // Sky — 인스턴스와 카메라에서 정해지는 값.
    SkyObjectTranslatedPosition,
    SkyActorTranslatedPosition,
    SkyCameraPosition,
    SkyPreViewTranslation,
    SkyTranslatedToViewMatrix,
    SkyViewToTranslatedMatrix,
    SkyNearPlane,
    // Sky — 인자 0을 받는 공간 변환과 주기 원점.
    SkyLocalToTranslated,
    SkyTranslatedToLocal,
    SkyTranslatedToView,
    SkyViewToTranslated,
    SkyPeriodicOrigin,
    // Sky — 광원과 대기(14.14.5절).
    SkyMainLightDirection,
    SkyMainLightIlluminance,
    SkyAtmosphericLightVector,
    SkyAtmosphericLightColor,
    SkyDistantLight,
    SkyAtmosphereLightDirection,
    SkyAtmosphereLightIlluminance,
    SkyAtmosphereGroundIlluminance,
    SkyAtmosphereViewLuminance,
    SkyAtmosphereAerialPerspective,

    // Hlod — 표본점 값(14.9.12절).
    HlodCameraVector,
    HlodCameraPosition,
    HlodTwoSidedSign,
    // Hlod — 가시 거리와 소스 인스턴스 값.
    HlodPixelDepth,
    HlodInstanceCustomData,
    HlodInstanceRandom
};

} // namespace rocks::bake_material
