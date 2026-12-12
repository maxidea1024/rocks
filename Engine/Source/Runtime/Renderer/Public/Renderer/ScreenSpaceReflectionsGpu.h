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
#include <Renderer/ScreenSpaceReflections.h>
#include <Renderer/ScreenSpaceReflectionsTemporal.h>

// screen-space 반사 pass다(Docs/Design/Renderer 34.2절 RS10b — UE RenderScreenSpaceReflections).
// Deferred view의 직접 조명 pass 뒤, 반사 합성 pass(Renderer.ReflectionEnvironment) 앞에서 장면
// 버퍼 크기 RGBA16Float(0으로 지움)에 장면 사각형만 그리고, 반사 합성 pass가 읽는다(UE와 같은
// 순서 — 추적 색은 이전 프레임 TAA history다).
//
// 사용 예:
//   render::ScreenSpaceReflectionShaders shaders;
//   (void)render::OpenScreenSpaceReflections(allocator, set, slots, shaders);
//   auto ssr = render::AddScreenSpaceReflectionsPass(graph, cache, set, shaders, inputs);
namespace rocks::render {

// 품질 퍼뮤테이션 넷(Low–Epic 순)의 PS와 공통 VS·지도다.
struct ScreenSpaceReflectionShaders {
    static constexpr uint32 QualityCount = 4;

    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntries[QualityCount] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                                         NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[QualityCount];
    UniquePtr<ShaderResourceMap> resourceMaps[QualityCount];
};

struct ScreenSpaceReflectionInputs {
    ScreenSpaceReflectionSetup setup;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    GraphTexture hzb;
    // velocity(없으면 1×1 표지 텍스처 — setup.velocityMissing)와 추적 색이다.
    GraphTexture velocity;
    GraphTexture sceneColor;
    IntVec2 bufferSize;
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 PS 넷과 VS를 연다. Deferred를 쿠킹하지 않은 집합은 NotFound(로그 없음), 일부만
// 있으면 Error와 Unsupported다.
ROCKS_RENDERER_API Result<void>
OpenScreenSpaceReflections(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots,
                           ScreenSpaceReflectionShaders& out) noexcept;

// SSR pass를 기록하고 결과 텍스처(bufferSize RGBA16Float)를 돌려준다. setup.quality가 Off면
// InvalidArgument다.
ROCKS_RENDERER_API Result<GraphTexture>
AddScreenSpaceReflectionsPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const ScreenSpaceReflectionShaders& opened,
                              const ScreenSpaceReflectionInputs& inputs) noexcept;

// SSR이 없는 view의 1×1 0 텍스처다(반사 합성 PS 자리 — a 0이면 capture·sky만).
ROCKS_RENDERER_API Result<GraphTexture>
CreateScreenSpaceReflectionsEmptyTexture(RenderGraph& graph) noexcept;

// SSR 시간 필터 PS와 VS·지도다(34.2절 RS10c).
struct ScreenSpaceReflectionTemporalShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;
};

struct ScreenSpaceReflectionTemporalInputs {
    ScreenSpaceReflectionTemporalSetup setup;
    GraphTexture depth;
    // velocity(없으면 setup 표지 — 자리는 reflections)·이번 프레임 SSR·이전 출력(cut이면 자리는
    // reflections)·직전 노출(없으면 표지 — 자리는 reflections)이다.
    GraphTexture velocity;
    GraphTexture reflections;
    GraphTexture history;
    GraphTexture exposure;
    IntVec2 bufferSize;
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 SSR 시간 필터 PS와 VS를 연다. Deferred를 쿠킹하지 않은 집합은 NotFound(로그 없음),
// 지도 실패는 Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenScreenSpaceReflectionsTemporal(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   ScreenSpaceReflectionTemporalShaders& out) noexcept;

// SSR 시간 필터 pass를 기록하고 결과 텍스처(bufferSize RGBA16Float, view 사각형 밖 0 — 반사 합성
// 입력이자 다음 프레임 history)를 돌려준다. 빈 입력·열지 않은 셰이더는 InvalidArgument다.
ROCKS_RENDERER_API Result<GraphTexture>
AddScreenSpaceReflectionsTemporalPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const ScreenSpaceReflectionTemporalShaders& opened,
                                      const ScreenSpaceReflectionTemporalInputs& inputs) noexcept;

} // namespace rocks::render
