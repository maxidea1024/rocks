#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>

// 장면 광원 기술이다(Docs/Design/Renderer 24.2절 — RS1). 게임 lane이 단위 변환·온도·밝기를 반영한
// 셰이더 값으로 보낸다(UE FLightSceneProxy의 셰이더 파라미터 몫).
namespace rocks::render {

// 광원 종류다. 값은 UE light type 번호와 같다(Sh/Shared/LightDefinitions.h — 0 directional, 1
// point, 2 spot, 3 rect). Rect는 RS9다(받지 않는다).
enum class RenderLightKind : uint8 {
    Directional = 0,
    Point = 1,
    Spot = 2
};

// 한 장면에 그리는 directional 광원 상한이다(24.4절 — 결정적 순서로 앞에서부터).
inline constexpr uint32 RendererMaxDirectionalLights = 4;
// lighting channel 비트 마스크다(UE 채널 0–2).
inline constexpr uint32 RenderLightChannelMask = 0x7;
// point 광원의 원뿔 값이다(UE FPointLightSceneProxy — 원뿔 감쇠가 늘 1이 된다).
inline constexpr float RenderPointLightCosOuterCone = -2.0f;
inline constexpr float RenderPointLightInvCosConeDifference = 1.0f;

// 그림자 칸 기본값과 범위다(UE 광원 컴포넌트 기본·Clamp — 26.2절).
inline constexpr float RenderLightDefaultShadowBias = 0.5f;
inline constexpr float RenderLightMaxShadowBias = 10.0f;
inline constexpr double RenderLightDefaultDynamicShadowDistance = 40000.0;
inline constexpr uint32 RenderLightDefaultShadowCascades = 4;
inline constexpr uint32 RenderLightMaxShadowCascades = 10;
inline constexpr float RenderLightDefaultCascadeDistributionExponent = 3.0f;
inline constexpr float RenderLightMinCascadeDistributionExponent = 0.1f;
inline constexpr float RenderLightMaxCascadeDistributionExponent = 10.0f;
inline constexpr float RenderLightDefaultCascadeTransitionFraction = 0.1f;
inline constexpr float RenderLightMaxCascadeTransitionFraction = 0.3f;

struct RenderLightDesc {
    RenderLightKind kind = RenderLightKind::Point;
    // world 위치(cm)다(directional은 쓰지 않는다).
    Vec3d position;
    // 광원이 비추는 방향의 반대(단위 벡터 — UE 저장값 −GetDirection)와 접선이다.
    Vec3d direction{0.0, 0.0, 1.0};
    Vec3d tangent{1.0, 0.0, 0.0};
    // 선형 셰이더 색(색 × 밝기 × 온도 — 24.2절 단위 표)이다.
    Vec3d color;
    // local 광원 감쇠 반경(cm, > 0)이다.
    double attenuationRadius = 1000.0;
    // 역제곱이면 0, 아니면 지수 falloff다.
    float falloffExponent = 0.0f;
    // spot 원뿔(UE CosOuterCone·1/(cosInner − cosOuter)) — point는 (−2, 1)이어야 한다.
    float cosOuterCone = RenderPointLightCosOuterCone;
    float invCosConeDifference = RenderPointLightInvCosConeDifference;
    // 구 광원 크기다(local cm — directional은 sin(반각)이라 1 이하).
    float sourceRadius = 0.0f;
    float softSourceRadius = 0.0f;
    // 캡슐 길이(cm — RS1은 0만 정확, RS9)다.
    float sourceLength = 0.0f;
    float specularScale = 1.0f;
    float diffuseScale = 1.0f;
    // lighting channel 비트(RenderLightChannelMask 안)다.
    uint32 lightingChannels = 1;
    // directional forward shading 우선순위(UE ForwardShadingPriority — 높은 것이 앞)다.
    int32 forwardShadingPriority = 0;
    // 동적 그림자를 만드는가(UE CastShadows && CastDynamicShadows — Renderer 26.2절)다. 컴포넌트를
    // 읽는 쪽이 채운다 — 기본은 거짓(손으로 만든 desc는 그림자가 없다).
    bool castShadows = false;
    // 사용자 bias·slope bias(UE GetUserShadowBias·GetUserShadowSlopeBias — 0–10), 해상도 배율,
    // 그림자 경계 선명도(UE ShadowSharpen 0–1)다.
    float shadowBias = RenderLightDefaultShadowBias;
    float shadowSlopeBias = RenderLightDefaultShadowBias;
    float shadowResolutionScale = 1.0f;
    float shadowSharpen = 0.0f;
    // directional CSM(UE DynamicShadowDistanceMovableLight·DynamicShadowCascades·
    // CascadeDistributionExponent·CascadeTransitionFraction·ShadowCascadeBiasDistribution)이다.
    double dynamicShadowDistance = RenderLightDefaultDynamicShadowDistance;
    uint32 dynamicShadowCascades = RenderLightDefaultShadowCascades;
    float cascadeDistributionExponent = RenderLightDefaultCascadeDistributionExponent;
    float cascadeTransitionFraction = RenderLightDefaultCascadeTransitionFraction;
    float shadowCascadeBiasDistribution = 1.0f;
};

struct RenderLightAdd {
    RenderLightId id;
    RenderLightDesc desc;
};

// 값 교체다(id 유지 — 색·세기·반경·원뿔 등, 24.3절).
struct RenderLightUpdate {
    RenderLightId id;
    RenderLightDesc desc;
};

// 위치·방향만 바꾼다(변환 — 프레임 끝 한 번).
struct RenderLightTransform {
    RenderLightId id;
    Vec3d position;
    Vec3d direction;
    Vec3d tangent;
};

// 장면 height fog 값이다(Renderer 28.2절 — UE FExponentialHeightFogSceneInfo 변환 뒤 값,
// SceneCore.cpp:399–407: 밀도·falloff는 표시 배율 ÷ 1000, 둘째 층 높이 = 높이 + offset). 층은
// 둘이다.
struct RenderHeightFogDesc {
    bool present = false;
    float density[2] = {};
    float heightFalloff[2] = {};
    // 층 높이(cm, 월드 Z)다.
    double height[2] = {};
    // 안개 inscattering 색(선형 휘도 — UE FogInscatteringLuminance)과 방향성 inscattering 색(UE
    // DirectionalInscatteringLuminance — 광원 휘도를 곱하기 전)이다.
    Vec3d inscatteringColor;
    Vec3d directionalInscatteringColor;
    float directionalInscatteringExponent = 4.0f;
    float directionalInscatteringStartDistance = 10000.0f;
    float maxOpacity = 1.0f;
    float startDistance = 0.0f;
    float endDistance = 0.0f;
    float cutoffDistance = 0.0f;
};

// 장면 sky light 값이다(24.2절 — RS1은 값만 두고 SH는 0, capture는 RS7).
struct RenderSkyLightDesc {
    bool present = false;
    // 색 × 세기(선형)다.
    Vec3d color;
    bool lowerHemisphereIsBlack = true;
    Vec3d lowerHemisphereColor;
};

} // namespace rocks::render
