#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SubsurfaceSeparableGpu.h>
#include <Renderer/SubsurfaceTilesGpu.h>

// 화면 공간 산란 Burley AFIS 갈래의 그래프 쪽이다(Docs/Design/Renderer 32.9절 RS9b4 — UE
// AddSubsurfaceViewPass의 강제 분리형이 아닌 갈래). pass 순서는 UE와 같다: profile id cache 지우기
// → Burley setup(main·passthrough — SubsurfaceSeparableGpu) → 종류 목록(SubsurfaceTilesGpu) → Setup
// mip → Burley PassOne(AFIS, Setup → SubpassOne) → 분리형 가로·세로(SEPARABLE, Burley 픽셀 건너뜀)
// → Burley PassTwo(AFIS, SubpassOne → SubpassTwo·새 품질 history). RendererGpu가 강제 분리형이 아닌
// view(RenderView::subsurfaceForceSeparable 거짓)에서 타일 분류 뒤에 넣는다. 재합성이 SubpassTwo를
// 읽는다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 한 번):
//   render::SubsurfaceBurleyShaders burley;
//   (void)render::OpenSubsurfaceBurley(allocator, engineSet, slots, burley);
//   auto scattered = render::AddSubsurfaceBurleyPasses(graph, cache, engineSet, tileShaders,
//                                                      separableShaders, burley, inputs);
namespace rocks::render {

// 열린 Burley CS 넷(cache 지우기·mip·PassOne·PassTwo)이다.
struct SubsurfaceBurleyShaders {
    static constexpr uint32 Count = 4;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                             NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[Count];
    UniquePtr<ShaderResourceMap> resources[Count];
};

// view 하나의 입력이다: 분리형 입력(장면 색·깊이·GBuffer B·D·atlas·타일 분류·extent·설정) 위에
// GBuffer A(bilateral 법선)와 Burley 설정이다.
struct SubsurfaceBurleyPassInputs {
    SubsurfaceSeparableInputs separable;
    GraphTexture gbufferA;
    // 표본 수 고정값(0이면 history), mip을 쓰는 최소 AFIS 타일 수, profile id cache, bilateral 법선
    // 가중이다(32.9.2절 설정).
    uint32 numSamplesOverride = 0;
    uint32 minMipsTileCount = 0;
    bool profileIdCache = true;
    bool bilateralNormal = true;
    // control variate의 jitter(산란 UV — UE BufferUVJitter, TAA가 아니면 0)다.
    Vec2 jitterUv;
    // 재투영(32.9.5절 RS9b4b): 직전 품질 history(산란 extent와 같을 때만 — null이면 없음, 1×1
    // 검정을 묶는다), 장면 velocity(null이면 카메라 이동만), 현재 jitter 없는 clip → 이전 clip(UE
    // View.ClipToPrevClip — historyReset이면 항등)이다. 깊이는 separable.depth다.
    GraphTexture history;
    GraphTexture velocity;
    Mat4d clipToPrevClip = Mat4d::Identity();
};

// 결과다: Setup(mip 사슬)·SubpassOne·SubpassTwo·타일 종류 OR(SubsurfaceSeparableOutputs), profile
// id cache(R32Uint — cache 끔이면 1×1), 새 품질 history(산란 extent RGBA16Float — AFIS 밖 0), Setup
// mip 수다.
struct SubsurfaceBurleyOutputs {
    SubsurfaceSeparableOutputs scattered;
    GraphTexture profileIds;
    GraphTexture history;
    uint32 setupMipCount = 1;
};

// 엔진 집합에서 Burley CS 넷을 연다. 실패: 집합에 SubsurfaceBurleyProfileIdClearCompute가
// 없음(Deferred를 쿠킹하지 않음) NotFound — 로그 없음, 그 밖은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSubsurfaceBurley(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     SubsurfaceBurleyShaders& out) noexcept;

// view 하나의 Burley 갈래 pass를 넣는다. 실패: 셰이더가 열리지 않음·입력 없음 InvalidArgument,
// 그래프 자원·파이프라인 오류.
ROCKS_RENDERER_API Result<SubsurfaceBurleyOutputs> AddSubsurfaceBurleyPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SubsurfaceTileShaders& tileShaders, const SubsurfaceSeparableShaders& separableShaders,
    const SubsurfaceBurleyShaders& opened, const SubsurfaceBurleyPassInputs& inputs) noexcept;

} // namespace rocks::render
