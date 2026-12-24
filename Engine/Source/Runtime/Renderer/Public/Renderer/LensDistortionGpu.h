#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/PostShaderPass.h>
#include <RendererShaders/LensShaderTypes.h>

// 렌즈 왜곡 pass다(Docs/Design/Renderer 51.7.5절 PP4c). view마다 왜곡 LUT를 한 번 만들고,
// 편집·디버그 요소까지 다 그린 화면을 그 LUT로 옮겨 표시 대상에 쓴다. picking이 읽는 hit proxy도
// 같은 LUT로 옮긴다.
//
// 사용 예(렌더러):
//   const auto plan = render::MakeLensDistortionPlan(view);
//   auto lut = render::AddLensDistortionLutPass(graph, cache, set, opened, plan);
//   render::LensDistortionInputs inputs;
//   inputs.sceneColor = drawn;             // 표시 형식, 출력 사각형이 같은 좌표
//   inputs.lut = lut.Value();
//   inputs.lutSize = plan.lutSize;
//   inputs.outputTexture = display;
//   inputs.outputSize = view.outputSize;
//   render::AddLensDistortionPass(graph, cache, set, opened, inputs);
namespace rocks::render {

inline constexpr graphics::PixelFormat LensDistortionLutFormat = graphics::PixelFormat::RGBA32Float;

// 열린 렌즈 왜곡 셰이더다.
struct LensDistortionShaders {
    PostShaderPass lut;
    PostShaderPass hitProxy;
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;

    bool IsOpen() const noexcept {
        return pixel.IsOpen();
    }
};

// 셰이더 집합에서 렌즈 왜곡 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenLensDistortion(Allocator& allocator, ShaderSet& shaders,
                                                   const SharedConstantSlotTable& slots,
                                                   LensDistortionShaders& out) noexcept;

// 왜곡 LUT(plan.lutSize LensDistortionLutFormat)를 만든다. plan이 enabled가 아니거나 셰이더가
// 열리지 않았으면 InvalidArgument다.
ROCKS_RENDERER_API Result<GraphTexture>
AddLensDistortionLutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const LensDistortionShaders& opened,
                         const LensDistortionPlan& plan) noexcept;

struct LensDistortionInputs {
    // 다 그린 화면(outputFormat)이다. 출력 사각형이 표시 대상과 같은 좌표에 있다.
    GraphTexture sceneColor;
    GraphTexture lut;
    IntVec2 lutSize;
    // 표시 대상(스왑체인 또는 텍스처 하나)과 지우는가·지울 색이다.
    graphics::SwapChainHandle swapChain;
    GraphTexture outputTexture;
    graphics::PixelFormat outputFormat = RendererDisplayFormat;
    bool clearOutput = false;
    graphics::ClearColor clear;
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // 필터다(PostSettings::upscaleMethod).
    UpscaleMethod method = UpscaleMethod::CatmullRom;
    // 화면 밖에서 온 검정 픽셀의 알파다.
    float outsideAlpha = 1.0f;
};

// 화면을 왜곡해 표시 대상의 출력 사각형에 쓴다. 오류: 입력 계약 위반 InvalidArgument,
// 파이프라인·그래프 실패.
ROCKS_RENDERER_API Result<void> AddLensDistortionPass(RenderGraph& graph, PipelineCache& cache,
                                                      ShaderSet& shaders,
                                                      const LensDistortionShaders& opened,
                                                      const LensDistortionInputs& inputs) noexcept;

// 왜곡한 hit proxy id·섹션(RGBA8Unorm)과 깊이(R32Float)다. 크기는 입력과 같다.
struct DistortedHitProxies {
    GraphTexture ids;
    GraphTexture sections;
    GraphTexture depth;
};

ROCKS_RENDERER_API Result<DistortedHitProxies>
AddHitProxyDistortPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const LensDistortionShaders& opened, GraphTexture ids, GraphTexture sections,
                       GraphTexture depth, IntVec2 size, GraphTexture lut,
                       IntVec2 lutSize) noexcept;

} // namespace rocks::render
