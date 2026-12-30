#include <AnimationGraphTools/AnimationGraphSlots.h>

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace animation_graph_slots {

Result<void> ReadNode(const nodegraph::GraphNode& node, AnimationGraphSlots& out) noexcept {
    Allocator& allocator = out.names.GetAllocator();
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                            GeneratedType<AnimationSlotNodeProperties>::Schema());
    const auto slot =
        reader ? reader.Value().ReadText("slot") : Result<StringView>::Failure(reader.Error());
    if (!slot) {
        if (slot.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(slot.Error());
        }

        out.hasUnreadable = true;
        return Result<void>::Success();
    }

    if (slot.Value().IsEmpty() || NameTextEquals(slot.Value(), "None")) {
        return Result<void>::Success();
    }

    String name(allocator);
    auto copied = name.TryAssign(slot.Value());
    return copied ? out.names.TryPushBack(Move(name)) : Move(copied);
}

Result<void> ReadNodes(const nodegraph::GraphDocument& document, Name slotNode,
                       AnimationGraphSlots& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == slotNode)) {
                continue;
            }

            if (auto read = ReadNode(node, out); !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_slots

Result<void> ReadAnimationGraphSlots(const nodegraph::GraphDocument& document,
                                     const NamePool& names, AnimationGraphSlots& out) noexcept {
    out.names.Clear();
    out.hasUnreadable = false;
    const auto slotNode = names.TryFind(AnimationSlotNodeKey);
    if (!slotNode) {
        // 이름이 pool에 없으면 그런 노드도 없다.
        return slotNode.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                       : Result<void>::Failure(slotNode.Error());
    }

    auto read = animation_graph_slots::ReadNodes(document, slotNode.Value(), out);
    if (!read) {
        out.names.Clear();
        out.hasUnreadable = false;
    }

    return read;
}

} // namespace rocks
