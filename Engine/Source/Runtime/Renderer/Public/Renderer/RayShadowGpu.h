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
#include <Renderer/RayShadowHistory.h>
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
//   auto targets = AddRayShadowPasses(graph, cache, shaders, opened, inputs);
//   lighting.rayShadowMask = targets.Value().mask;
//   ... targets.Value().signal이 있으면 surface와 함께 export해 다음 프레임에 넘긴다 ...
namespace rocks::render {

struct PolyteViewInputs;
struct PolyteViewOutput;

// 마스크의 형식이다: x는 표면이 받는 빛의 비율, y는 투과하는 빛의 비율이다.
inline constexpr graphics::PixelFormat RayShadowMaskFormat = graphics::PixelFormat::RG16Float;

// 가장 가까운 맞은 거리(cm)의 형식이다(7.5.1절).
inline constexpr graphics::PixelFormat RayShadowDistanceFormat = graphics::PixelFormat::R16Float;
// 잡음 제거의 신호와 표면 텍스처의 형식이다(7.5.2절·7.5.3절).
inline constexpr graphics::PixelFormat RayShadowSignalFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat RayShadowSurfaceFormat = graphics::PixelFormat::RG32Float;

// 그린 표면과 대체 메시가 어긋난 크기(cm)의 형식이다(7.3.1절).
inline constexpr graphics::PixelFormat RayShadowSurfaceErrorFormat =
    graphics::PixelFormat::R16Float;

// 열린 CS 하나와 그 공유 상수의 자리다.
struct RayShadowStage {
    PostShaderPass pass;
    SharedConstantSlotMap slots;
};

// 추적과 잡음 제거(7.5.3절)의 CS다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RayShadowShaders {
    RayShadowStage trace;
    // Polyte를 쿠킹하지 않은 집합이면 닫혀 있다(map이 null).
    RayShadowStage surfaceError;
    RayShadowStage surface;
    RayShadowStage prepare;
    RayShadowStage filter;
    RayShadowStage temporal;
    RayShadowStage resolve;

    bool IsOpen() const noexcept {
        return trace.pass.map != nullptr;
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
    // 이 view의 velocity다. 비어 있으면 카메라의 움직임만 본다.
    GraphTexture velocity;
    // 이 view의 지난 프레임과 그 텍스처 둘을 import한 것이다. 없으면 null이다.
    const RayShadowHistory* history = nullptr;
    GraphTexture historySurface;
    GraphTexture historySignal;
    // 이 view의 Polyte와 그린 결과다. 그리지 않았으면 null이거나 비어 있다.
    const PolyteViewInputs* polyte = nullptr;
    const PolyteViewOutput* polyteDrawn = nullptr;
};

// 그림자 pass의 결과다.
struct RayShadowTargets {
    // 조명이 읽는 마스크(층은 lights의 차례)다.
    GraphTexture mask;
    // 다음 프레임에 넘길 표면과 신호다. 신호의 층은 denoise인 광원의 차례다. 누적하지 않았으면
    // 둘 다 비어 있다.
    GraphTexture surface;
    GraphTexture signal;
};

// 광원 하나의 상수다. layer는 마스크의 층이고, transmits는 광원이 투과를 켰는가다.
ROCKS_RENDERER_API RayShadowTraceConstants MakeRayShadowTraceConstants(
    const RayShadowLight& light, uint32 layer, const RayShadowSettings& settings) noexcept;

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported(out은 그대로다), 그
// 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRayShadow(Allocator& allocator, ShaderSet& shaders,
                                              const SharedConstantSlotTable& slots,
                                              RayShadowShaders& out) noexcept;

// Polyte로 그린 표면이 대체 메시와 어긋난 크기를 구하는 CS를 넣는다. 결과는 renderSize 크기다.
// 구할 것이 없으면(Polyte를 그리지 않은 view, 배율이나 .self_intersection_distance가 0, 뒷면이 막지
// 않는 설정) 아무것도 넣지 않고 null을 준다. 오류: 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddRayShadowSurfaceErrorPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const RayShadowShaders& opened,
                             const RayShadowInputs& inputs) noexcept;

// 광원마다 추적 CS 하나를 넣고, 크기가 있는 광원의 잡음을 없앤다. 마스크는 renderSize 크기이고
// 층은 lights의 수다. 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<RayShadowTargets>
AddRayShadowPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                   const RayShadowShaders& opened, const RayShadowInputs& inputs) noexcept;

// 마스크가 없는 프레임에 묶을 1 × 1 × 1 텍스처다. 조명 셰이더는 폭이 1이면 그림자 맵을 읽는다.
ROCKS_RENDERER_API Result<GraphTexture> CreateRayShadowMaskEmpty(RenderGraph& graph) noexcept;

} // namespace rocks::render
