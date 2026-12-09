#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/AmbientOcclusion.h>

// 화면 AO pass의 그래프 쪽이다(Docs/Design/Renderer 30.4절 RS7c1). 엔진 셰이더
// AmbientOcclusionSetupCompute·AmbientOcclusionCompute로 UE
// AddPostProcessingAmbientOcclusion(CL:410–479)의 pass 사슬(Setup1 → [Setup2 → Step2] → Step1 →
// Final)을 넣는다. 계획이 gtao면 GtaoCombinedCompute·GtaoSpatialFilterCompute·
// GtaoTemporalFilterCompute·GtaoUpsampleCompute로 UE AddPostProcessingGTAOAllPasses(CL:222–307)를
// 넣는다(30.4절 RS7c3 — 시간 필터는 view 이력을 읽고 새 이력을 낸다, RS7c3b).
// RendererGpu가 view마다 HZB 뒤, Deferred 조명(Forward+는 base pass) 앞에 부르고 결과를 넘긴다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다):
//   render::AmbientOcclusionShaders shaders;
//   if (render::OpenAmbientOcclusion(allocator, engineSet, slots, shaders).Error() ==
//       ErrorCode::NotFound) { /* Deferred를 쿠킹하지 않았다 */ }
//   render::AmbientOcclusionInputs inputs{...};
//   auto outputs = render::AddAmbientOcclusionPasses(graph, cache, engineSet, shaders, inputs);
namespace rocks::render {

// 열린 AO CS다(0 setup, 1 step·final, 2 GTAO Combined, 3 GTAO 공간 필터, 4 GTAO upsample, 5 GTAO
// 시간 필터).
struct AmbientOcclusionShaders {
    static constexpr uint32 Count = 6;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                             NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[Count];
    UniquePtr<ShaderResourceMap> resources[Count];
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct AmbientOcclusionInputs {
    // 장면 깊이·GBuffer A(view bufferSize)와 furthest HZB(최종 깊이 — 22.9.1절)다. 계획이
    // normalFromDepth(Forward+)면 GBuffer A는 비워 둔다(흰 자리를 묶는다 — 30.4절 RS7c2).
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture hzbFurthest;
    // 무작위 기저 텍스처(CreateAmbientOcclusionRandomTexture)와 1×1 흰 텍스처(쓰지 않는 자리 —
    // CreateAmbientOcclusionWhiteTexture)다.
    GraphTexture randomNormals;
    GraphTexture white;
    // 계획(PlanAmbientOcclusion이 참)과 view 값이다.
    AmbientOcclusionPlan plan;
    AmbientOcclusionViewInputs view;
    const PostSettings* post = nullptr;
    // GTAO 프레임 회전·offset 번호(ViewDesc::frameIndex — UE ViewState 프레임 번호)다.
    uint32 frameIndex = 0;
    // GTAO 시간 필터 입력(30.4절 RS7c3b)이다: velocity(RG16Float, historyReset view는 null — 카메라
    // 이동만), 현재 → 이전 clip(RenderViewResult::clipToPrevClip), 직전 시간 필터 출력(null이면 흰
    // 1×1 — UE WhiteDummy)과 그 텍스처 크기·장면 사각형(null이면 무시하고 (1, 1)·(0, 0, 1, 1)).
    GraphTexture velocity;
    Mat4d clipToPrevClip = Mat4d::Identity();
    GraphTexture gtaoHistory;
    IntVec2 gtaoHistoryExtent;
    IntVec2 gtaoHistoryRectMin;
    IntVec2 gtaoHistoryRectSize;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 렌더러의 묶기 실패 수(원자로 더함 — 그래프 실행 동안 살아 있어야 한다)다. 0이 아니면 호출자는
    // 다음 프레임부터 AO pass를 넣지 않는다(30.4절 개정 121).
    uint32* bindFailures = nullptr;
};

// 최종 화면 AO 형식이다(UE PF_G8 — R만 쓴다). 최종 출력은 용도 Storage | RenderTarget이다(AO
// decal stage가 색 대상으로 붙여 곱한다 — 30.5절 RS7d4).
inline constexpr graphics::PixelFormat RendererScreenAmbientOcclusionFormat =
    graphics::PixelFormat::RGBA8Unorm;

// pass 결과다(시험·진단이 export해 읽는다 — 없는 level은 null).
struct AmbientOcclusionOutputs {
    // 화면 AO(RendererScreenAmbientOcclusionFormat R, 장면 extent — 사각형 밖은 정의되지 않음)다.
    GraphTexture screen;
    // setup(RGBA16Float)과 step(RGBA8Unorm R) — [0] ½, [1] ¼이다.
    GraphTexture setup[2];
    GraphTexture step[2];
    // GTAO Combined·공간 필터·시간 필터 출력(RGBA8Unorm R, 장면 extent — gtao 계획만)이다. 시간
    // 필터 출력은 다음 프레임 이력이다(호출자가 export해 view 이력으로 둔다).
    GraphTexture gtaoCombined;
    GraphTexture gtaoFiltered;
    GraphTexture gtaoTemporal;
};

// 엔진 집합에서 AO CS를 연다. 실패: 집합에 AmbientOcclusionSetupCompute가 없음(Deferred를 쿠킹하지
// 않음) NotFound — 로그 없음, 나머지 CS(step·final·GTAO)만 없거나 공유 상수·자원 지도를 만들 수
// 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     AmbientOcclusionShaders& out) noexcept;

// 무작위 기저 텍스처(64×64 RG8Unorm, Sampled)를 만들고 data(FillAmbientOcclusionRandomTexture 결과
// 64 × 64 × 2 byte)를 올린다.
ROCKS_RENDERER_API Result<GraphTexture>
CreateAmbientOcclusionRandomTexture(RenderGraph& graph, Span<const uint8> data) noexcept;

// 1×1 흰 RGBA8Unorm 텍스처(꺼진 view의 화면 AO — UE GetScreenSpaceAOFallback, 쓰지 않는 자원
// 자리)를 만든다.
ROCKS_RENDERER_API Result<GraphTexture>
CreateAmbientOcclusionWhiteTexture(RenderGraph& graph) noexcept;

// view 하나의 AO pass 사슬을 넣는다. 실패: 입력 위반(bindings·post·bindFailures·깊이·HZB 없음,
// 계획 level 0, GBuffer A 없는 SSAO Deferred 계획, 1 level이 아닌 normalFromDepth 계획)
// InvalidArgument(Log Error), 그래프 arena·파이프라인 오류. gtao 계획은 GBuffer A를 읽지
// 않는다(깊이 법선).
ROCKS_RENDERER_API Result<AmbientOcclusionOutputs>
AddAmbientOcclusionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const AmbientOcclusionShaders& opened,
                          const AmbientOcclusionInputs& inputs) noexcept;

} // namespace rocks::render
