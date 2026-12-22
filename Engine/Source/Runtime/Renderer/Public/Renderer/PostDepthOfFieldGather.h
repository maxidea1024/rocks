#pragma once

#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGpu.h>

// 피사계 심도(DOF)의 흐린 층을 모으는 pass다(Docs/Design/Renderer 51.5.7절 PP2b — UE DiaphragmDOF의
// bokeh LUT·gather·postfilter). 입력 준비(Renderer/PostDepthOfFieldGpu.h) 뒤에 넣는다. 조리개 모양
// LUT → 전경·구멍 메움·약한 흐림·배경 gather → 전경·배경 잡음 지우기 순서다.
//
// 사용 예:
//   auto luts = render::AddDepthOfFieldBokehLutPasses(graph, cache, set, opened, plan, bokeh);
//   render::DepthOfFieldGatherInputs inputs;  // plan, bokeh, 입력 밉, 넓힌 타일, luts
//   auto layers = render::AddDepthOfFieldGatherPasses(graph, cache, set, opened, inputs);
namespace rocks::render {

// 조리개 모양 LUT(32 × 32 RGBA16Float)다. 조리개가 원이거나 계획이 쓰지 않는 것은 null이다.
struct DepthOfFieldBokehLuts {
    // 방향 → CoC 반경 1이 닿는 거리(r)다. 약한 흐림 gather와 밝은 점 흩뿌리기가 읽는다.
    GraphTexture edgeFactor;
    // 전체 해상도 픽셀 offset → 그 자리에 닿는 데 드는 CoC 반경(r)이다. recombine이 읽는다.
    GraphTexture pixelToCoc;
    // 정사각 고리의 자리 → 표본 위치(rg)다. 전경·배경 gather가 읽는다.
    GraphTexture gatherOffset;
};

// 모은 층 하나다(계획의 gatherSize 크기). 알파 view가 아니면 alpha는 null이고 층 알파가 color의
// 알파다. 알파 view면 color는 rgba이고 alpha가 층 알파다.
struct DepthOfFieldLayer {
    GraphTexture color;
    GraphTexture alpha;
};

// 모은 층들이다. 계획이 만들지 않는 층은 null이다.
struct DepthOfFieldGatherLayers {
    // 색에 층 알파(덮은 정도)가 곱해져 있다.
    DepthOfFieldLayer foreground;
    // 전경에 가려진 자리의 색 × (1 − 투과)와 투과다. 모을 것이 없으면 (0, 1)이다.
    DepthOfFieldLayer holeFilling;
    // 전체 해상도 약한 흐림이 기댈 색과 불투명도다. 알파 view도 color의 알파에 불투명도가 있다.
    DepthOfFieldLayer slightOutOfFocus;
    // 색은 평균이고 층 알파는 0 또는 1이다.
    DepthOfFieldLayer background;
    // 배경의 (평균 CoC, max(분산, 1))이다. 밝은 점 흩뿌리기가 가림을 비교한다.
    GraphTexture backgroundOcclusion;
};

// gather pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldGatherInputs {
    const DepthOfFieldPlan* plan = nullptr;
    const DepthOfFieldBokehModel* bokeh = nullptr;
    // AddDepthOfFieldReducePasses 결과(밉 사슬)와 AddDepthOfFieldTilePasses의 넓힌 타일이다.
    DepthOfFieldTexture reduced;
    DepthOfFieldTiles tiles;
    // null인 LUT가 있으면 그 pass는 조리개를 원으로 본다.
    DepthOfFieldBokehLuts luts;
};

// 계획의 pass들이 읽을 조리개 모양 LUT를 만든다. 원 모양이면 pass가 없고 모두 null이다. 오류:
// 열리지 않은 셰이더·꺼진 계획은 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldBokehLuts>
AddDepthOfFieldBokehLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                              const DepthOfFieldBokehModel& bokeh) noexcept;

// 계획의 층을 모으고 전경·배경의 잡음을 지운다. 오류: 열리지 않은 셰이더·null 입력·꺼진 계획·알파
// 여부가 계획과 다른 입력은 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldGatherLayers>
AddDepthOfFieldGatherPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened,
                            const DepthOfFieldGatherInputs& inputs) noexcept;

} // namespace rocks::render
