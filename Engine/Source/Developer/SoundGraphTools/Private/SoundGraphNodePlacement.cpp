#include "SoundGraphNodePlacement.h"

#include "SoundGraphMemberNames.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraph/UniqueNodeName.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::soundgraph {

Result<bool> FindSoundGraphPin(const SoundGraphMemberEditContext& context,
                               const SoundGraphPinRef& ref, SoundGraphPin& out) noexcept {
    const nodegraph::Graph* graph = context.view.FindGraph(ref.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? context.view.FindNode(*graph, ref.node) : nullptr;
    if (node == nullptr) {
        return Result<bool>::Success(false);
    }

    nodegraph::PinList pins(context.allocator);
    if (auto collected = context.view.CollectPins(*graph, *node, pins); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    const nodegraph::PinDescriptor* found = pins.Find(ref.pin);
    if (found == nullptr || found->direction != ref.direction || found->type >= SoundPinTypeCount) {
        return Result<bool>::Success(false);
    }

    out = SoundGraphPin{graph, node, found->key, found->displayName,
                        static_cast<SoundPinType>(found->type)};
    return Result<bool>::Success(true);
}

bool IsSourceOnlySoundPin(const SoundGraphMemberEditContext& context,
                          const nodegraph::GraphNode& node, StringView pin) noexcept {
    const SoundDocumentNodeType* type = context.catalog.Find(node.type);
    return context.patch && type != nullptr && type->role == SoundDocumentRole::Output &&
           pin == SoundOutputFinishedPinName;
}

bool IsSoundPinConnected(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                         const nodegraph::GraphNode& node, Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, node.id)) {
        if (edge.toPin == pin) {
            return true;
        }
    }

    return false;
}

Result<void> MakeSoundMemberName(const SoundGraphMemberEditContext& context, SoundDocumentRole role,
                                 StringView base, StringBuilder<>& out) noexcept {
    Array<String> names(context.allocator);
    if (auto collected = CollectUnavailableSoundNames(context.view.Document(), context.catalog,
                                                      SoundNameScopeOf(role), context.patch,
                                                      context.allocator, names);
        !collected) {
        return collected;
    }

    return nodegraph::MakeUniqueNodeName(names.View(), base, out);
}

Result<Guid> PlaceSoundNode(const SoundGraphMemberEditContext& context, Name type,
                            Span<const uint8> properties, const SoundGraphMemberSpot& spot,
                            nodegraph::GraphIdSource& ids,
                            nodegraph::GraphCommandList& list) noexcept {
    nodegraph::GraphMenuQuery query;
    query.view = &context.view;
    query.layout = spot.layout;
    query.graph = spot.graph;
    query.position = spot.position;
    if (spot.pin) {
        query.fromPins = Span<const nodegraph::GraphMenuPin>(&*spot.pin, 1);
    }

    return nodegraph::BuildPlaceNodeCommands(query, type, properties, ids, context.allocator, list);
}

} // namespace rocks::soundgraph
