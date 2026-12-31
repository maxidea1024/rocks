#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 한 view에서 광선으로 그림자를 구하는 광원 수의 상한이다(render.ray_shadows.max_lights의 끝 값).
inline constexpr uint32 RayShadowMaxLights = 16;

// 그림자의 잡음 제거다(7.5.7절 — CVar render.ray_shadows.denoiser.*, UE r.Shadow.Denoiser.*).
struct RayShadowDenoiserSettings {
    // 크기가 있는 광원의 잡음을 없앤다. 거짓이면 추적한 마스크를 그대로 쓴다.
    bool enabled = true;
    // 재구성에서 모으는 표본 수의 상한(1–56)이다.
    uint32 reconstructionSamples = 8;
    // 미리 흐리기를 되풀이하는 수(0–3)다. 되풀이마다 간격이 두 배다.
    uint32 prefilterPasses = 1;
    // 지난 프레임의 신호와 섞는다.
    bool temporal = true;
    // 섞은 뒤 한 번 더 모으는 표본 수의 상한(1–56)이다. 1이면 모으지 않는다.
    uint32 historySamples = 1;
    // 투과하는 빛의 잡음도 없앤다. 거짓이면 추적한 값을 쓴다.
    bool transmission = true;

    bool operator==(const RayShadowDenoiserSettings&) const noexcept = default;
};

inline constexpr uint32 RayShadowMaxFilterSamples = 56;
inline constexpr uint32 RayShadowMaxPrefilterPasses = 3;

// 광선 추적 그림자의 설정이다(Docs/Design/RayScene 7장 — CVar render.ray_shadows.*, UE
// r.RayTracing.Shadows.*). 길이는 모두 cm다.
struct RayShadowSettings {
    // 광원이 프로젝트 설정을 따를 때의 값이다. 광원이 Enabled면 이 값과 상관없이 쓴다.
    bool enabled = false;
    // 광원 종류마다의 스위치다. 거짓이면 광원이 Enabled여도 그림자 맵을 쓴다.
    bool directional = true;
    bool point = true;
    bool spot = true;
    bool rect = true;
    // view마다 광선을 쓰는 광원 수다. 넘은 광원은 그림자 맵을 쓴다.
    uint32 maxLights = 8;
    // 픽셀마다의 광선 수다. 음수면 광원의 값(RenderLightDesc::rayShadowSamples)을 쓴다. 0이면
    // 광선을 쏘지 않아 그 광원은 그림자 맵을 쓴다.
    int32 samples = -1;
    // 시작 점을 표면에서 띄우는 거리다.
    float normalBias = 0.1f;
    // 이 거리까지는 뒷면을 지나친다. 가까운 자기 뒷면에 막히는 것을 피한다.
    float selfIntersectionDistance = 1.0f;
    // Polyte로 그린 표면에서는 그 거리를, 그린 표면과 광선이 닿는 대체 메시가 어긋난 크기에 이
    // 배율을 곱한 만큼까지 늘린다(7.3.1절). 0이면 늘리지 않는다.
    float polyteErrorScale = 2.0f;
    // 그렇게 늘린 거리의 상한이다.
    float polyteErrorMaxDistance = 100.0f;
    // 그 뒤로는 뒷면도 빛을 막는다.
    bool twoSided = true;
    // 처음 맞은 면에서 멈춘다.
    bool acceptFirstHit = true;
    // 방향광에서 Subsurface·Hair의 두께를 잴 때 거꾸로 쏘는 광선의 길이다.
    float subsurfaceDistance = 10000.0f;
    // 카메라에서 이 거리들 사이에서 Subsurface·Hair의 그림자를 투과로 바꿔 간다.
    float subsurfaceFadeStart = 4000.0f;
    float subsurfaceFadeEnd = 5000.0f;
    RayShadowDenoiserSettings denoiser;

    bool operator==(const RayShadowSettings&) const noexcept = default;
};

} // namespace rocks::render
