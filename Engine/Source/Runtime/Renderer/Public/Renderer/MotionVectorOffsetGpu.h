#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>

// 머티리얼 motion vector offset을 장면 velocity에 합치는 pass다(Docs/Design/Renderer 54.7절 TS5b).
// 그 머티리얼을 그린 pass가 velocity와 offset 텍스처를 썼고, 이 pass가 새 velocity 텍스처를 만든다.
//
// 사용 예(RendererGpu):
//   render::MotionVectorOffsetInputs inputs;
//   inputs.depth = depth;
//   inputs.velocity = velocity;
//   inputs.offset = offset;
//   auto merged = render::AddMotionVectorOffsetPass(graph, cache, opened, inputs);
namespace rocks::render {

// offset 텍스처의 형식이다. 쓰지 않은 화소는 RendererVelocityNotWrittenMarker로 지운 값이 남는다.
inline constexpr graphics::PixelFormat MotionVectorOffsetFormat = graphics::PixelFormat::RG16Float;

// 열린 셰이더와 텍스처 slot이다.
struct MotionVectorOffsetShaders {
    GraphicsPipelineRequest request;
    uint32 depthSlot = 0;
    uint32 velocitySlot = 0;
    uint32 offsetSlot = 0;
    bool opened = false;
};

// 같은 크기의 1표본 텍스처 셋과 만들 velocity의 모양이다.
struct MotionVectorOffsetInputs {
    GraphTexture depth{};
    GraphTexture velocity{};
    GraphTexture offset{};
    // 텍스처 크기와 view 사각형이다.
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 새 velocity의 형식과 용도(RenderTarget 포함)다.
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    graphics::TextureUsage usage = graphics::TextureUsage::RenderTarget;
    // 현재 clip → 이전 clip이다(RenderViewResult::clipToPrevClip).
    Mat4d clipToPrevClip = Mat4d::Identity();
};

// 엔진 집합에서 셰이더를 연다. 실패: MotionVectorOffsetPixel이 없음(엔진 셰이더 쿠킹이 오래됨)
// NotFound, slot 이름이 없음 그 오류 — Log Error를 남긴다.
ROCKS_RENDERER_API Result<void> OpenMotionVectorOffset(ShaderSet& shaders,
                                                       MotionVectorOffsetShaders& out) noexcept;

// 합치는 pass를 넣고 새 velocity 텍스처를 돌려준다. view 사각형 밖은 쓰지 않음 표지다. 실패: 열지
// 않은 셰이더·null 입력·빈 크기·형식 Unknown InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddMotionVectorOffsetPass(RenderGraph& graph, PipelineCache& cache,
                          const MotionVectorOffsetShaders& opened,
                          const MotionVectorOffsetInputs& inputs) noexcept;

} // namespace rocks::render
