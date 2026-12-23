#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/RenderView.h>

// 피사계 심도(DOF) pass를 모두 넣는 함수다(Docs/Design/Renderer 51.5.9절 PP2d — UE
// DiaphragmDOF::AddPasses). 렌더러가 view마다 한 번 부른다. 단계 하나씩은 Renderer/PostDepthOfField
// Gpu·Gather·Scatter·Recombine.h다.
//
// 사용 예:
//   if (render::DepthOfFieldEnabled(view)) {
//       render::DepthOfFieldChainInputs inputs;  // view, 장면 색·깊이·velocity, 노출, 이력
//       auto drawn = render::AddDepthOfFieldPasses(graph, device, cache, set, opened, inputs);
//       sceneColor = drawn.Value().sceneColor;
//       // drawn.Value().history.texture가 null이 아니면 export해 다음 프레임에 준다.
//   }
namespace rocks::render {

// 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldChainInputs {
    // 렌즈·설정·크기·jitter·preExposure를 읽는다.
    const RenderView* view = nullptr;
    // 1표본 장면 색(× preExposure)·깊이(device Z)와 장면 색 텍스처의 크기다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    IntVec2 bufferSize;
    // velocity(null이면 모두 카메라 이동만)와 1 × 1 노출(null이면 1)이다.
    GraphTexture velocity;
    GraphTexture exposure;
    // 현재 → 이전 clip 행렬(RenderViewResult::clipToPrevClip)이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    // 참이면 이력을 쓰지 않는다(카메라 cut).
    bool reset = false;
    DepthOfFieldHistory history;
};

struct DepthOfFieldChainResult {
    // DOF를 얹은 새 장면 색이다. 흐림이 보이지 않을 만큼 작으면 입력 장면 색 그대로다.
    GraphTexture sceneColor;
    // 다음 프레임에 history로 줄 값이다. temporal AA view가 아니거나 pass가 없으면 texture가
    // null이다.
    DepthOfFieldHistory history;
};

// 오류: 열리지 않은 셰이더, null view·장면 색·깊이, DepthOfFieldEnabled가 거짓인 view는
// InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldChainResult>
AddDepthOfFieldPasses(RenderGraph& graph, const graphics::Device& device, PipelineCache& cache,
                      ShaderSet& shaders, const DepthOfFieldShaders& opened,
                      const DepthOfFieldChainInputs& inputs) noexcept;

} // namespace rocks::render
