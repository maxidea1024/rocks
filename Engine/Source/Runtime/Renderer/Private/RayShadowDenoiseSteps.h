#pragma once

#include <Base/Types.h>
#include <Renderer/RayShadowHistory.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RayShadowSettings.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <Shared/RaySceneLayout.h>

// 그림자의 잡음 제거에서 dispatch마다의 값이다(Docs/Design/RayScene 7.5.3절).
namespace rocks::render {

// 이웃을 모으는 dispatch 하나다.
struct RayShadowFilterStep {
    uint32 flags = 0;
    // 무늬의 간격(픽셀)이다.
    float spread = 1.0f;
    // 표본 수의 상한이다. 원 무늬는 표본 수가 정해져 있어 읽지 않는다.
    uint32 samples = 1;

    bool operator==(const RayShadowFilterStep&) const noexcept = default;
};

// 미리 흐리기의 첫 간격(픽셀)이다(UE KernelSpreadFactor).
inline constexpr float RayShadowPrefilterSpread = 8.0f;

constexpr RayShadowFilterStep
RayShadowReconstructionStep(const RayShadowDenoiserSettings& settings) noexcept {
    return RayShadowFilterStep{0, 1.0f, settings.reconstructionSamples};
}

// pass는 0부터 prefilterPasses − 1까지다.
constexpr RayShadowFilterStep RayShadowPrefilterStep(uint32 pass) noexcept {
    return RayShadowFilterStep{RayShadowFilterCircle,
                               RayShadowPrefilterSpread * static_cast<float>(1u << pass), 1};
}

constexpr RayShadowFilterStep
RayShadowHistoryStep(const RayShadowDenoiserSettings& settings) noexcept {
    return RayShadowFilterStep{RayShadowFilterHistory, 1.0f, settings.historySamples};
}

// previousLayer는 지난 신호의 층이고, 없으면 NoRayShadowHistoryLayer다.
constexpr uint32 RayShadowTemporalFlags(uint32 previousLayer, bool hasVelocity) noexcept {
    uint32 flags = hasVelocity ? RayShadowTemporalVelocity : 0u;
    if (previousLayer != NoRayShadowHistoryLayer) {
        flags |= RayShadowTemporalHistory | (previousLayer << RayShadowPreviousLayerShift);
    }

    return flags;
}

constexpr uint32 RayShadowResolveFlags(const RayShadowLight& light,
                                       const RayShadowDenoiserSettings& settings) noexcept {
    if (!light.denoise) {
        return 0;
    }

    return RayShadowResolveSignal | (settings.transmission ? RayShadowResolveTransmission : 0u);
}

// 층의 뜻은 단계마다 다르다(RayShadowDenoiseConstants의 주석).
constexpr RayShadowDenoiseConstants
MakeRayShadowDenoiseConstants(const RayShadowLight& light, uint32 inputLayer, uint32 outputLayer,
                              const RayShadowFilterStep& step) noexcept {
    RayShadowDenoiseConstants constants{};
    constants.rayShadowDenoiseControl =
        shader::ShaderUint4{light.lightIndex, inputLayer, outputLayer, step.flags};
    constants.rayShadowDenoiseKernel = shader::ShaderFloat4{
        step.spread, static_cast<float>(step.samples), light.sourceScale, 0.0f};
    return constants;
}

} // namespace rocks::render
