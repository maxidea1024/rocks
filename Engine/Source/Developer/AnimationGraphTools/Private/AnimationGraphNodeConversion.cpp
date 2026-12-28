#include "AnimationNodePinEdits.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 노드를 같은 id의 다른 종류로 바꾼다(Docs/Design/AnimationGraph 24.8.1절).
namespace rocks {

namespace animation_graph_node_conversion {

using namespace animation_graph_node_edits;
using nodegraph::GraphCommandList;

const nodegraph::NodeLayout* FindLayout(const nodegraph::GraphDocumentLayout& layout,
                                        const AnimationGraphMemberNode& place) noexcept {
    for (const nodegraph::GraphLayout& graph : layout.graphs) {
        for (usize index = 0; graph.graph == place.graph && index < graph.nodes.Size(); ++index) {
            if (graph.nodes[index].node == place.node) {
                return &graph.nodes[index];
            }
        }
    }

    return nullptr;
}

const nodegraph::RetainedPin* FindRetained(const GraphNode& node, Name key) noexcept {
    for (const nodegraph::RetainedPin& pin : node.retainedPins) {
        if (pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

// 다시 만들 노드의 종류와 속성이다.
struct Replacement {
    const AnimationNodeType* type = nullptr;
    Name name;
    Span<const uint8> properties;
    // 선과 값을 남길 핀이다.
    Span<const NamedPin> kept;
};

// edge를 다시 이을 수 있는지다. 반대쪽이 고아 핀이면 옛 노드를 뺄 때 그 핀이 사라졌다.
bool CanReconnect(const Graph& graph, const GraphEdge& edge, Guid node,
                  Span<const NamedPin> kept) noexcept {
    const bool isInput = edge.toNode == node;
    const NamedPin* const pin = FindPin(kept, isInput ? edge.toPin : edge.fromPin);
    // 자기에게 이은 선은 양쪽을 다 봐야 한다. 그런 선은 컴파일되지 않으므로 끊는다.
    if (pin == nullptr || pin->isInput != isInput || edge.toNode == edge.fromNode) {
        return false;
    }

    const Guid other = isInput ? edge.fromNode : edge.toNode;
    const Name otherPin = isInput ? edge.fromPin : edge.toPin;
    for (const GraphNode& candidate : graph.nodes) {
        if (candidate.id == other) {
            return FindRetained(candidate, otherPin) == nullptr;
        }
    }

    return false;
}

// found의 노드를 같은 id로 다시 만든다. 끊기는 선의 수를 돌려준다.
Result<uint32> ReplaceNode(const Located& found, const nodegraph::NodeLayout* layout,
                           const Replacement& replacement, Allocator& allocator,
                           GraphCommandList& out) noexcept {
    using Replaced = Result<uint32>;
    if (layout == nullptr) {
        return Replaced::Failure(ErrorCode::NotFound);
    }

    const Guid graph = found.graph->id;
    const Guid id = found.node->id;
    GraphNode made(allocator);
    made.id = id;
    made.type = replacement.name;
    made.typeSchemaVersion = replacement.type->version;
    made.enableState = found.node->enableState;
    if (auto copied = made.properties.bytes.TryAppend(replacement.properties); !copied) {
        return Replaced::Failure(copied.Error());
    }

    if (auto removed = out.RemoveNodes(graph, Span<const Guid>(&id, 1)); !removed) {
        return Replaced::Failure(removed.Error());
    }

    if (auto added = out.AddNode(graph, made, *layout); !added) {
        return Replaced::Failure(added.Error());
    }

    for (const nodegraph::PinValueEntry& value : found.node->inputDefaults) {
        if (FindPin(replacement.kept, value.pin) == nullptr) {
            continue;
        }

        if (auto set = out.SetInputDefault(graph, id, value.pin, value.value.bytes.View()); !set) {
            return Replaced::Failure(set.Error());
        }
    }

    uint32 lost = 0;
    for (const GraphEdge& edge : found.graph->edges) {
        if (edge.toNode != id && edge.fromNode != id) {
            continue;
        }

        if (!CanReconnect(*found.graph, edge, id, replacement.kept)) {
            ++lost;
            continue;
        }

        if (auto connected = out.InsertEdge(graph, edge); !connected) {
            return Replaced::Failure(connected.Error());
        }
    }

    return Replaced::Success(lost);
}

// 서로 바꿀 수 있는 짝이다.
struct ConversionPair {
    StringView player;
    StringView sample;
};

constexpr ConversionPair ConversionPairs[] = {
    {AnimationClipNodeKey, AnimationClipSampleNodeKey},
    {AnimationBlendNodeKey, AnimationBlendSampleNodeKey},
};

} // namespace animation_graph_node_conversion

Name FindAnimationNodeConversion(const AnimationGraphCatalog& catalog, Name type) noexcept {
    const AnimationNodeType* const found = catalog.Find(type);
    for (const auto& pair : animation_graph_node_conversion::ConversionPairs) {
        if (found != nullptr && (found->key == pair.player || found->key == pair.sample)) {
            return catalog.FindName(found->key == pair.player ? pair.sample : pair.player);
        }
    }

    return {};
}

Result<uint32> BuildAnimationNodeConversion(const AnimationGraphNodeContext& context,
                                            const AnimationGraphMemberNode& place,
                                            nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_node_conversion;
    using Converted = Result<uint32>;
    auto found = Locate(context, place);
    if (!found) {
        return Converted::Failure(found.Error());
    }

    const GraphNode& node = *found.Value().node;
    Replacement replacement;
    replacement.name = FindAnimationNodeConversion(context.catalog, node.type);
    replacement.type = context.catalog.Find(replacement.name);
    if (replacement.type == nullptr) {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    auto reader = OpenAnimationNodeProperties(*found.Value().type, node.properties.bytes.View(),
                                              context.allocator);
    if (!reader) {
        return Converted::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(context.allocator, replacement.type->properties());
    if (auto copied = writer.CopyMatchingFields(reader.Value(), Span<const StringView>());
        !copied) {
        return Converted::Failure(copied.Error());
    }

    auto properties = writer.Finish();
    if (!properties) {
        return Converted::Failure(properties.Error());
    }

    Array<NamedPin> before(context.allocator);
    Array<NamedPin> after(context.allocator);
    Array<NamedPin> kept(context.allocator);
    if (auto read = CollectPins(context, *found.Value().type, node.properties.bytes.View(), before);
        !read) {
        return Converted::Failure(read.Error());
    }

    if (auto read = CollectPins(context, *replacement.type, properties.Value().View(), after);
        !read) {
        return Converted::Failure(read.Error());
    }

    for (const NamedPin& pin : before) {
        if (!HasSamePin(after.View(), pin)) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(pin); !pushed) {
            return Converted::Failure(pushed.Error());
        }
    }

    replacement.properties = properties.Value().View();
    replacement.kept = kept.View();
    return ReplaceNode(found.Value(), FindLayout(context.layout, place), replacement,
                       context.allocator, out);
}

Result<uint32> BuildAnimationParameterTypeChange(const AnimationGraphMemberContext& context,
                                                 const nodegraph::GraphDocumentLayout& layout,
                                                 usize index, AnimationValueType type,
                                                 nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_node_conversion;
    using Changed = Result<uint32>;
    if (index >= context.parameters.Size()) {
        return Changed::Failure(ErrorCode::InvalidArgument);
    }

    const Name name = context.parameters[index].name;
    bool isShared = false;
    for (usize other = 0; other < context.parameters.Size(); ++other) {
        isShared = isShared || (other != index && context.parameters[other].name == name);
    }

    if (name.IsNone() || isShared) {
        return Changed::Success(0);
    }

    AnimationGraphParameter target;
    target.name = name;
    target.type = type;
    AnimationGraphNewNode made(context.allocator);
    if (auto built = MakeAnimationParameterNode(context, target, made); !built) {
        return Changed::Failure(built.Error());
    }

    String text(context.allocator);
    {
        auto lease = context.names.Acquire(name);
        auto copied =
            lease ? text.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
        if (!copied) {
            return Changed::Failure(copied.Error());
        }
    }

    Array<AnimationGraphMemberNode> readers(context.allocator);
    if (auto collected = CollectAnimationParameterReaders(context.document, context.catalog,
                                                          text.View(), context.allocator, readers);
        !collected) {
        return Changed::Failure(collected.Error());
    }

    const AnimationGraphNodeContext nodes{context.document, layout, context.catalog, context.names,
                                          context.allocator};
    const Replacement replacement{.type = context.catalog.Find(made.type),
                                  .name = made.type,
                                  .properties = made.properties.View(),
                                  .kept = {}};
    uint32 lost = 0;
    for (const AnimationGraphMemberNode& place : readers) {
        auto found = Locate(nodes, place);
        if (!found) {
            return Changed::Failure(found.Error());
        }

        if (found.Value().node->type == made.type) {
            continue;
        }

        auto replaced = ReplaceNode(found.Value(), FindLayout(layout, place), replacement,
                                    context.allocator, out);
        if (!replaced) {
            return replaced;
        }

        lost += replaced.Value();
    }

    return Changed::Success(lost);
}

} // namespace rocks
