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
#include <Renderer/SubsurfaceTiles.h>

// 화면 공간 산란 타일 분류 pass의 그래프 쪽이다(Docs/Design/Renderer 32.8.3절 RS9b3a — UE
// ClassifySSSTiles). 엔진 셰이더 SubsurfaceTileMarkCompute(타일당 한 그룹 — 타일 표지)와
// SubsurfaceTileListCompute(한 그룹 — 결정적 목록·개수·간접 dispatch 인자)를 넣는다. RendererGpu가
// 산란 모드가 FullRes·HalfRes인 view에서 조명 pass 뒤에 넣는다. 목록·간접 인자는 setup·분리형
// (SubsurfaceSeparableGpu — RS9b3b)이 읽고, 시험·진단은 결과 버퍼를 export해 읽는다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 한 번):
//   render::SubsurfaceTileShaders shaders;
//   (void)render::OpenSubsurfaceTiles(allocator, engineSet, slots, shaders);
//   auto tiles = render::AddSubsurfaceTilePasses(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 열린 타일 분류 CS 둘(mark·list)과 Burley 갈래의 종류 목록 CS(32.9절 RS9b4)다.
struct SubsurfaceTileShaders {
    static constexpr uint32 Count = 3;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[Count];
    UniquePtr<ShaderResourceMap> resources[Count];
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct SubsurfaceTileInputs {
    // 장면 깊이(reversed-Z)·GBuffer B(shading model)·D(profile 행·opacity)와 profile atlas다.
    GraphTexture depth;
    GraphTexture gbufferB;
    GraphTexture gbufferD;
    GraphTexture subsurfaceProfileAtlas;
    // 장면 extent와 view 사각형(픽셀)이다.
    IntVec2 sceneExtent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // HalfRes인가, passthrough 문턱, SSSScaleX(SubsurfaceScaleX)다.
    bool halfRes = true;
    float subpixelThreshold = 1.0f;
    double sssScaleX = 0.0;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 렌더러의 묶기 실패 수(원자로 더함 — 그래프 실행 동안 살아 있어야 한다)다.
    uint32* bindFailures = nullptr;
};

// 분류 결과다: 산란 viewport·타일 차원과 버퍼 넷(R32Uint — 표지 타일 수 칸, 목록 종류 × 타일 수
// 칸, 개수 SubsurfaceTileKinds 칸, 간접 dispatch 인자 종류 × 3 칸)이다.
struct SubsurfaceTileOutputs {
    SubsurfaceViewport viewport;
    IntVec2 tileDimension;
    GraphBuffer flags;
    GraphBuffer lists;
    GraphBuffer counts;
    GraphBuffer dispatch;
};

// 엔진 집합에서 분류 CS를 연다. 실패: 집합에 SubsurfaceTileMarkCompute가 없음(Deferred를 쿠킹하지
// 않음) NotFound — 로그 없음, 그 밖(list CS 없음·지도 실패)은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSubsurfaceTiles(Allocator& allocator, ShaderSet& shaders,
                                                    const SharedConstantSlotTable& slots,
                                                    SubsurfaceTileShaders& out) noexcept;

// view 하나의 분류 pass 둘을 넣는다. 실패: 셰이더가 열리지 않음·입력 없음 InvalidArgument, 그래프
// 버퍼·파이프라인 오류.
ROCKS_RENDERER_API Result<SubsurfaceTileOutputs>
AddSubsurfaceTilePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const SubsurfaceTileShaders& opened,
                        const SubsurfaceTileInputs& inputs) noexcept;

// Burley 갈래의 종류 목록 pass(SubsurfaceTileTypeListCompute — 32.9.2절)를 넣는다: Burley setup이
// 쓴 타일 종류 OR(typeFlags)로 tiles의 AFIS·SEPARABLE 목록·개수·간접 인자를 채운다. 실패: 셰이더가
// 열리지 않음·입력 없음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void> AddSubsurfaceTileTypeListPass(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SubsurfaceTileShaders& opened, const SubsurfaceTileOutputs& tiles, GraphBuffer typeFlags,
    const SharedConstantBindings* bindings, uint32* bindFailures) noexcept;

} // namespace rocks::render
