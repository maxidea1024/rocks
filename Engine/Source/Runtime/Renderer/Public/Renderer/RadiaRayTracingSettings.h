#pragma once

#include <Base/Types.h>
#include <RenderData/PostRadiaSettings.h>
#include <Renderer/IndirectLighting.h>

namespace rocks::render {

// 광선이 맞은 자리의 빛을 구하는 방식이다(Docs/Design/RayScene 8.4절 — UE
// r.Lumen.HardwareRayTracing.LightingMode, 값도 같다).
enum class RadiaRayLighting : uint8 {
    // surface cache에 이미 구한 빛을 읽는다.
    SurfaceCache = 0,
    // 화면 probe와 world probe, 반사의 히트에서 머티리얼을 평가해 그 자리에서 비춘다.
    HitLighting = 1,
    // 반사의 히트만 그렇게 한다.
    HitLightingForReflections = 2,
};

// 히트를 비추는 광원의 그림자다(…HitLighting.ShadowMode, 값은 Shared/RaySceneLayout.h의
// RayHitShadows*와 같다).
enum class RadiaHitShadows : uint8 {
    None = 0,
    // 광원의 가운데로 쏜다.
    Center = 1,
    // 광원의 면에서 고른 한 점으로 쏜다.
    Area = 2,
};

// Radia의 하드웨어 광선 추적 설정이다(Docs/Design/RayScene 5.1절 — CVar
// render.radia.hardware_ray_tracing.*, 괄호는 UE r.Lumen.*). 켜면 기능마다 거리장 추적이 광선
// 추적으로 바뀐다. 장치나 셰이더가 광선 추적을 받지 않으면 값과 상관없이 거리장을 추적한다.
struct RadiaRayTracingSettings {
    // 끄면 모든 기능이 거리장을 추적한다(HardwareRayTracing).
    bool enabled = true;
    // 화면 probe의 광선(ScreenProbeGather.HardwareRayTracing)과 반사 광선
    // (Reflections.HardwareRayTracing)이다.
    bool probes = true;
    bool reflections = true;
    // surface cache 직접광의 그림자(LumenScene.DirectLighting.HardwareRayTracing), 간접광의
    // 광선(LumenScene.Radiosity.HardwareRayTracing), world probe의 광선
    // (RadianceCache.HardwareRayTracing), 반투명 볼륨의
    // 광선(TranslucencyVolume.HardwareRayTracing)이다.
    bool directShadows = true;
    bool radiosity = true;
    bool worldProbes = true;
    bool translucencyVolume = true;
    // 짧은 거리 AO다(ScreenProbeGather.ShortRangeAO.HardwareRayTracing). 끄면 화면의 깊이로 찾는다.
    bool shortRangeOcclusion = false;
    // 광선이 맞기 시작하는 거리(cm)와, 시작을 표면의 법선 쪽으로 띄우는 거리(cm)다
    // (…HardwareRayTracing.Bias·…HardwareRayTracing.NormalBias).
    float bias = 0.1f;
    float normalBias = 0.1f;
    // 화면 추적이 멈춘 자리에서 이만큼(cm) 물러나 다시 쏜다(HardwareRayTracing.PullbackBias).
    float pullback = 8.0f;
    // surface cache의 그림자 광선이 시작을 광원 쪽으로 띄우는 거리(cm)와, 지역 광원에 닿기 전에
    // 멈추는 거리(cm)다(LumenScene.DirectLighting.HardwareRayTracing.ShadowRayBias·
    // …HardwareRayTracing.EndBias).
    float shadowBias = 1.0f;
    float shadowEndBias = 1.0f;
    // 히트의 빛과 그 그림자다. view의 설정(PostRadiaSettings::rayLighting)이 lighting을 바꿀 수
    // 있으므로 값을 직접 보지 말고 RadiaRayLightingOf를 부른다. 쿠킹한 프로젝트 셰이더에 히트의
    // 머티리얼이 없으면 lighting은 SurfaceCache로 본다.
    RadiaRayLighting lighting = RadiaRayLighting::SurfaceCache;
    RadiaHitShadows hitShadows = RadiaHitShadows::Area;

    bool operator==(const RadiaRayTracingSettings&) const noexcept = default;
};

// view가 쓰는 히트의 조명 방식이다. view의 요청이 Default가 아니면 그것이 먼저다(8.4.8절).
ROCKS_RENDERER_API RadiaRayLighting RadiaRayLightingOf(const RadiaRayTracingSettings& settings,
                                                       const PostRadiaSettings& view) noexcept;

// 그 방식에서 화면 probe와 world probe가, 반사가 히트를 그 자리에서 비추는가다.
constexpr bool ProbesShadeHits(RadiaRayLighting lighting) noexcept {
    return lighting == RadiaRayLighting::HitLighting;
}

constexpr bool ReflectionsShadeHits(RadiaRayLighting lighting) noexcept {
    return lighting != RadiaRayLighting::SurfaceCache;
}

// ReflectionMethod::RayTraced인 view의 반사가 쓰는 설정으로 바꾼다(9.2.2절): Radia의 스위치와
// 상관없이 광선을 쏘고, 적어도 반사의 히트를 그 자리에서 비춘다.
ROCKS_RENDERER_API void UseRayTracedReflections(RadiaRayTracingSettings& settings,
                                                PostRadiaSettings& view) noexcept;

// 이 방식으로 그리는 view의 간접광이나 반사가 히트를 그 자리에서 비추는가다(8.4.5절, 9.2.2절).
// quality는 view의 설정(PostSettings::radia)이다. 장치와 쿠킹은 보지 않는다.
ROCKS_RENDERER_API bool ShadesIndirectHits(const IndirectLightingResolution& methods,
                                           const RadiaRayTracingSettings& settings,
                                           const PostRadiaSettings& quality) noexcept;

} // namespace rocks::render
