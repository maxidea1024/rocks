#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>

// 분리 반투명 합성 pass다(Docs/Design/Renderer 28.4.2절 RS5c3 — UE FTranslucencyComposition
// ComposeToNewSceneColor·ComposeSeparateTranslucency.usf). AfterDOF(굴절 뒤)와 TAA가 아닌 view의
// AfterMotionBlur 분리 색을 장면 색에 합성한다: 엔진 셰이더 FullscreenTriangleVertex·
// TranslucencyComposePixel(MSAA view는 표본별 TranslucencyComposeMsaaPixel)이 새 장면 색 텍스처의
// view 사각형에 rgb = S·a·T + C, α = S.a·a·평균(T)를 쓴다(사각형 밖은 장면 색 clear 값).
// primitive alpha holdout view는 alpha 통과 판(TranslucencyComposePassthrough*Pixel — 46.8절 HO5,
// α = S.a)을 쓴다.
//
// 사용 예(엔진 집합을 열 때 한 번, 분리 묶음이 있는 view마다):
//   render::TranslucencyComposeShaders shaders;
//   render::OpenTranslucencyCompose(allocator, engineSet, slots, shaders);
//   render::TranslucencyComposeInputs inputs{...};
//   auto composed = render::AddTranslucencyComposePass(graph, cache, engineSet, shaders, inputs);
//   sceneColor = composed.Value();
namespace rocks::render {

// 열린 합성 셰이더다(1표본 PS와 MSAA 판, alpha 통과 판 둘).
struct TranslucencyComposeShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    SampledFullscreenPixelShaders pixel;
    SampledFullscreenPixelShaders passthrough;
};

// view 하나의 합성 입력이다(같은 그래프의 자원, 모두 sampleCount 표본).
struct TranslucencyComposeInputs {
    // 합성 앞 장면 색(RGBA16Float)이다.
    GraphTexture sceneColor;
    // 분리 색(rgb C, α 배경 가시도 a)이다. null이면 투과만 곱한다(C = 0, a = 1 — 54.3절, 분리 색은
    // 업스케일러가 합성한다. UE bApplyModulateOnly).
    GraphTexture translucentColor;
    // Modulate 투과다. null이면 흰 1×1(같은 표본 수 — CreateTranslucencyWhiteTexture)이어야 한다.
    GraphTexture translucentTransmittance;
    // 표본 수(1·2·4)다.
    uint32 sampleCount = 1;
    // 장면 extent(새 장면 색 크기)와 view 사각형(픽셀)이다.
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 새 장면 색 이름(그래프 진단)이다.
    const char* name = "SceneColor";
    // 출력 alpha를 장면 색 alpha 그대로 두는가다(46.8절 HO5 — primitive alpha holdout view, UE
    // bPassthroughAlpha). 아니면 α = S.a·a·평균(T)다.
    bool passthroughAlpha = false;
};

// 엔진 집합에서 합성 셰이더를 연다(MSAA 판은 형식이 쓰지 않으면 비워 둔다 —
// OpenSampledFullscreenPixelShaders). 실패: TranslucencyComposePixel·
// TranslucencyComposePassthroughPixel·FullscreenTriangleVertex가 없음(엔진 셰이더 쿠킹이 오래됨)
// NotFound, 지도를 만들 수 없음 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenTranslucencyCompose(Allocator& allocator, ShaderSet& shaders,
                                                        const SharedConstantSlotTable& slots,
                                                        TranslucencyComposeShaders& out) noexcept;

// 합성 pass를 넣고 새 장면 색을 돌려준다. 실패: 셰이더가 열리지 않음·입력 null(호출 계약 위반)
// InvalidArgument, 그 표본 수의 셰이더가 없음 Unsupported — 둘 다 Log Error, 그래프 arena·자원·
// 파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddTranslucencyComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const TranslucencyComposeShaders& opened,
                           const TranslucencyComposeInputs& inputs) noexcept;

// 투과가 없을 때 묶는 흰 1×1(RGBA16Float, sampleCount 표본 — clear만 하는 pass)이다(UE
// GetWhiteDummy). 실패: 그래프 자원 오류.
ROCKS_RENDERER_API Result<GraphTexture> CreateTranslucencyWhiteTexture(RenderGraph& graph,
                                                                       uint32 sampleCount) noexcept;

} // namespace rocks::render
