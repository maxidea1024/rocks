#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <RendererShaders/DepthOfFieldShaderParameters.h>

// 피사계 심도(DOF)의 합치기(recombine)다(Docs/Design/Renderer 51.5.9절 PP2d — UE DiaphragmDOF의
// Recombine). 흐린 층(Renderer/PostDepthOfFieldGather.h)을 전체 해상도 장면 색에 얹고, 초점 가까운
// 픽셀은 전체 해상도에서 직접 모은다. 렌더러는 이 pass까지 넣는 AddDepthOfFieldPasses
// (Renderer/PostDepthOfFieldChain.h)를 부른다.
//
// 사용 예:
//   render::DepthOfFieldRecombineInputs inputs;  // 장면 색·깊이, setup 전체 해상도 결과, 층
//   auto color = render::AddDepthOfFieldRecombinePass(graph, cache, set, opened, inputs);
namespace rocks::render {

// 전체 해상도에서 모으는 가장 큰 흐림이다(preprocess 픽셀 — UE MAX_RECOMBINE_ABS_COC_RADIUS).
// 이보다 큰 흐림은 half 층이 맡는다.
inline constexpr float MaxDepthOfFieldRecombineRadius = 3.0f;

// 합치기 pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldRecombineInputs {
    // 1표본 장면 색(× preExposure)·깊이(device Z)와 그 안의 view 사각형 최솟점, 장면 색 텍스처의
    // 크기다. 결과 텍스처도 이 크기다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    IntVec2 viewRectMin;
    IntVec2 bufferSize;
    // ComputeInvDeviceZToWorldZTransform(viewToClipNoJitter)다. 원근 투영만 받는다.
    Vec4 depthTransform;
    // setup의 전체 해상도 결과다. 품질 > 0이고 알파 view가 아닌 계획만 읽는다.
    GraphTexture setupFull;
    // 이번 프레임 jitter(render 픽셀)다. 계획이 temporal이 아니면 쓰지 않는다.
    Vec2 jitter;
    uint32 frameIndex = 0;
    // 설정 temporal의 history_rejection_boost다(ViewDepthOfFieldSettings).
    float historyRejectionBoost = 0.0f;
    const DepthOfFieldPlan* plan = nullptr;
    const DepthOfFieldCocModel* model = nullptr;
    const DepthOfFieldBokehModel* bokeh = nullptr;
    // null인 pixelToCoc은 조리개를 원으로 본다.
    DepthOfFieldBokehLuts luts;
    // 계획이 만들지 않는 층은 null이다.
    DepthOfFieldGatherLayers layers;
};

// 합치기 셰이더의 상수를 계산한다(시험이 CPU 참조와 같은 값을 쓰게 나눠 두었다). plan·model·bokeh는
// null이 아니어야 한다.
ROCKS_RENDERER_API DepthOfFieldRecombineConstants
ComputeDepthOfFieldRecombineConstants(const DepthOfFieldRecombineInputs& inputs) noexcept;

// 계획에 얹을 것이 하나라도 있는가다(거짓이면 결과가 장면 색과 같아 pass를 넣지 않는다).
ROCKS_RENDERER_API bool DepthOfFieldRecombines(const DepthOfFieldPlan& plan) noexcept;

// 새 장면 색(RGBA16Float, bufferSize 크기, 그리기 대상으로도 쓸 수 있다)을 만든다. view 사각형 밖은
// 장면 색 clear 값이다. 오류: 열리지 않은 셰이더, null 입력, 얹을 것이 없는 계획, 직교 깊이 변환은
// InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddDepthOfFieldRecombinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const DepthOfFieldShaders& opened,
                             const DepthOfFieldRecombineInputs& inputs) noexcept;

} // namespace rocks::render
