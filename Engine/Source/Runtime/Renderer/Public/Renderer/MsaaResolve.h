#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <GraphicsTypes/PixelFormat.h>

// Forward+ MSAA의 표본 수 판정과 resolve CPU 참조다(Docs/Design/Renderer 31장 RS8a). 셰이더
// /Engine/Private/Utility/MsaaResolve.rsf와 같은 식이고 self-test가 GPU 결과를 이것과 대조한다.
//
// - 표본 수: 설정 render.msaa_count(MsaaCountSetting — 1·2·4)를 장치에 맞춰 낮춘다. 쓰는 MSAA
//   형식(장면 색·장면 깊이·velocity·굴절) 모두가 가진 가장 큰 수이고, 표본 빈도 shading
//   (DeviceFeatures::sampleRateShading)이 없으면 1이다(31.2절).
// - 색: 표본마다 c / (1 + luma(c))로 줄인 값의 평균을 c / (1 − luma(c))로 되돌린다(luma는 Rec.601,
//   alpha는 단순 평균 — UE HdrCustomResolveShaders.usf Encode·Decode).
// - 깊이·velocity: reversed-Z 깊이의 최댓값 표본(가장 가까운 표면)이고, 같은 깊이면 번호가 작은
//   표본이다. velocity는 그 표본의 값이다(RenderBase 11.2절 "MSAA resolve").
//
// 사용 예(픽셀 하나):
//   const LinearColor samples[4] = {...};
//   const LinearColor resolved = render::ResolveMsaaColor(samples);
//   const float depths[4] = {...};
//   const render::MsaaVelocity velocities[4] = {...};
//   const render::MsaaDepthVelocity nearest = render::ResolveMsaaDepthVelocity(depths, velocities);
namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

// 렌더러가 받는 MSAA 표본 수의 최댓값이다(render.msaa_count 1·2·4 — 결정 RS8-1).
inline constexpr uint32 RendererMaxMsaaSampleCount = 4;

// 휘도 가중 resolve의 휘도 계수다(Rec.601 — UE HdrCustomResolveShaders.usf, 셰이더와 같다).
inline constexpr float MsaaResolveLumaRed = 0.299f;
inline constexpr float MsaaResolveLumaGreen = 0.587f;
inline constexpr float MsaaResolveLumaBlue = 0.114f;

// 렌더러 MSAA 표본 수(1·2·4)인지다.
constexpr bool IsRendererMsaaSampleCount(uint32 samples) noexcept {
    return samples == 1 || samples == 2 || samples == 4;
}

// view 하나의 MSAA 표본 수다(31.9절 RS8b2): 머티리얼 pass를 그리는 Forward+ 주 view만 렌더러 표본
// 수(rendererSamples — 장치 판정 뒤 1·2·4)이고, Deferred view(UE도 MSAA는 forward만)·capture face
// view(sky·반사 — 1표본 cube)·머티리얼 pass가 없는 view(깊이만)는 1이다.
// 예: RendererViewMsaaSampleCount(4, false, false, true) == 4, (4, true, false, true) == 1.
constexpr uint32 RendererViewMsaaSampleCount(uint32 rendererSamples, bool deferred,
                                             bool captureFace, bool drawsMaterials) noexcept {
    return deferred || captureFace || !drawsMaterials ? 1u : rendererSamples;
}

// 형식 하나가 지원하는 MSAA 표본 수 집합이다(graphics::Device::GetPixelFormatSampleCounts — 비트
// n = 2^n 표본, graphics::SampleCountBit).
struct MsaaFormatSampleCounts {
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    uint32 sampleCounts = 0;
};

// 표본 수 판정 결과다.
struct MsaaSampleCountChoice {
    // 쓸 표본 수다(1·2·4).
    uint32 sampleCount = 1;
    // 요청 수를 받지 못한 첫 형식이다(낮추지 않았거나 표본 빈도 shading 때문에 1이면 Unknown).
    graphics::PixelFormat limitingFormat = graphics::PixelFormat::Unknown;
    // 표본 빈도 shading이 없어 1표본으로 내렸는가다.
    bool sampleRateShadingMissing = false;
};

// 요청 표본 수(1·2·4)를 형식 집합과 표본 빈도 shading으로 판정한다(장치와 무관한 규칙 — 31.2절
// "장치 지원"). 요청이 1이면 1이다. 표본 빈도 shading이 없으면 1이고 sampleRateShadingMissing이다.
// 아니면 요청 수부터 절반씩 내려 formats 모두가 가진 첫 수이고(없으면 1), 요청 수를 받지 못한
// 첫 형식을 limitingFormat에 둔다. 요청이 1·2·4가 아니면 1이다(호출자가 IsRendererMsaaSampleCount로
// 먼저 본다).
ROCKS_RENDERER_API MsaaSampleCountChoice ChooseMsaaSampleCount(
    uint32 requested, Span<const MsaaFormatSampleCounts> formats, bool sampleRateShading) noexcept;

// 장치의 MSAA 표본 수다: 장면 색(RendererSceneColorFormat)·sceneDepthFormat·velocity
// (RendererSceneVelocityFormatOf)·굴절(RendererDistortionFormat) 형식과 장치 표본 빈도 shading으로
// ChooseMsaaSampleCount를 부른다. 요청보다 낮추면 이유(막은 형식 또는 표본 빈도 shading 없음)와
// 함께 Log Warning, 요청이 1·2·4가 아니면 Log Error 뒤 1이다. 렌더러가 장면 깊이 형식을 고른 뒤
// 한 번 부른다.
ROCKS_RENDERER_API uint32 SelectMsaaSampleCount(const graphics::Device& device,
                                                graphics::PixelFormat sceneDepthFormat,
                                                uint32 requested) noexcept;

// 휘도 가중 resolve의 휘도다: r·0.299 + g·0.587 + b·0.114.
constexpr float MsaaResolveLuma(const LinearColor& color) noexcept {
    return color.r * MsaaResolveLumaRed + color.g * MsaaResolveLumaGreen +
           color.b * MsaaResolveLumaBlue;
}

// 색 표본들의 휘도 가중 resolve다(셰이더 MsaaResolveColorPs와 같은 순서: 표본마다
// c · (1 / (luma + 1))에 1/N을 곱해 더하고, 합을 · (1 / (1 − luma(합)))로 되돌린다. alpha는
// 1/N 곱의 합). 장면 색은 음수가 아니라고 본다(음수 휘도 −1 근처는 정의되지 않는다). samples가
// 비었거나 RendererMaxMsaaSampleCount보다 많으면 0이다.
ROCKS_RENDERER_API LinearColor ResolveMsaaColor(Span<const LinearColor> samples) noexcept;

// velocity 표본 하나의 화면 이동(xy)이다(Renderer/RendererGpu.h RendererSceneVelocityFormatOf).
struct MsaaVelocity {
    float x = 0.0f;
    float y = 0.0f;
};

// 깊이·velocity resolve 결과다.
struct MsaaDepthVelocity {
    // 고른 표본 번호다.
    uint32 sample = 0;
    float depth = 0.0f;
    // 고른 표본의 velocity다(velocity를 주지 않았으면 0).
    MsaaVelocity velocity;
};

// 깊이(·velocity) 표본들의 resolve다(셰이더 MsaaResolveDepthPs·MsaaResolveDepthVelocityPs와 같다):
// 깊이가 가장 큰 표본(reversed-Z — 가장 가까운 표면), 같으면 번호가 작은 표본이다. velocities는
// 비었거나 depths와 같은 수다(다르면 velocity 0). depths가 비었거나 RendererMaxMsaaSampleCount보다
// 많으면 결과는 기본값이다.
ROCKS_RENDERER_API MsaaDepthVelocity
ResolveMsaaDepthVelocity(Span<const float> depths, Span<const MsaaVelocity> velocities) noexcept;

// masked coverage 표다(31.10절 RS8c1, UE GetDerivativeCoverageFromMask — 8 bit, 표본 수 8까지).
// 고친 mask가 칸의 경계보다 크면 그 칸의 bit이고, 가장 큰 경계를 넘은 칸이 이긴다. 셰이더
// /Engine/Private/BasePass/MeshPassCommon.rsh의 같은 이름 배열과 같은 값이다.
inline constexpr uint32 MaskedCoverageStepCount = 8;
inline constexpr float MaskedCoverageThresholds[MaskedCoverageStepCount] = {
    0.010f, 0.125f, 0.250f, 0.375f, 0.500f, 0.625f, 0.750f, 0.875f};
inline constexpr uint32 MaskedCoverageBits[MaskedCoverageStepCount] = {0x08, 0x18, 0x19, 0x39,
                                                                       0x3D, 0x7D, 0x7F, 0xFF};
// 1표본 view에서 셰이더가 내는 coverage다(UE DiscardMaterialWithPixelCoverage의 0xF).
inline constexpr uint32 MaskedFullCoverage = 0xF;

// 고친 mask((mask − clip) ÷ (1 − clip))의 8 bit coverage다. 0.010 이하면 0이다.
constexpr uint32 MaskedCoverageFromMask(float adjustedMask) noexcept {
    uint32 coverage = 0;
    for (uint32 step = 0; step < MaskedCoverageStepCount; ++step) {
        if (adjustedMask > MaskedCoverageThresholds[step]) {
            coverage = MaskedCoverageBits[step];
        }
    }

    return coverage;
}

// alpha-to-coverage masked 머티리얼 픽셀 하나에서 실제로 덮이는 표본 bit다(셰이더
// MeshPassMaskedCoverage 결과에 장치가 표본 수 bit (1 << N) − 1을 곱한 것). sampleCount가 2
// 이상이면 표를 쓰고, 1이면 보통 clip(mask − clip < 0이면 버림)이라 0 또는 1이다. clip은 1보다
// 작아야 한다 (머티리얼 clip 범위). sampleCount가 1·2·4가 아니면 0이다. 예: MaskedCoverage(0.5f,
// 0.0f, 4) == 0x9(0x19 & 0xF), MaskedCoverage(0.2f, 0.3333f, 1) == 0.
constexpr uint32 MaskedCoverage(float mask, float clip, uint32 sampleCount) noexcept {
    if (!IsRendererMsaaSampleCount(sampleCount)) {
        return 0;
    }

    if (sampleCount == 1) {
        return mask - clip < 0.0f ? 0u : 1u;
    }

    const uint32 sampleBits = (1u << sampleCount) - 1u;
    return MaskedCoverageFromMask((mask - clip) / (1.0f - clip)) & sampleBits;
}

} // namespace rocks::render
