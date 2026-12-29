#include "AnimationNodePinEdits.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 번호로 늘어나는 입력 묶음을 더하고 뺀다(Docs/Design/AnimationGraph 24.8.1절).
namespace rocks {

namespace animation_graph_input_entries {

using namespace animation_graph_node_edits;
using nodegraph::GraphCommandList;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

// 묶음의 수를 적는 방법이다.
enum class EntryStorage : uint8 {
    Count,
    Names,
    Layers
};

struct EntryRule {
    StringView node;
    StringView field;
    EntryStorage storage = EntryStorage::Count;
    AnimationInputEntryKind kind = AnimationInputEntryKind::Pose;
    uint32 pinsPerEntry = 2;
    uint32 minimum = 0;
    uint32 maximum = AnimationMaxIndexedInputs;
};

constexpr EntryRule EntryRules[] = {
    {.node = AnimationSelectByIntNodeKey, .field = "inputCount", .minimum = 1},
    {.node = AnimationMultiBlendNodeKey, .field = "inputCount", .minimum = 1},
    {.node = AnimationSelectByNameNodeKey, .field = "names", .storage = EntryStorage::Names},
    {.node = AnimationLayeredBlendNodeKey, .field = "layers", .storage = EntryStorage::Layers},
    {.node = AnimationModifyCurvesNodeKey,
     .field = "curves",
     .storage = EntryStorage::Names,
     .kind = AnimationInputEntryKind::Curve,
     .pinsPerEntry = 1,
     .maximum = AnimationMaxModifiedCurves},
};

const EntryRule* FindEntryRule(StringView node) noexcept {
    for (const EntryRule& rule : EntryRules) {
        if (rule.node == node) {
            return &rule;
        }
    }

    return nullptr;
}

// 묶음이 있는 노드와 그 핀이다.
struct Entries {
    explicit Entries(Allocator& allocator) noexcept : pins(allocator) {
    }

    // slot은 묶음 안에서의 차례다.
    const NamedPin& Pin(uint32 entry, uint32 slot) const noexcept {
        return pins[first + usize{entry} * rule->pinsPerEntry + slot];
    }

    Located found;
    // 묶음이 없는 노드면 nullptr이다.
    const EntryRule* rule = nullptr;
    Array<NamedPin> pins;
    // 첫 묶음의 첫 핀이다.
    usize first = 0;
    uint32 count = 0;
};

Result<void> ReadEntries(const AnimationGraphNodeContext& context,
                         const AnimationGraphMemberNode& place, Entries& out) noexcept {
    auto found = Locate(context, place);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    out.found = found.Value();
    out.rule = FindEntryRule(out.found.type->key);
    if (out.rule == nullptr) {
        return Result<void>::Success();
    }

    if (auto collected = CollectPins(context, *out.found.type,
                                     out.found.node->properties.bytes.View(), out.pins);
        !collected) {
        return collected;
    }

    out.first = out.found.type->pins.Size();
    out.count = static_cast<uint32>((out.pins.Size() - out.first) / out.rule->pinsPerEntry);
    return Result<void>::Success();
}

// 배열에서 뺄 원소가 없다는 뜻이다. 끝에 하나를 더한다.
constexpr usize AddsEntry = IndexNone;

Result<void> WriteEntryNames(NodePropertyReader& reader, StringView field, usize removed,
                             Allocator& allocator, NodePropertyWriter& writer) noexcept {
    Array<StringView> names(allocator);
    if (auto read = reader.ReadTextArray(field, names); !read) {
        return read;
    }

    const Result<void> edited =
        removed == AddsEntry ? names.TryPushBack(StringView()) : names.TryRemoveAt(removed);
    return edited ? writer.WriteTextArray(field, names.View())
                  : Result<void>::Failure(edited.Error());
}

Result<void> WriteEntryLayers(NodePropertyReader& reader, StringView field, usize removed,
                              Allocator& allocator, NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<AnimationPoseLayer>::Schema();
    auto layers = reader.OpenStructArray(field, schema);
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    Array<Array<uint8>> records(allocator);
    const usize count = layers.Value().Count() + (removed == AddsEntry ? 1 : 0);
    for (usize index = 0; index < count; ++index) {
        if (index == removed) {
            continue;
        }

        NodePropertyWriter layer(allocator, schema);
        if (index < layers.Value().Count()) {
            auto element = layers.Value().Element(index);
            if (!element) {
                return Result<void>::Failure(element.Error());
            }

            if (auto copied = layer.CopyFieldsExcept(element.Value(), Span<const StringView>());
                !copied) {
                return copied;
            }
        }

        auto bytes = layer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        if (auto pushed = records.TryPushBack(Move(bytes.Value())); !pushed) {
            return pushed;
        }
    }

    return writer.WriteRecordArray(field, schema, records.View());
}

// removed번째 묶음을 뺀(AddsEntry면 끝에 하나를 더한) 속성을 노드에 넣는 명령이다.
Result<void> WriteEntries(const AnimationGraphNodeContext& context, const Entries& entries,
                          usize removed, GraphCommandList& out) noexcept {
    const AnimationNodeType& type = *entries.found.type;
    const StringView field = entries.rule->field;
    auto reader = OpenAnimationNodeProperties(type, entries.found.node->properties.bytes.View(),
                                              context.allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    NodePropertyWriter writer(context.allocator, type.properties());
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), Span<const StringView>(&field, 1));
        !copied) {
        return copied;
    }

    Result<void> written = Result<void>::Success();
    switch (entries.rule->storage) {
    case EntryStorage::Count:
        written = writer.WriteInteger(field, removed == AddsEntry ? int64{entries.count} + 1
                                                                  : int64{entries.count} - 1);
        break;
    case EntryStorage::Names:
        written = WriteEntryNames(reader.Value(), field, removed, context.allocator, writer);
        break;
    case EntryStorage::Layers:
        written = WriteEntryLayers(reader.Value(), field, removed, context.allocator, writer);
        break;
    }

    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    return bytes ? out.SetNodeProperties(entries.found.graph->id, entries.found.node->id,
                                         bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

// to의 선과 값을 from의 것으로 바꾼다. from이 없으면 비운다. 새 선을 먼저 잇고 옛 선은 다음 차례에
// 끊는다. 반대쪽이 고아 핀이면 마지막 선이 끊길 때 핀이 사라지기 때문이다.
Result<void> MovePin(const Entries& entries, const NamedPin& to, const NamedPin* from,
                     GraphCommandList& out) noexcept {
    const Graph& graph = *entries.found.graph;
    const GraphNode& node = *entries.found.node;
    for (const GraphEdge& edge : graph.edges) {
        if (!Touches(edge, node.id, to.key, to.isInput)) {
            continue;
        }

        if (auto cut = out.Disconnect(graph.id, edge); !cut) {
            return cut;
        }
    }

    for (usize index = 0; from != nullptr && index < graph.edges.Size(); ++index) {
        GraphEdge moved = graph.edges[index];
        if (!Touches(moved, node.id, from->key, from->isInput)) {
            continue;
        }

        (to.isInput ? moved.toPin : moved.fromPin) = to.key;
        if (auto connected = out.InsertEdge(graph.id, moved); !connected) {
            return connected;
        }
    }

    const nodegraph::PinValueEntry* const value =
        from != nullptr ? FindValue(node, from->key) : nullptr;
    if (value != nullptr) {
        return out.SetInputDefault(graph.id, node.id, to.key, value->value.bytes.View());
    }

    return FindValue(node, to.key) != nullptr ? out.ResetInputDefault(graph.id, node.id, to.key)
                                              : Result<void>::Success();
}

} // namespace animation_graph_input_entries

Result<AnimationInputEntries>
ReadAnimationInputEntries(const AnimationGraphNodeContext& context,
                          const AnimationGraphMemberNode& place) noexcept {
    animation_graph_input_entries::Entries entries(context.allocator);
    if (auto read = ReadEntries(context, place, entries); !read) {
        return Result<AnimationInputEntries>::Failure(read.Error());
    }

    if (entries.rule == nullptr) {
        return Result<AnimationInputEntries>::Success(AnimationInputEntries{});
    }

    return Result<AnimationInputEntries>::Success(
        AnimationInputEntries{.kind = entries.rule->kind,
                              .count = entries.count,
                              .minimum = entries.rule->minimum,
                              .maximum = entries.rule->maximum});
}

Result<Optional<uint32>> FindAnimationInputEntry(const AnimationGraphNodeContext& context,
                                                 const AnimationGraphMemberNode& place,
                                                 Name pin) noexcept {
    using Found = Result<Optional<uint32>>;
    animation_graph_input_entries::Entries entries(context.allocator);
    if (auto read = ReadEntries(context, place, entries); !read) {
        return Found::Failure(read.Error());
    }

    for (usize index = entries.first; entries.rule != nullptr && index < entries.pins.Size();
         ++index) {
        if (entries.pins[index].key == pin) {
            return Found::Success(Optional<uint32>(
                static_cast<uint32>((index - entries.first) / entries.rule->pinsPerEntry)));
        }
    }

    return Found::Success(Optional<uint32>());
}

Result<void> AddAnimationInputEntry(const AnimationGraphNodeContext& context,
                                    const AnimationGraphMemberNode& place,
                                    nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_input_entries;
    Entries entries(context.allocator);
    if (auto read = ReadEntries(context, place, entries); !read) {
        return read;
    }

    if (entries.rule == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return entries.count < entries.rule->maximum
               ? WriteEntries(context, entries, AddsEntry, out)
               : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> RemoveAnimationInputEntry(const AnimationGraphNodeContext& context,
                                       const AnimationGraphMemberNode& place, uint32 index,
                                       nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_input_entries;
    Entries entries(context.allocator);
    if (auto read = ReadEntries(context, place, entries); !read) {
        return read;
    }

    if (entries.rule == nullptr || entries.count <= entries.rule->minimum) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (index >= entries.count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 entry = index; entry < entries.count; ++entry) {
        for (uint32 slot = 0; slot < entries.rule->pinsPerEntry; ++slot) {
            const NamedPin* const next =
                entry + 1 < entries.count ? &entries.Pin(entry + 1, slot) : nullptr;
            if (auto moved = MovePin(entries, entries.Pin(entry, slot), next, out); !moved) {
                return moved;
            }
        }
    }

    return WriteEntries(context, entries, index, out);
}

} // namespace rocks
