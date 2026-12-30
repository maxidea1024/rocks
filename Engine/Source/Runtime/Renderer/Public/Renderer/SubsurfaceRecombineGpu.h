#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/SubsurfaceTiles.h>

// SubsurfaceProfile 재합성 pass의 그래프 쪽이다(Docs/Design/Renderer 32.6.13절 RS9b2b·32.8.5절
// RS9b3c — UE SubsurfaceRecombinePS). 엔진 셰이더
// FullscreenTriangleVertex·SubsurfaceRecombinePixel로 조명 pass 뒤 SceneColor를 읽어 새
// SceneColor에 쓴다: profile 픽셀은 확산 몫(알파의 산란 휘도 비율)을 산란 결과(SubpassTwo)와 Tint ×
// LerpFactor로 섞고 저장 base color를 곱해 반사 몫에 더하며 알파를 0으로, 나머지 픽셀은 그대로
// 옮긴다. Bypass는 산란 결과 없이 확산 몫 그대로다. RendererGpu가 산란 켬 Deferred
// view(RenderView::subsurfaceScattering)의 shading model mask에 profile 모델이 있을 때 조명 pass(와
// 산란 pass) 뒤에 넣고, 그 뒤 pass는 새 SceneColor를 쓴다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 pass 하나):
//   render::SubsurfaceRecombineShaders shaders;
//   (void)render::OpenSubsurfaceRecombine(allocator, engineSet, slots, shaders);
//   inputs.mode = render::SubsurfaceRecombineModeHalfRes;   // 산란 결과가 없으면 Bypass
//   inputs.scatter = separable.subpassTwo;
//   auto recombined = render::AddSubsurfaceRecombinePass(graph, cache, engineSet, shaders, inputs);
//   if (recombined) { output.sceneColor = recombined.Value(); }
namespace rocks::render {

// 열린 재합성 pass 셰이더다.
struct SubsurfaceRecombineShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;
};

// view 하나의 재합성 입력이다(그래프 자원 — 같은 그래프의 것).
struct SubsurfaceRecombineInputs {
    // 조명 pass 뒤 SceneColor(알파 = 산란 휘도 × preExposure), GBuffer B·C·D, 장면
    // 깊이(reversed-Z), profile atlas다.
    GraphTexture sceneColor;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    GraphTexture depth;
    GraphTexture subsurfaceProfileAtlas;
    // 모드(SubsurfaceRecombineMode* — Shared/SubsurfaceSeparableLayout.h)다. Bypass가 아니면 산란
    // 결과(SubpassTwo — 산란 extent)와 그 viewport, SSSScaleX가 있어야 한다. Bypass는 셋을 읽지
    // 않는다.
    uint32 mode = 0;
    GraphTexture scatter;
    SubsurfaceViewport scatterViewport;
    double sssScaleX = 0.0;
    // 새 SceneColor 크기(원래 SceneColor와 같은 extent)와 view 사각형(픽셀)이다.
    IntVec2 extent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 렌더러의 묶기 실패 수(원자로 더함 — 그래프 실행 동안 살아 있어야 한다)다. nullptr이면 pass가
    // 그래프 arena에 둔다(그래프마다 Error 한 번).
    uint32* bindFailures = nullptr;
};

// 엔진 집합에서 재합성 pass 셰이더를 연다. 실패: 집합에 SubsurfaceRecombinePixel이 없음(렌더 경로
// 집합에 Deferred가 없는 쿠킹) NotFound — 로그 없음(호출자가 재합성이 필요한 view를 만날 때
// 알린다), FullscreenTriangleVertex가 없거나 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSubsurfaceRecombine(Allocator& allocator, ShaderSet& shaders,
                                                        const SharedConstantSlotTable& slots,
                                                        SubsurfaceRecombineShaders& out) noexcept;

// view 하나의 재합성 pass를 넣고 새 SceneColor를 돌려준다(RendererSceneColorFormat·1표본·extent,
// clear RendererSceneColorClear 뒤 view 사각형만 쓴다 — 밖은 clear 값). 실패: 셰이더가 열리지 않음,
// 입력 텍스처·View 묶음 없음, 알 수 없는 모드, Bypass가 아닌데 산란 결과가 없음 —
// InvalidArgument(뒤 둘은 Log Error), 그래프 텍스처·arena·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<GraphTexture>
AddSubsurfaceRecombinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const SubsurfaceRecombineShaders& opened,
                           const SubsurfaceRecombineInputs& inputs) noexcept;

} // namespace rocks::render
