#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaLightingGpu.h>

namespace rocks::render {

class RenderGraph;

// RadiaLightingGpu의 프레임마다의 pass와, 두 .cpp가 함께 쓰는 작은 함수다(Renderer 내부).
namespace radia_lighting {

// pass들이 쓰는 이 그래프의 자원이다.
struct Targets {
    GraphTexture direct;
    GraphTexture final;
    GraphBuffer pageUpdates;
    uint32 atlasSize = 0;
    // 이번에 비추는 타일 수의 상한이다(1 이상).
    uint32 maxTiles = 0;
};

graphics::PipelineBindingNames SelectNames() noexcept;
graphics::PipelineBindingNames ArgumentsNames() noexcept;
graphics::PipelineBindingNames LightingNames() noexcept;
graphics::PipelineBindingNames CombineNames() noexcept;

// 공유 상수를 읽는 CS 넷의 자리를 찾는다.
Result<void> BuildSlotMaps(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                           RadiaLightingShaders& opened) noexcept;

// raw 읽기·쓰기 버퍼다. indirect면 간접 dispatch 인자로도 쓴다.
Result<GraphBuffer> CreateRawBuffer(RenderGraph& graph, uint64 uints, const char* name,
                                    bool indirect = false) noexcept;

// counts의 firstState부터 count칸을 개수로 읽어 target에 간접 dispatch 인자를 쓴다. limit을 넘은
// 개수는 0으로 본다.
struct ArgumentsRequest {
    GraphBuffer counts;
    GraphBuffer target;
    uint32 firstState = 0;
    uint32 count = 0;
    uint32 limit = NumericLimits<uint32>::Max();
};

Result<void> AddArgumentsPass(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                              const ArgumentsRequest& request) noexcept;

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

// 타일을 고르고, 비추고, 최종 조명을 합치는 pass들이다(37.5h절 4.2–4.6).
Result<void> AddPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                       const RadiaLightingInputs& inputs, const Targets& targets) noexcept;

} // namespace radia_lighting

} // namespace rocks::render
