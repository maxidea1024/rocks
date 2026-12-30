#pragma once

#include <Base/Types.h>

// view 하나의 Radia 설정이다(Docs/Design/Renderer 37.5m절 7 — UE 5.8 FPostProcessSettings Lumen*,
// 기본값은 Engine/Private/Scene.cpp). DynamicGiMethod::Radia를 고른 view만 쓴다. 범위를 벗어난 값은
// 렌더러가 자른다.
//
// 사용 예(실내를 조금 밝게, 잡음을 줄여서):
//   render::PostSettings post;
//   post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
//   post.radia.finalGatherQuality = 2.0f;
//   post.radia.skylightLeaking = 0.02f;
//   desc.post = post;
namespace rocks::render {

// 하드웨어 광선이 맞은 자리의 빛을 구하는 방식의 요청이다(Docs/Design/RayScene 8.4.8절 — UE
// ELumenRayLightingModeOverride).
enum class RadiaRayLightingMode : uint8 {
    // 프로젝트의 설정(CVar render.radia.hardware_ray_tracing.lighting_mode)을 쓴다.
    Default = 0,
    // surface cache에 이미 구한 빛을 읽는다. 가장 싸다.
    SurfaceCache = 1,
    // 반사의 히트에서만 머티리얼을 평가해 비춘다.
    HitLightingForReflections = 2,
    // 간접광과 반사의 히트를 모두 그렇게 한다. 가장 비싸다.
    HitLighting = 3
};
inline constexpr uint8 LastRadiaRayLightingMode = 3;

struct PostRadiaSettings {
    // 하드웨어 광선 추적을 쓰지 않으면 뜻이 없다.
    RadiaRayLightingMode rayLighting = RadiaRayLightingMode::Default;
    // 표면이 서로 비추는 빛의 품질이다. 크면 광선이 늘고, 6 이상이면 probe도 두 배로 촘촘하다.
    float sceneLightingQuality = 1.0f;
    // 크면 더 작은 물체도 Radia 장면에 넣는다. 여러 view의 가장 큰 값을 쓴다.
    float sceneDetail = 1.0f;
    // 이 거리(cm)까지 장면을 둔다. 전역 거리장의 clipmap 수를 정한다.
    float sceneViewDistance = 20000.0f;
    // 장면의 빛이 바뀌는 속도다. 크면 한 프레임에 더 많은 표면을 다시 비춘다. 여러 view의 가장 큰
    // 값을 쓴다.
    float sceneLightingUpdateSpeed = 1.0f;
    // 화면 간접광의 품질이다. 크면 광선이 늘고, 6 이상이면 probe도 두 배로 촘촘하다.
    float finalGatherQuality = 1.0f;
    // 화면 간접광이 바뀌는 속도다. 크면 지난 프레임을 덜 섞는다(잡음이 는다).
    float finalGatherLightingUpdateSpeed = 1.0f;
    // 광선을 먼저 화면의 깊이로 추적한다. 끄면 보이는 것에 따라 빛이 달라지지 않는다.
    bool finalGatherScreenTraces = true;
    // 광선이 가는 가장 먼 거리(cm)다.
    float maxTraceDistance = 20000.0f;
    // surface cache 해상도 배율(0.5–1)이다. 첫 Radia view의 값을 쓴다.
    float surfaceCacheResolution = 1.0f;
    // 간접광이 읽는 표면의 확산색을 밝게 한다(1–4). 1이면 그대로다. 첫 Radia view의 값을 쓴다.
    float diffuseColorBoost = 1.0f;
    // 막힌 광선에도 더하는 하늘의 비율과 색(선형 RGB)이다. fullSkylightLeakingDistance(cm)보다
    // 가까이서 막히면 그만큼 줄인다.
    float skylightLeaking = 0.0f;
    float skylightLeakingTint[3] = {1.0f, 1.0f, 1.0f};
    float fullSkylightLeakingDistance = 1000.0f;
    // 짧은 거리 AO의 세기(0–1)다. 0이면 구하지 않는다(37.5n절 7).
    float ambientOcclusionIntensity = 1.0f;
    // 아래 셋은 ReflectionMethod::Radia를 고른 view만 쓴다(37.5o절 7). 반사의 품질(0.25–20)이다.
    // 크면 잡음을 지울 때 이웃을 더 본다. 0.25 이하면 2 × 2픽셀에 광선 하나만 쏜다.
    float reflectionQuality = 1.0f;
    // 반사 광선을 먼저 화면의 깊이로 추적한다. 끄면 보이는 것에 따라 반사가 달라지지 않는다.
    bool reflectionScreenTraces = true;
    // 이 거칠기까지 광선을 쏜다(0–1). 더 거친 표면은 화면 probe의 빛을 읽는다.
    float reflectionMaxRoughness = 0.4f;
    // 반사 광선이 튕기는 가장 많은 횟수(1–8)다. 1이면 거울에 비친 거울이 검다. 히트를 그 자리에서
    // 비추는 하드웨어 광선 추적 반사만 쓴다(Docs/Design/RayScene 8.4.7절).
    uint32 reflectionMaxBounces = 1;
    // 맨 앞의 반투명 표면(유리, 물방울)에도 반사 광선을 쏜다. 비용이 반사 하나만큼 더 든다. 끄면
    // 반투명은 world probe의 흐린 반사를 읽는다(37.5r절).
    bool reflectionFrontLayer = false;

    bool operator==(const PostRadiaSettings&) const noexcept = default;
};

} // namespace rocks::render
