#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/ViewDepthOfFieldSettings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldGpu.h>

// 피사계 심도(DOF)의 밝은 점 흩뿌리기(hybrid scatter)다(Docs/Design/Renderer 51.5.8절 PP2c — UE
// DiaphragmDOF의 hybrid scattering). 큰 흐림에서 이웃보다 훨씬 밝은 픽셀은 모으기(gather)로는
// 잡음이 되므로, 목록에 골라 넣고 조리개 모양 사각형으로 흐린 층에 더한다. 고른 만큼은 gather
// 입력에서 빠진다.
//
// 사용 예(계획의 scatterForeground나 scatterBackground가 참일 때):
//   render::DepthOfFieldScatterSelectInputs select;  // 계획, 설정, 입력, 이웃 비교용 축소, 노출
//   auto selected =
//       render::AddDepthOfFieldScatterSelectPasses(graph, device, cache, set, opened, select);
//   // selected의 reduced를 gather에 넣고, gather 뒤에 층에 그린다.
//   render::DepthOfFieldScatterInputs draw;  // 계획, 조리개 모델, LUT, 목록, 층
//   auto drawn = render::AddDepthOfFieldScatterPasses(graph, cache, set, opened, draw);
namespace rocks::render {

// 목록의 배치 상수다(셰이더 DepthOfFieldScatterCommon.rsh와 같다): 묶음(2 × 2 픽셀)마다 float4 수,
// 그리기 instance 하나의 묶음 수, 원소(float4) byte, 목록을 다 쓰지 못할 때도 주는 최소 묶음 수다.
inline constexpr uint32 DepthOfFieldScatterGroupStride = 5;
inline constexpr uint32 DepthOfFieldScatterGroupsPerInstance = 16;
inline constexpr uint32 DepthOfFieldScatterElementBytes = 16;
inline constexpr uint32 MinDepthOfFieldScatterGroups = 21;

// 흩뿌릴 목록 버퍼의 배치다. 원소 0은 층마다 고른 묶음 수이고, 전경 묶음과 배경 묶음이 이어진다.
struct DepthOfFieldScatterLayout {
    // 층마다 묶음 한도다. 계획이 흩뿌리지 않는 층은 0이다.
    uint32 foregroundGroups = 0;
    uint32 backgroundGroups = 0;
    // 층의 첫 묶음 번호다.
    uint32 foregroundBase = 0;
    uint32 backgroundBase = 0;
    // 버퍼의 원소(float4) 수다.
    uint32 elementCount = 0;

    bool operator==(const DepthOfFieldScatterLayout&) const noexcept = default;
};

// 목록 배치를 정한다. maxSpriteRatio는 흩뿌릴 수 있는 묶음의 비율(설정 scatter.max_sprite_ratio),
// maxElements는 장치가 버퍼 view 하나로 읽는 float4 수다. 한도보다 큰 목록은 줄인다.
//   preprocess 960 × 540, 비율 0.1: 960 × 540 × 0.25 × 0.1 − 21 = 12939묶음(자리는 12944)
ROCKS_RENDERER_API DepthOfFieldScatterLayout MakeDepthOfFieldScatterLayout(
    const DepthOfFieldPlan& plan, float maxSpriteRatio, uint64 maxElements) noexcept;

// 고른 밝은 점의 목록이다.
struct DepthOfFieldScatterList {
    DepthOfFieldScatterLayout layout;
    // 목록 버퍼와 그리기가 읽는 RGBA32Float view다.
    GraphBuffer entries;
    GraphBufferView entriesRead;
    // DrawIndexedIndirectArguments 둘(전경, 배경)이다.
    GraphBuffer arguments;

    bool IsNull() const noexcept {
        return entries.IsNull();
    }
};

// 고르기 pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldScatterSelectInputs {
    const DepthOfFieldPlan* plan = nullptr;
    const ViewDepthOfFieldSettings* settings = nullptr;
    const DepthOfFieldBokehModel* bokeh = nullptr;
    // gather 해상도 입력과 AddDepthOfFieldDownsamplePass의 결과다.
    DepthOfFieldTexture preprocess;
    DepthOfFieldTexture neighbors;
    // 1 × 1 노출 텍스처다(null이면 1). 밝은 정도는 색 × 노출 ÷ preExposure로 본다.
    GraphTexture exposure;
    float preExposure = 1.0f;
};

struct DepthOfFieldScatterSelection {
    // gather 입력 밉 사슬이다(AddDepthOfFieldReducePasses 자리 — 고른 밝기가 빠져 있다).
    DepthOfFieldTexture reduced;
    DepthOfFieldScatterList list;
};

// 밝은 점을 고르고 gather 입력 밉 사슬과 간접 그리기 인자를 만든다. 오류: 열리지 않은 셰이더, null
// 입력, 흩뿌리지 않는 계획, 양수가 아닌 preExposure는 InvalidArgument, 그 밖은 그래프·파이프라인
// 오류다.
ROCKS_RENDERER_API Result<DepthOfFieldScatterSelection> AddDepthOfFieldScatterSelectPasses(
    RenderGraph& graph, const graphics::Device& device, PipelineCache& cache, ShaderSet& shaders,
    const DepthOfFieldShaders& opened, const DepthOfFieldScatterSelectInputs& inputs) noexcept;

// 그리기 pass의 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct DepthOfFieldScatterInputs {
    const DepthOfFieldPlan* plan = nullptr;
    const DepthOfFieldBokehModel* bokeh = nullptr;
    // 조리개가 원이 아니고 계획의 scatterBokeh가 참이면 edgeFactor를 읽는다.
    DepthOfFieldBokehLuts luts;
    DepthOfFieldScatterList list;
    // 같은 계획으로 모은 층이다. 전경·배경 색에 더한다.
    DepthOfFieldGatherLayers layers;
};

// 목록의 밝은 점을 전경·배경 층에 더한다. 배경은 가림 텍스처가 있으면 더 가까운 배경 뒤의 점을
// 어둡게 한다. 오류: 열리지 않은 셰이더, null 입력, 흩뿌리지 않는 계획, 흩뿌릴 층이 없는 입력은
// InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<void>
AddDepthOfFieldScatterPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const DepthOfFieldShaders& opened,
                             const DepthOfFieldScatterInputs& inputs) noexcept;

} // namespace rocks::render
