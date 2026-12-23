#pragma once

#include <Core/Math/IntVector.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/RenderGraph.h>

// SMAA 1x pass 셋이다(Docs/Design/Renderer 53.8절 FU8 — UE SubpixelMorphologicalAA.cpp). 후처리
// 사슬이 tone map 바로 뒤에 넣는다. 가장자리는 tone map 전 장면 색에서 찾고, 섞기는 tone map 결과에
// 한다.
//
// 사용 예:
//   render::SmaaShaders smaa;
//   ROCKS_TRY(render::OpenSmaa(shaders, smaa));
//   render::SmaaInputs inputs;
//   inputs.sceneColor = hdr;
//   inputs.color = ldr;
//   inputs.size = size;
//   inputs.outputTexture = target;
//   auto result = render::AddSmaaPasses(graph, cache, smaa, inputs);
namespace rocks::render {

inline constexpr graphics::PixelFormat SmaaEdgeFormat = graphics::PixelFormat::RG8Unorm;
inline constexpr graphics::PixelFormat SmaaWeightFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat SmaaAreaFormat = graphics::PixelFormat::RG8Unorm;

struct SmaaShaders {
    // 섞기의 색 대상 형식은 그릴 때 출력 형식으로 바꾼다.
    GraphicsPipelineRequest edge;
    GraphicsPipelineRequest weight;
    GraphicsPipelineRequest blend;
    uint32 edgeSceneSlot = 0;
    uint32 weightEdgesSlot = 0;
    uint32 weightAreaSlot = 0;
    uint32 blendColorSlot = 0;
    uint32 blendEdgesSlot = 0;
    uint32 blendWeightsSlot = 0;
};

struct SmaaInputs {
    // tone map 전 장면 색과 그 안의 view 사각형 min이다. 크기는 size다.
    GraphTexture sceneColor{};
    IntVec2 sceneRectMin;
    // tone map 결과(원점 사각형 — 부호화 값)다.
    GraphTexture color{};
    IntVec2 size;
    // AddSmaaAreaTexture가 만든 넓이 테이블이다. null이면 이 그래프에 새로 만든다.
    GraphTexture area{};
    PostSmaaSettings settings;
    // 출력이다. swapChain이 null이 아니면 outputTexture 대신 거기에 쓴다.
    graphics::SwapChainHandle swapChain{};
    GraphTexture outputTexture{};
    graphics::PixelFormat outputFormat = graphics::PixelFormat::RGBA8Unorm;
    IntVec2 outputMin;
    GraphLoadAction load = GraphLoadAction::Clear;
    graphics::ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    // 표시 대상(sRGB view)이라 선형으로 되돌려 쓰는가다.
    bool linearOutput = false;
    bool propagateAlpha = false;
    bool invertAlpha = false;
};

// 중간 결과(size 크기, 원점 사각형)다.
struct SmaaResult {
    GraphTexture edges{};
    GraphTexture weights{};
};

// 엔진 집합에서 셰이더 셋을 연다. 실패: 타입이 없음(엔진 셰이더 쿠킹이 오래됨) NotFound — Log
// Error를 남긴다.
ROCKS_RENDERER_API Result<void> OpenSmaa(ShaderSet& shaders, SmaaShaders& out) noexcept;

// 넓이 테이블(SmaaAreaFormat, SmaaAreaWidth × SmaaAreaHeight)을 만들어 올린다. 계산이 싸지
// 않으므로 호출자가 export해 다음 프레임에 다시 쓴다. 실패: OutOfMemory, 그래프 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddSmaaAreaTexture(RenderGraph& graph) noexcept;

// 가장자리·가중·섞기 pass를 넣는다. 실패: 입력이나 출력이 없음, 빈 크기 InvalidArgument, 그래프
// 오류.
ROCKS_RENDERER_API Result<SmaaResult> AddSmaaPasses(RenderGraph& graph, PipelineCache& cache,
                                                    const SmaaShaders& opened,
                                                    const SmaaInputs& inputs) noexcept;

} // namespace rocks::render
