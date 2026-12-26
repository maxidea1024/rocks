#pragma once

namespace rocks::render {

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

    bool operator==(const RadiaRayTracingSettings&) const noexcept = default;
};

} // namespace rocks::render
