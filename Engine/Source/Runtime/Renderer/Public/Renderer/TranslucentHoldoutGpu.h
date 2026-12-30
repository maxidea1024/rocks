#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>

// 반투명 holdout 누적의 초기화·합성 pass다(Docs/Design/Renderer 46.7절 HO4 — UE
// TranslucentRendering.cpp AddCopyBackgroundVisibilityPass·
// AddTranslucentHoldoutToSceneColorAlphaPass).
// primitive alpha holdout view가 반투명을 그릴 때 렌더러가 쓴다:
//   1. 첫 반투명 pass 앞에서 초기화 pass가 장면 색 a(배경 가시도)를 누적 대상 rgb에, 1을 a에 쓴다.
//   2. 누적 pass(렌더러의 반투명 그리기 — TranslucentBlendPass::Holdout)가 배경 가시도·경로 투과를
//      모은다.
//   3. 반투명을 모두 그린 뒤 합성 pass가 장면 색 a만 saturate(누적 r)로 덮는다.
// 셰이더는 엔진 셰이더 FullscreenTriangleVertex와 TranslucentHoldoutInitPixel·
// TranslucentHoldoutComposePixel(MSAA view는 표본별 판 *MsaaPixel)이다.
//
// 사용 예(엔진 집합을 열 때 한 번, holdout view마다 한 번씩):
//   render::TranslucentHoldoutShaders shaders;
//   render::OpenTranslucentHoldout(allocator, engineSet, slots, shaders);
//   render::TranslucentHoldoutPassInputs init{sceneColor, holdout, samples, rectMin, renderSize};
//   render::AddTranslucentHoldoutInitPass(graph, cache, engineSet, shaders, init);
//   ... 누적 그리기 ...
//   render::TranslucentHoldoutPassInputs compose{holdout, sceneColor, samples, rectMin,
//                                                renderSize};
//   render::AddTranslucentHoldoutComposePass(graph, cache, engineSet, shaders, compose);
namespace rocks::render {

// 누적 대상 clear 값이다(UE 분리 반투명 holdout clear 검정 — view 사각형 밖은 이 값으로 남는다).
inline constexpr graphics::ClearColor TranslucentHoldoutClear{0.0f, 0.0f, 0.0f, 0.0f};

// 열린 초기화·합성 셰이더다(1표본 PS와 표본별 판).
struct TranslucentHoldoutShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    SampledFullscreenPixelShaders init;
    SampledFullscreenPixelShaders compose;

    bool IsOpen() const noexcept {
        return init.single.IsOpen() && compose.single.IsOpen();
    }
};

// pass 하나의 입력이다(같은 그래프의 자원). 초기화는 source가 장면 색·target이 누적 대상, 합성은
// source가 누적 대상·target이 장면 색이다. 둘 다 RGBA16Float이고 표본 수가 같다.
struct TranslucentHoldoutPassInputs {
    GraphTexture source;
    GraphTexture target;
    // 두 텍스처의 표본 수(1·2·4)다.
    uint32 sampleCount = 1;
    // view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 엔진 집합에서 셰이더를 연다(표본별 판은 형식이 쓰지 않으면 비워 둔다 —
// OpenSampledFullscreenPixelShaders). 실패: FullscreenTriangleVertex나 두 PS가 없음(엔진 셰이더
// 쿠킹이 오래됨) NotFound, 지도를 만들 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenTranslucentHoldout(Allocator& allocator, ShaderSet& shaders,
                                                       const SharedConstantSlotTable& slots,
                                                       TranslucentHoldoutShaders& out) noexcept;

// 초기화 pass를 넣는다: target을 TranslucentHoldoutClear로 지우고 view 사각형에 (a, a, a, 1)을
// 쓴다(a = source 같은 표본의 alpha). 실패: 셰이더가 열리지 않음 InvalidArgument, 그 표본 수의
// 셰이더가 없음 Unsupported — 둘 다 Log Error, 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddTranslucentHoldoutInitPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const TranslucentHoldoutShaders& opened,
                              const TranslucentHoldoutPassInputs& inputs) noexcept;

// 합성 pass를 넣는다: target(장면 색)의 view 사각형 alpha만 saturate(source 같은 표본의 r)로 쓴다
// (TranslucentHoldoutComposeBlend). 실패: 초기화 pass와 같다.
ROCKS_RENDERER_API Result<void>
AddTranslucentHoldoutComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                 const TranslucentHoldoutShaders& opened,
                                 const TranslucentHoldoutPassInputs& inputs) noexcept;

// 합성 pass의 색 attachment blend다: 블렌드 없이 alpha 채널만 쓴다(UE ComposeToSceneColorAlpha의
// 색 Zero·One, alpha One·Zero와 같은 결과).
ROCKS_RENDERER_API graphics::ColorTargetBlend TranslucentHoldoutComposeBlend() noexcept;

} // namespace rocks::render
