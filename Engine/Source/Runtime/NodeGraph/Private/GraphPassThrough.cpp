#include <NodeGraph/GraphPassThrough.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 통과 핀 기본 규칙과 schema 기본 hook이다(Docs/Design/NodeGraph 11.4.8절 GD-V73).
namespace rocks::nodegraph {

Result<bool> DefaultPassThroughPins(const GraphReadView& view, const Graph& graph,
                                    const GraphNode& node, Allocator& scratch,
                                    PassThroughPair& out) noexcept {
    PinList pins(scratch);
    if (auto collected = view.CollectPins(graph, node, pins); !collected) {
        // 등록되지 않은 종류는 핀을 모른다 — 없음이다(오류 아님).
        if (collected.Error() == ErrorCode::NotFound) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Failure(collected.Error());
    }

    const bool reroute = view.Registry().IsReroute(node.type);
    usize inputs = 0;
    usize outputs = 0;
    PassThroughPair found;
    for (const PinDescriptor& pin : pins.View()) {
        // 재경유는 종류와 상관없이 입력·출력 하나씩이고, 그 밖은 Flow 핀만 센다.
        if (!reroute && pin.kind != PinKind::Flow) {
            continue;
        }

        if (pin.direction == PinDirection::Input) {
            found.input = pin.key;
            ++inputs;
        } else {
            found.output = pin.key;
            ++outputs;
        }
    }

    if (inputs != 1 || outputs != 1) {
        return Result<bool>::Success(false);
    }

    out = found;
    return Result<bool>::Success(true);
}

Result<bool> GraphSchema::FindPassThroughPins(const GraphReadView& view, const Graph& graph,
                                              const GraphNode& node, Allocator& scratch,
                                              PassThroughPair& out) const noexcept {
    return DefaultPassThroughPins(view, graph, node, scratch, out);
}

} // namespace rocks::nodegraph
