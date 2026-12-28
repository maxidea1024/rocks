#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaRadiosityLayout.h>

namespace rocks::render {

class RenderGraph;

// RadiaLightingGpu의 프레임마다의 pass와, 두 .cpp가 함께 쓰는 작은 함수다(Renderer 내부).
namespace radia_lighting {

// pass들이 쓰는 이 그래프의 자원이다.
struct Targets {
    GraphTexture direct;
    GraphTexture indirect;
    GraphTexture final;
    // 간접광의 광선과, SH 계수(빨강·초록·파랑)다. radiosity가 꺼져 있으면 null이다.
    GraphTexture rays;
    GraphTexture probes[RadiosityProbeAtlasCount];
    GraphBuffer pageUpdates;
    uint32 atlasSize = 0;
    // 이번에 직접광을 비추는 타일 수의 상한이다(1 이상).
    uint32 maxTiles = 0;
    RadiaRadiosityLayout radiosity;
    // 광선과 SH 계수를 만든 프레임 + 1이다.
    uint32 radiosityFirstFrame = 0;
    // 이번에 간접광을 비추는 넓이의 한 변(타일)이다.
    uint32 indirectSide = 0;
};

graphics::PipelineBindingNames SelectNames() noexcept;
graphics::PipelineBindingNames ArgumentsNames() noexcept;
graphics::PipelineBindingNames LightingNames() noexcept;
graphics::PipelineBindingNames MeshShadowNames() noexcept;
graphics::PipelineBindingNames CombineNames() noexcept;

// 공유 상수를 읽는 CS들의 자리를 찾는다.
Result<void> BuildSlotMaps(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                           RadiaLightingShaders& opened) noexcept;

// raw 읽기·쓰기 버퍼다. indirect면 간접 dispatch 인자로도 쓴다.
Result<GraphBuffer> CreateRawBuffer(RenderGraph& graph, uint64 uints, const char* name,
                                    bool indirect = false) noexcept;

// counts의 firstState부터 count칸을 개수로 읽어 target에 간접 dispatch 인자를 쓴다. limit을 넘은
// 개수는 0으로 본다. 원소 수는 개수 × multiplier다.
struct ArgumentsRequest {
    GraphBuffer counts;
    GraphBuffer target;
    uint32 firstState = 0;
    uint32 count = 0;
    uint32 limit = NumericLimits<uint32>::Max();
    uint32 multiplier = 1;
};

Result<void> AddArgumentsPass(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                              const ArgumentsRequest& request) noexcept;

// 페이지를 급한 순서로 골라 그 타일을 tiles에 적고, 갱신 표를 이번 프레임으로 바꾼다(37.5h절 4.2).
struct SelectRequest {
    // RadiaLightingStateUints칸이다. 0으로 지우고 쓴다.
    GraphBuffer state;
    GraphBuffer tiles;
    GraphBufferView viewTable;
    // 고르는 타일 수의 상한이다.
    uint32 budget = 0;
    // 갱신 표에서 고르는 조명의 첫 칸(RadiaPageDirectFrame·RadiaPageIndirectFrame)과, 시간 누적에
    // 셀 수 있는 수(직접광은 0)다.
    uint32 updateColumn = 0;
    uint32 historyLimit = 0;
};

Result<void> AddSelectPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                             const RadiaLightingInputs& inputs, const Targets& targets,
                             const SelectRequest& request) noexcept;

// 고른 타일의 최종 조명을 다시 합친다(37.5h절 4.6). indirectUpdate가 있으면 새 간접광을 거기서 읽어
// atlas로 옮긴다(37.5k절 4). updateSide는 그 한 줄의 타일 수다.
struct CombineRequest {
    GraphBuffer state;
    GraphBuffer tiles;
    GraphBuffer tileArguments;
    GraphTexture indirectUpdate;
    uint32 updateSide = 0;
};

Result<void> AddCombinePass(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                            const RadiaLightingInputs& inputs, const Targets& targets,
                            const CombineRequest& request) noexcept;

// atlas를 texel 그대로 읽는 point clamp 샘플러다.
SamplerOverride TexelSampler() noexcept;

Result<GraphBufferView> RawView(RenderGraph& graph, GraphBuffer buffer,
                                graphics::ViewAccess access) noexcept;
Result<GraphTextureView> StorageView(RenderGraph& graph, GraphTexture texture) noexcept;

// view를 잇달아 만들고 오류는 마지막에 한 번 본다.
//
// 사용 예:
//   GraphViews views(graph);
//   parameters->source.view = views.Read(texture);
//   parameters->target.view = views.Write(buffer);
//   if (auto made = views.Status(); !made) { return made; }
class GraphViews {
public:
    explicit GraphViews(RenderGraph& graph) noexcept : graph_(&graph) {
    }

    GraphTextureView Read(GraphTexture texture) noexcept;
    // 셰이더의 Texture2DArray 변수에 묶는 view다. 배열이 아닌 텍스처(없는 입력을 대신하는 것)는 층
    // 하나인 배열로 보인다.
    GraphTextureView ReadArray(GraphTexture texture) noexcept;
    GraphTextureView Write(GraphTexture texture) noexcept;
    // raw view다.
    GraphBufferView Read(GraphBuffer buffer) noexcept;
    GraphBufferView Write(GraphBuffer buffer) noexcept;

    // 처음 난 오류다.
    Result<void> Status() const noexcept;

private:
    template <typename View>
    View Take(const Result<View>& made) noexcept;

    RenderGraph* graph_;
    ErrorCode error_ = ErrorCode::None;
};

// 타일을 고르고, 비추고, 최종 조명을 합치는 pass들이다(37.5h절 4.2–4.6). radiosity가 켜져 있으면
// 간접광이 이어진다(37.5k절 4).
Result<void> AddPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                       const RadiaLightingInputs& inputs, const Targets& targets) noexcept;

} // namespace radia_lighting

} // namespace rocks::render
