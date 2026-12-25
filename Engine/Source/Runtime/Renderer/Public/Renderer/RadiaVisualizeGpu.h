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
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/DistanceFieldVisualizeGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceFeedback.h>
#include <Renderer/RadiaSurfaceGpu.h>

// surface cache 시각화다(Docs/Design/Renderer 37.5j절 5, UE LumenVisualize). 픽셀마다 카메라 광선을
// 거리장으로 추적하고, 맞은 자리를 surface cache에서 읽어 장면 색에 덮는다. 간접광이 광선에서 읽는
// 것과 같은 함수를 쓰므로, 여기서 틀린 곳은 간접광도 틀린다. 렌더 lane에서만 부른다.
//
// 사용 예(반투명을 다 합성한 뒤, 후처리 앞):
//   RadiaVisualizeInputs inputs;
//   inputs.mode = view.radiaVisualization;
//   ... // FindBinding으로 얻은 거리장·Radia 자원, 장면 색
//   (void)AddRadiaVisualizePasses(graph, cache, shaders, opened, distanceFieldVisualize, inputs);
namespace rocks::render {

// 열린 추적 CS다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaVisualizeShaders {
    PostShaderPass scene;
    SharedConstantSlotMap sceneSlots;

    bool IsOpen() const noexcept {
        return scene.map != nullptr;
    }
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct RadiaVisualizeInputs {
    // Scene부터다. None과 CardPlacement는 받지 않는다.
    RadiaVisualization mode = RadiaVisualization::Scene;
    RadiaSettings settings;
    // pageObjects가 있는 view의 전역 거리장이어야 한다.
    GlobalDistanceFieldBinding globalField{};
    DistanceFieldBinding meshFields{};
    RadiaSceneBinding scene{};
    RadiaSurfaceBinding surface{};
    RadiaLightingBinding lighting{};
    // 읽은 카드의 자리를 적는 판이다(37.5l절).
    RadiaFeedbackBinding feedback{};
    // 지금 프레임 번호다(SceneGpuFrame::number).
    uint64 frameNumber = 0;
    // View, Scene, SkyLight가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture skyCube;
    // RendererSceneColorFormat의 1표본 장면 색이다. RGB만 바꾼다.
    GraphTexture sceneColor;
    IntVec2 viewRectMin{0, 0};
    IntVec2 renderSize{0, 0};
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaVisualize(Allocator& allocator, ShaderSet& shaders,
                                                   const SharedConstantSlotTable& slots,
                                                   RadiaVisualizeShaders& out) noexcept;

// 추적 CS와 덮는 PS(applyShaders의 것)를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면
// InvalidArgument, 그 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<void>
AddRadiaVisualizePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const RadiaVisualizeShaders& opened,
                        const DistanceFieldVisualizeShaders& applyShaders,
                        const RadiaVisualizeInputs& inputs) noexcept;

} // namespace rocks::render
