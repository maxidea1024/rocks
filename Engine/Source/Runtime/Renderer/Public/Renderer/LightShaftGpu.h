#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Core/Math/Matrix4.h>
#include <Renderer/LightShaft.h>
#include <Renderer/Upscaler.h>

// 광선 축 pass의 그래프 쪽이다(Docs/Design/Renderer 40.5g절 LS1b — UE LightShaftRendering.cpp).
// 엔진 셰이더 FullscreenTriangleVertex·LightShaft*Pixel로 다운샘플(view 크기 ÷ 배율, RGBA16Float) →
// 미리 흐림(bloom만) → 방사 흐림(pass 수만큼) → 가림 마무리(가림) 또는 장면 색 가산(bloom)을
// 그린다. 식은 CPU 참조 Renderer/LightShaft.h와 같다.
//
// 사용 예(view·광원 하나):
//   render::LightShaftInputs inputs;
//   inputs.parameters = ComputeLightShaftParameters(view, sun, settings.downsampleFactor);
//   inputs.blurPasses = settings.blurPasses;   // 그 밖의 칸도 채운다
//   auto occlusion = render::AddLightShaftOcclusionPasses(graph, cache, engineSet, shaders,
//   inputs);
namespace rocks::render {

// 열린 광선 축 셰이더다.
struct LightShaftShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader downsampleOcclusion;
    FullscreenPixelShader downsampleBloom;
    FullscreenPixelShader prefilter;
    FullscreenPixelShader blur;
    FullscreenPixelShader finishOcclusion;
    FullscreenPixelShader apply;

    bool IsOpen() const noexcept {
        return apply.IsOpen();
    }
};

// 광선 축 결과 텍스처의 짝 샘플러다(bilinear, clamp — UE GlobalBilinearClampedSampler). 안개 pass가
// 가림을 읽을 때도 쓴다.
ROCKS_RENDERER_API graphics::SamplerDesc LightShaftSampler() noexcept;

// view·광원 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct LightShaftInputs {
    // CPU 셰이더 값이다(visible이어야 한다).
    LightShaftParameters parameters;
    // 흐림 pass 수와 첫 pass 거리다(render.light_shaft.*).
    uint32 blurPasses = LightShaftDefaultBlurPasses;
    float firstPassDistance = LightShaftDefaultFirstPassDistance;
    // 1표본 장면 깊이(reversed-Z)다. bloom은 1표본 장면 색도 읽고 그 색에 더한다.
    GraphTexture sceneDepth;
    GraphTexture sceneColor;
    // bloom을 더할 색(RGBA16Float, sceneColor와 같은 사각형)이다. null이면 sceneColor에 더한다.
    // 업스케일러가 합성할 별도 반투명이 있으면 그 색을 준다(54.3절 — alpha는 그대로 둔다).
    GraphTexture bloomTarget{};
    // 장면 view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 광선 축 TAA(40.5h절 LS1c — temporal이 null이면 끈다): 열린 TAA CS(PostChainShaders
    // temporalLightShaft), 이전 결과(없으면 null — 섞기 1)와 그 크기, 현재 jitter 없는 clip → 이전
    // clip, jitter(다운샘플 texel)다. TAA 결과(다음 프레임 history)는 temporalResult에 돌려준다.
    const TemporalUpscalerShaders* temporal = nullptr;
    GraphTexture history;
    IntVec2 historySize;
    Mat4d clipToPrevClip = Mat4d::Identity();
    Vec2d jitter;
    GraphTexture* temporalResult = nullptr;
};

// 엔진 집합에서 광선 축 셰이더를 연다. 실패: 타입·FullscreenTriangleVertex가 집합에 없음(엔진
// 셰이더 쿠킹이 오래됨), 지도를 만들 수 없음 — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenLightShafts(Allocator& allocator, ShaderSet& shaders,
                                                const SharedConstantSlotTable& slots,
                                                LightShaftShaders& out) noexcept;

// 가림이 없을 때 안개 pass가 읽는 1×1 흰색(RGBA16Float)이다(UE GetWhiteDummy).
ROCKS_RENDERER_API Result<GraphTexture> CreateLightShaftWhite(RenderGraph& graph) noexcept;

// 가림 pass(다운샘플 → 흐림 → 마무리)를 넣고 가림 텍스처(다운샘플 크기, x가 가림)를 돌려준다.
// 실패: 셰이더가 열리지 않음·입력 없음·광원이 보이지 않음(InvalidArgument), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddLightShaftOcclusionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const LightShaftShaders& opened,
                             const LightShaftInputs& inputs) noexcept;

// bloom pass(다운샘플 → 미리 흐림 둘 → 방사 흐림 → 장면 색 가산)를 넣는다. 실패는 가림 pass와 같다.
ROCKS_RENDERER_API Result<void> AddLightShaftBloomPasses(RenderGraph& graph, PipelineCache& cache,
                                                         ShaderSet& shaders,
                                                         const LightShaftShaders& opened,
                                                         const LightShaftInputs& inputs) noexcept;

} // namespace rocks::render
