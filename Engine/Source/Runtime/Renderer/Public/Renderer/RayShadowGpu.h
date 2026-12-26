#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RayShadowSettings.h>
#include <RendererShaders/RaySceneShaderParameters.h>

// 광선 추적 그림자의 pass다(Docs/Design/RayScene 7장). 광원마다 화면 마스크의 층 하나를 쓴다. 렌더
// lane에서만 부른다.
//
// 사용 예(GBuffer 뒤, Deferred 직접광 앞):
//   RayShadowInputs inputs;
//   inputs.scene = *rayScenes.FindBinding(scene, view.id);
//   inputs.lights = view.rayShadows.View();
//   ... // View 상수, GBuffer, 광원 데이터, 그리는 크기
//   auto mask = AddRayShadowPasses(graph, cache, shaders, opened, inputs);
//   lighting.rayShadowMask = mask.Value();
namespace rocks::render {

// 마스크의 형식이다: x는 표면이 받는 빛의 비율, y는 투과하는 빛의 비율이다.
inline constexpr graphics::PixelFormat RayShadowMaskFormat = graphics::PixelFormat::RG16Float;

// 열린 추적 CS다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RayShadowShaders {
    PostShaderPass trace;
    SharedConstantSlotMap traceSlots;

    bool IsOpen() const noexcept {
        return trace.map != nullptr;
    }
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RayShadowInputs {
    RaySceneBinding scene;
    // View가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // D가 없는 view는 1 × 1 텍스처다.
    GraphTexture gbufferD;
    GraphTexture subsurfaceProfileAtlas;
    // lights를 고른 grid의 광원 데이터다.
    GraphBufferView lightData;
    IntVec2 renderSize{0, 0};
    // 배열의 자리가 층 번호다. 비어 있지 않고 RayShadowMaxLights 이하다.
    Span<const RayShadowLight> lights;
    RayShadowSettings settings;
};

// 광원 하나의 상수다. layer는 마스크의 층이고, transmits는 광원이 투과를 켰는가다.
ROCKS_RENDERER_API RayShadowTraceConstants MakeRayShadowTraceConstants(
    const RayShadowLight& light, uint32 layer, const RayShadowSettings& settings) noexcept;

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported(out은 그대로다), 그
// 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRayShadow(Allocator& allocator, ShaderSet& shaders,
                                              const SharedConstantSlotTable& slots,
                                              RayShadowShaders& out) noexcept;

// 광원마다 추적 CS 하나를 넣고 마스크(renderSize 크기, 층은 lights의 수)를 돌려준다. 오류: 입력이
// 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphTexture> AddRayShadowPasses(RenderGraph& graph, PipelineCache& cache,
                                                           ShaderSet& shaders,
                                                           const RayShadowShaders& opened,
                                                           const RayShadowInputs& inputs) noexcept;

// 마스크가 없는 프레임에 묶을 1 × 1 × 1 텍스처다. 조명 셰이더는 폭이 1이면 그림자 맵을 읽는다.
ROCKS_RENDERER_API Result<GraphTexture> CreateRayShadowMaskEmpty(RenderGraph& graph) noexcept;

} // namespace rocks::render
