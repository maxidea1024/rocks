#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderToonProfileDesc.h>

// Toon 셰이딩의 CPU 참조 값이다(Docs/Design/ToonShading 6절 — 셰이더 Shading/ToonShading.rsh와 같은
// 식을 double로). 직접광 전체는 ForwardLightingReference가 이 값을 써서 구한다.
namespace sandbox {

// 표면 한 점에서 읽은 profile 값이다.
struct ReferenceToonSurface {
    // profile의 ramp 표본(RenderToonRampSamples개)과 atlas 폭이다. 셰이더는 atlas texel 둘을 섞어
    // 읽으므로 CPU도 그 texel 자리의 표본만 쓴다.
    rocks::Span<const rocks::render::RenderToonRampSample> ramp;
    rocks::uint32 resolution = 64;
    bool includeShadow = false;
    // 참이면 광원마다 확산 ramp를 곱하지 않고 무게만 낸다(6.2절).
    bool unifiedDiffuse = false;
    // 빗금 texture의 네 채널(R G B A)과 세기다.
    double hatching[4] = {1.0, 1.0, 1.0, 1.0};
    double hatchingStrength = 0.0;
};

// 가로 0–1 자리의 ramp 값이다(밖이면 자른다). 표본이 없으면 0이다.
rocks::render::RenderToonRampSample
ReferenceToonRamp(rocks::Span<const rocks::render::RenderToonRampSample> ramp,
                  rocks::uint32 resolution, double position) noexcept;

// 그림자 투과율을 빗금으로 바꾼 값이다. 빗금 세기가 0이면 그대로다.
double ReferenceToonTransmittance(const ReferenceToonSurface& toon, double transmittance) noexcept;

// 확산 합치기의 ramp 색이다. accumulated는 광원 무게의 합과 무게 × ramp 자리의 합이다.
rocks::Vec3d ReferenceToonUnifiedRamp(const ReferenceToonSurface& toon,
                                      const rocks::Vec2d& accumulated) noexcept;

// 간접 반사를 계단으로 나눈 색이다(6.3절).
rocks::Vec3d ReferenceToonQuantize(rocks::Span<const rocks::render::RenderToonRampSample> ramp,
                                   rocks::uint32 resolution, double repetition,
                                   const rocks::Vec3d& color) noexcept;

} // namespace sandbox
