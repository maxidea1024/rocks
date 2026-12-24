#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>

// 다층 표면 화소 데이터를 GBuffer A–D로 푸는 pass다(Docs/Design/LayeredSurface 8.7절). 다층 저장
// Deferred view의 base pass 바로 뒤에 한 번 그린다. 그 뒤 pass(조명·화면
// AO·SSR·산란·물·decal·반투명 장면 텍스처)는 저장 방식을 몰라도 된다.
//
// 사용 예:
//   render::LayeredGBufferResolveShaders resolve;
//   render::OpenLayeredGBufferResolve(allocator, engineSet, slots, clearCoatBottomNormal,
//                                     irisNormal, resolve);
//   render::LayeredGBufferResolveInputs inputs{&viewBindings, surface, topLayer, a, b, c, d,
//                                              origin,        size};
//   render::AddLayeredGBufferResolvePass(graph, cache, engineSet, resolve, inputs);
namespace rocks::render {

// 연 해독 셰이더다. 두 판(GBuffer D 없음·있음)은 자원이 같다.
struct LayeredGBufferResolveShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntries[2] = {NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[2];
    UniquePtr<ShaderResourceMap> resourceMaps[2];

    bool IsOpen() const noexcept {
        return resourceMaps[0] != nullptr && resourceMaps[1] != nullptr;
    }
};

// view 하나의 입력과 타깃이다. gbufferD는 null일 수 있고, 그러면 GBuffer D 모델이 없는 view다.
struct LayeredGBufferResolveInputs {
    // View 상수를 묶은 값이다(GBuffer C 알파의 부호화가 view에 달렸다 — Renderer 30.6.8절 RS7e3).
    const SharedConstantBindings* bindings = nullptr;
    GraphTexture surface;
    GraphTexture topLayer;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    // view 사각형(픽셀)이다. 밖은 0으로 지운다.
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
};

// 엔진 집합에서 해독 셰이더를 연다. 실패: 집합에 LayeredGBufferResolvePixel이
// 없으면(DeferredLayered를 쿠킹하지 않음) 로그 없이 NotFound, 퍼뮤테이션이나
// FullscreenTriangleVertex가 없거나 자원 지도를 만들 수 없으면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenLayeredGBufferResolve(Allocator& allocator, ShaderSet& shaders,
                          const SharedConstantSlotTable& slots, bool clearCoatBottomNormal,
                          bool irisNormal, LayeredGBufferResolveShaders& out) noexcept;

// 해독 pass를 넣는다. 타깃은 이 pass가 지우고 쓴다. 실패: 열지 않은 셰이더·빈 묶음·빈 텍스처
// InvalidArgument, 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddLayeredGBufferResolvePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const LayeredGBufferResolveShaders& opened,
                             const LayeredGBufferResolveInputs& inputs) noexcept;

} // namespace rocks::render
