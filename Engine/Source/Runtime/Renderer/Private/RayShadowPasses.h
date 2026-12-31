#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RayShadowGpu.h>

#include "PostPassHelpers.h"

// 광선 추적 그림자의 추적 pass(RayShadowGpu.cpp)와 잡음 제거 pass(RayShadowDenoiseGpu.cpp)가 함께
// 쓴다.
namespace rocks::render {

// 엔진 셰이더의 버퍼 이름과 그 CS가 쓰는 텍스처의 이름이다. 셰이더가 읽지 않는 이름은 무시된다.
// secondOutput은 없으면 null이다.
graphics::PipelineBindingNames RayShadowStageNames(const char* output,
                                                   const char* secondOutput = nullptr) noexcept;

// RayShadowSurfaceErrorCompute의 자원 이름이다.
graphics::PipelineBindingNames RayShadowSurfaceErrorNames() noexcept;

// CS가 쓰는 텍스처 배열과 배열 전체의 쓰기 view다.
Result<post_pass::PassTarget> CreateRayShadowLayers(RenderGraph& graph, IntVec2 size, uint32 layers,
                                                    graphics::PixelFormat format,
                                                    const char* name) noexcept;

// 추적한 마스크에서 크기가 있는 광원의 잡음을 없앤다(Docs/Design/RayScene 7.5절). traced는 추적한
// 마스크, distance는 맞은 거리다(층은 inputs.lights의 차례). 대상 광원이 없거나 설정이 껐으면
// 아무것도 넣지 않고 traced를 그대로 돌려준다. 오류: 할당·파이프라인·그래프 오류다.
Result<RayShadowTargets>
AddRayShadowDenoisePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const RayShadowShaders& opened, const RayShadowInputs& inputs,
                          GraphTexture traced, GraphTexture distance) noexcept;

} // namespace rocks::render
