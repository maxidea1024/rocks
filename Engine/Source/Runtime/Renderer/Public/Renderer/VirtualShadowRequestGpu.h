#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/VirtualShadowPagesGpu.h>

// 화면의 화소가 읽을 가상 그림자 페이지를 요청하는 pass다(Docs/Design/VirtualShadows 3.4절). 렌더
// lane에서만 부른다.
//
// 사용 예(GBuffer 뒤, 화면마다):
//   auto pages = virtualShadowPages.BeginView(frame, view, screen);
//   VirtualShadowRequestInputs inputs;
//   inputs.pages = pages.Value();
//   ... // View 상수, GBuffer, 광원 데이터, light grid, 그리는 크기
//   auto requested = AddVirtualShadowRequestPass(graph, cache, shaders, opened, inputs);
//   auto finished = virtualShadowPages.FinishView(frame, coarseMarks);
namespace rocks::render {

// 열린 CS와 그 공유 상수의 자리다. 이 장치에 없으면 IsOpen이 거짓이다.
struct VirtualShadowRequestShaders {
    PostShaderPass pass;
    SharedConstantSlotMap slots;

    bool IsOpen() const noexcept {
        return pass.map != nullptr;
    }
};

// 화면 하나의 입력이다(같은 그래프의 자원).
struct VirtualShadowRequestInputs {
    VirtualShadowPageBuffers pages;
    // View가 묶여 있어야 한다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    // 이 화면의 광원 데이터와 light grid다. 가상 그림자를 쓰는 광원의 칸에는
    // ForwardLightVirtualShadowValue가 들어 있다.
    GraphBufferView lightData;
    GraphBufferView lightGrid;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // 물만 그린 깊이다(depth와 크기가 같고, 물이 없는 화소는 0이다). 있으면 장면에 가려지지 않은
    // 물 화소의 페이지도 요청한다. 물이 없는 화면은 null이다.
    GraphTexture waterDepth;
    IntVec2 renderSize{0, 0};
    // 광선 추적 광원(VirtualShadowMapList::SetCoarseOnly)의 페이지도 화소로 요청한다. 광선 장면이
    // 준비되지 않아 화면이 그림자 맵을 읽는 프레임이다(8.5절). 물 화소는 이 값과 상관없이 요청한다.
    bool includeCoarseOnly = false;
};

// 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound, 장치가 받지 않으면
// Unsupported(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenVirtualShadowRequest(Allocator& allocator, ShaderSet& shaders,
                                                         const SharedConstantSlotTable& slots,
                                                         VirtualShadowRequestShaders& out) noexcept;

// 요청 pass를 넣는다. 물의 깊이가 있으면 그 화소로 요청하는 pass를 하나 더 넣는다. BeginView와
// FinishView 사이에 부른다. 오류: 빈 입력이거나 열지 않은 셰이더면 InvalidArgument, 그 밖에는
// 할당·파이프라인·그래프 오류다.
ROCKS_RENDERER_API Result<void>
AddVirtualShadowRequestPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const VirtualShadowRequestShaders& opened,
                            const VirtualShadowRequestInputs& inputs) noexcept;

} // namespace rocks::render
