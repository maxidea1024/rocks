#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DistanceFieldVisualizeGpu.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RaySceneGpu.h>

// 광선 추적 장면의 시각화다(Docs/Design/RayScene 4.6절). 픽셀마다 카메라 광선을 TLAS에 쏘고 맞은
// 자리의 값으로 장면 색을 덮는다. 머티리얼의 표면을 보는 종류(8.3.5절)는 추적과 그리기가 나뉘고, 그
// 사이에 RendererGpu가 히트의 표면을 구한다. 렌더 lane에서만 부른다.
//
// 사용 예(반투명을 다 합성한 뒤, 후처리 앞):
//   RaySceneVisualizeInputs inputs;
//   inputs.mode = view.raySceneVisualization;
//   inputs.scene = *rayScenes.FindBinding(scene, view.id);
//   ... // View 상수, 장면 색, 그리는 사각형
//   (void)AddRaySceneVisualizePasses(graph, cache, shaders, opened, distanceFieldVisualize,
//   inputs);
//   // ShowsRaySurface(inputs.mode)이면 대신
//   auto hits = AddRayHitTraceViewPass(graph, cache, shaders, opened, inputs);
//   ... // 히트에서 표면을 구한다
//   (void)AddRaySurfaceVisualizePasses(graph, cache, shaders, opened, distanceFieldVisualize,
//   inputs, hits.Value(), surfaces);
namespace rocks::render {

// 열린 CS들이다. 엔진 집합에 없거나 장치가 받지 않으면 IsOpen이 거짓이다.
struct RaySceneVisualizeShaders {
    PostShaderPass trace;
    SharedConstantSlotMap traceSlots;
    // 히트의 표면을 보는 종류가 쓰는 추적과 그리기다.
    PostShaderPass hitTrace;
    SharedConstantSlotMap hitTraceSlots;
    PostShaderPass surface;
    SharedConstantSlotMap surfaceSlots;

    bool IsOpen() const noexcept {
        return trace.map != nullptr;
    }
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RaySceneVisualizeInputs {
    // None은 받지 않는다.
    RaySceneVisualization mode = RaySceneVisualization::Normals;
    RaySceneBinding scene;
    // View가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    // RendererSceneColorFormat의 1표본 장면 색이다. RGB만 바꾼다.
    GraphTexture sceneColor;
    IntVec2 viewRectMin{0, 0};
    IntVec2 renderSize{0, 0};
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported(out은 그대로다), 그
// 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRaySceneVisualize(Allocator& allocator, ShaderSet& shaders,
                                                      const SharedConstantSlotTable& slots,
                                                      RaySceneVisualizeShaders& out) noexcept;

// 추적 CS와 덮는 PS(applyShaders의 것)를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면
// InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<void>
AddRaySceneVisualizePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const RaySceneVisualizeShaders& opened,
                           const DistanceFieldVisualizeShaders& applyShaders,
                           const RaySceneVisualizeInputs& inputs) noexcept;

// 픽셀마다(왼쪽 위에서 행 순서로) 카메라 광선의 히트 기록 하나를 쓴다. 돌려주는 값은 raw 읽기
// view다. 오류는 위와 같다.
ROCKS_RENDERER_API Result<GraphBufferView>
AddRayHitTraceViewPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const RaySceneVisualizeShaders& opened,
                       const RaySceneVisualizeInputs& inputs) noexcept;

// 그 히트에서 구한 표면(RayTracing/RaySurface.rsh)을 그린다. 오류는 위와 같다.
ROCKS_RENDERER_API Result<void> AddRaySurfaceVisualizePasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const RaySceneVisualizeShaders& opened, const DistanceFieldVisualizeShaders& applyShaders,
    const RaySceneVisualizeInputs& inputs, GraphBufferView hits, GraphBufferView surfaces) noexcept;

} // namespace rocks::render
