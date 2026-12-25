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
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PostShaderPass.h>

// 거리장 시각화다(Docs/Design/Renderer 37.5d절 RD2c, UE RenderMeshDistanceFieldVisualization).
// view의 카메라에서 거리장을 추적해 맞은 자리를 간단한 조명으로 그리고 장면 색에 덮는다.
namespace rocks::render {

// 추적하는 그림이 화면보다 작은 배율이다(UE GAODownsampleFactor).
inline constexpr int32 DistanceFieldVisualizeDownsample = 2;

// 열린 시각화 셰이더다. 옛 쿠킹이거나 OpenGL이면 열리지 않는다(IsOpen 거짓).
struct DistanceFieldVisualizeShaders {
    PostShaderPass global;
    PostShaderPass mesh;
    PostShaderPass apply;
    SharedConstantSlotMap globalSlots;
    SharedConstantSlotMap meshSlots;
    GraphicsPipelineRequest applyRequest;

    bool IsOpen() const noexcept {
        return apply.map != nullptr;
    }
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
Result<void> OpenDistanceFieldVisualize(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        DistanceFieldVisualizeShaders& out) noexcept;

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct DistanceFieldVisualizeInputs {
    // 둘 가운데 하나만 준다: 객체마다의 거리장이거나 view의 전역 거리장이다.
    const DistanceFieldBinding* mesh = nullptr;
    const GlobalDistanceFieldBinding* global = nullptr;
    // View, Scene, SkyLight가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture skyCube;
    GraphTexture skyIrradiance;
    // RendererSceneColorFormat의 1표본 장면 색이다. RGB만 바꾼다.
    GraphTexture sceneColor;
    IntVec2 viewRectMin{0, 0};
    IntVec2 renderSize{0, 0};
    // 객체 색을 쓰지 않는다(render.distance_fields.visualize_monochrome).
    bool monochrome = false;
};

// 추적 CS와 덮는 PS를 넣는다. 오류: 입력이 비었거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 파이프라인·그래프 오류다.
Result<void> AddDistanceFieldVisualizePasses(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders,
                                             const DistanceFieldVisualizeShaders& opened,
                                             const DistanceFieldVisualizeInputs& inputs) noexcept;

// 추적한 그림을 장면 색에 덮는 입력이다.
struct DistanceFieldVisualizeImage {
    // 덮을 색(pre-exposure가 곱해진 rgb)이고 a는 쓰지 않는다. 크기는 imageSize다.
    GraphTexture image;
    IntVec2 imageSize{0, 0};
    // image가 화면보다 작은 배율이다.
    int32 downsample = 1;
    GraphTexture sceneColor;
    IntVec2 viewRectMin{0, 0};
    IntVec2 renderSize{0, 0};
};

// 덮는 PS만 넣는다(그림을 스스로 추적한 시각화 — RadiaVisualizeGpu.h). 오류는 위와 같다.
Result<void> AddDistanceFieldVisualizeApplyPass(RenderGraph& graph, PipelineCache& cache,
                                                const DistanceFieldVisualizeShaders& opened,
                                                const DistanceFieldVisualizeImage& apply) noexcept;

} // namespace rocks::render
