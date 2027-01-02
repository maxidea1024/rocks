#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/VirtualShadowReads.h>

// 화소가 읽는 가상 그림자의 페이지를 색으로 보이는 pass다(Docs/Design/VirtualShadows 13.6절). 렌더
// lane에서만 부른다.
//
// 사용 예(가상 그림자를 그린 화면의 후처리):
//   VirtualShadowVisualizeInputs inputs;
//   inputs.mode = view.virtualShadowVisualization;
//   ... 표와 풀, 페이지 기록, View 상수, 광원, 깊이, GBuffer, 크기 ...
//   auto colors = AddVirtualShadowVisualizePass(graph, cache, shaders, opened, inputs);
//   ... colors.Value()로 화면을 덮는다 ...
namespace rocks::render {

// 결과의 형식이다. 화면에 그대로 나가는 부호 값이 들어 있다.
inline constexpr graphics::PixelFormat VirtualShadowVisualizeFormat =
    graphics::PixelFormat::RGBA8Unorm;

// 열린 CS와 그 공유 상수의 자리다.
struct VirtualShadowVisualizeShaders {
    PostShaderPass pass;
    SharedConstantSlotMap slots;

    bool IsOpen() const noexcept {
        return pass.map != nullptr;
    }
};

// 화면 하나의 입력이다. 모두 이 그래프의 것이고, 그 화면의 그림자를 그린 뒤의 상태여야 한다.
struct VirtualShadowVisualizeInputs {
    VirtualShadowVisualization mode = VirtualShadowVisualization::None;
    VirtualShadowReads reads;
    // 페이지 기록(raw)이다.
    GraphBufferView records;
    // View가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    GraphBufferView lightData;
    GraphBufferView lightGrid;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // 결과의 크기다. 그리는 크기와 달라도 된다.
    IntVec2 targetSize{0, 0};
};

// 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound, 장치가 받지 않으면
// Unsupported(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void>
OpenVirtualShadowVisualize(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots,
                           VirtualShadowVisualizeShaders& out) noexcept;

// targetSize 크기의 새 텍스처에 색을 쓴다. 오류: 빈 입력이나 열지 않은 셰이더면 InvalidArgument, 그
// 밖에는 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddVirtualShadowVisualizePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const VirtualShadowVisualizeShaders& opened,
                              const VirtualShadowVisualizeInputs& inputs) noexcept;

} // namespace rocks::render
