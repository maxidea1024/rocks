#include "AnimationCallPins.h"
#include "AnimationNodePinEdits.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 부르는 노드의 핀을 서명과 고른 파라미터에 맞춘다(Docs/Design/AnimationGraph 24.8.1절).
namespace rocks {

namespace animation_graph_call_edits {

using namespace animation_graph_node_edits;
using nodegraph::GraphCommandList;

// 노드의 핀을 바꾸는 편집 하나다.
struct PinEdit {
    Located found;
    // 바꾼 뒤의 속성이다. changesProperties가 거짓이면 명령으로 쓰지 않는다. 지금과 같거나 부르는
    // 쪽이 쓴다.
    Span<const uint8> properties;
    bool changesProperties = true;
    // 바꾼 뒤의 핀에 없는 고아 핀도 지운다.
    bool removesRetained = false;
    // 없어지는 핀의 선과 값을 문서가 고아 핀으로 남기게 둔다. 타입이 바뀌는 핀은 그대로 정리한다.
    bool keepsMissing = false;
};

// 고아 핀이 pin으로 되살아날 수 있는지다. 문서는 키와 방향만 보고 되살리므로, 타입이 다른 핀이나
// 값을 둘 수 없는 핀에 옛 선과 값이 붙지 않게 여기서 가린다.
bool CanReturn(const nodegraph::RetainedPin& retained, const NamedPin& pin) noexcept {
    return (retained.direction == nodegraph::PinDirection::Input) == pin.isInput &&
           retained.lastType == static_cast<nodegraph::PinTypeId>(pin.type);
}

// pins에 키와 방향이 같은 핀이 있는지다. 타입은 보지 않는다.
bool HasKey(Span<const NamedPin> pins, const NamedPin& pin) noexcept {
    const NamedPin* const found = FindPin(pins, pin.key);
    return found != nullptr && found->isInput == pin.isInput;
}

bool TouchesAny(const GraphEdge& edge, Guid node, Span<const NamedPin> pins) noexcept {
    for (const NamedPin& pin : pins) {
        if (Touches(edge, node, pin.key, pin.isInput)) {
            return true;
        }
    }

    return false;
}

// after의 핀으로 되살아날 수 없는 고아 핀을 지우고 out에 모은다. 문서에서 그 선도 함께 빠진다.
Result<void> DropRetained(const PinEdit& edit, Span<const NamedPin> after, Array<NamedPin>& dropped,
                          GraphCommandList& out) noexcept {
    const GraphNode& node = *edit.found.node;
    for (const nodegraph::RetainedPin& retained : node.retainedPins) {
        const NamedPin* const pin = FindPin(after, retained.key);
        if (pin != nullptr ? CanReturn(retained, *pin) : !edit.removesRetained) {
            continue;
        }

        const NamedPin entry{.key = retained.key,
                             .isInput = retained.direction == nodegraph::PinDirection::Input};
        if (auto pushed = dropped.TryPushBack(entry); !pushed) {
            return pushed;
        }

        if (auto removed = out.RemoveRetainedPin(edit.found.graph->id, node.id, retained.key);
            !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

// 없어지거나 타입이 바뀌는 핀의 선을 끊고 값을 지운 뒤 속성을 바꾼다. 되살아날 수 없는 고아 핀은
// 먼저 지운다.
Result<AnimationPinChange> EditPins(const AnimationGraphNodeContext& context, const PinEdit& edit,
                                    GraphCommandList& out) noexcept {
    using Edited = Result<AnimationPinChange>;
    const Graph& graph = *edit.found.graph;
    const GraphNode& node = *edit.found.node;
    Array<NamedPin> before(context.allocator);
    Array<NamedPin> after(context.allocator);
    if (auto read = CollectPins(context, *edit.found.type, node.properties.bytes.View(), before);
        !read) {
        return Edited::Failure(read.Error());
    }

    if (auto read = CollectPins(context, *edit.found.type, edit.properties, after); !read) {
        return Edited::Failure(read.Error());
    }

    Array<NamedPin> dropped(context.allocator);
    if (auto removed = DropRetained(edit, after.View(), dropped, out); !removed) {
        return Edited::Failure(removed.Error());
    }

    Array<NamedPin> gone(context.allocator);
    for (const NamedPin& pin : before) {
        if (HasSamePin(after.View(), pin) || (edit.keepsMissing && !HasKey(after.View(), pin))) {
            continue;
        }

        if (auto pushed = gone.TryPushBack(pin); !pushed) {
            return Edited::Failure(pushed.Error());
        }
    }

    AnimationPinChange change{.isChanged = edit.changesProperties || !dropped.IsEmpty()};
    for (const GraphEdge& edge : graph.edges) {
        // 지운 고아 핀의 선은 이미 빠졌다. 다시 끊으면 실패한다.
        const bool isRemoved = TouchesAny(edge, node.id, dropped.View());
        if (!isRemoved && !TouchesAny(edge, node.id, gone.View())) {
            continue;
        }

        ++change.lostConnections;
        if (isRemoved) {
            continue;
        }

        if (auto cut = out.Disconnect(graph.id, edge); !cut) {
            return Edited::Failure(cut.Error());
        }
    }

    for (const NamedPin& pin : gone) {
        if (!pin.isInput || FindValue(node, pin.key) == nullptr) {
            continue;
        }

        if (auto reset = out.ResetInputDefault(graph.id, node.id, pin.key); !reset) {
            return Edited::Failure(reset.Error());
        }
    }

    if (edit.changesProperties) {
        if (auto written = out.SetNodeProperties(graph.id, node.id, edit.properties); !written) {
            return Edited::Failure(written.Error());
        }
    }

    return Edited::Success(change);
}

// 부르는 노드와 그 파라미터 핀이다.
struct CallNode {
    explicit CallNode(Allocator& allocator) noexcept : pins(allocator), parameters(allocator) {
    }

    Located found;
    Array<NamedPin> pins;
    Array<AnimationCallValue> parameters;
};

Result<void> ReadCall(const AnimationGraphNodeContext& context,
                      const AnimationGraphMemberNode& place, CallNode& out) noexcept {
    auto found = Locate(context, place);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    out.found = found.Value();
    if (out.found.type->kind != AnimationNodeKind::CallGraph) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const uint8> properties = out.found.node->properties.bytes.View();
    if (auto read = CollectPins(context, *out.found.type, properties, out.pins); !read) {
        return read;
    }

    auto reader = OpenAnimationNodeProperties(*out.found.type, properties, context.allocator);
    return reader ? ReadAnimationCallParameters(reader.Value(), context.names, out.parameters)
                  : Result<void>::Failure(reader.Error());
}

// 서명의 index번째 파라미터를 노드의 핀으로 낼 수 있는지다. 이름이 겹치는 것은 앞의 것만 핀이 된다.
// 노드가 아직 옛 입력 pose를 갖고 있으면 그 이름도 뺀다. 핀을 맞춘 뒤에 낼 수 있다.
bool CanBePin(const CallNode& call, const AnimationGraphSignature& signature,
              usize index) noexcept {
    const Name name = signature.parameters[index].name;
    const NamedPin* const pin = FindPin(call.pins.View(), name);
    const bool isTaken =
        signature.inputs.Contains(name) || (pin != nullptr && pin->type == AnimationPinType::Pose);
    return !name.IsNone() && !isTaken &&
           FindAnimationCallParameter(signature.parameters.View(), name) ==
               &signature.parameters[index];
}

bool AreSameParameters(Span<const AnimationCallValue> left,
                       Span<const AnimationCallValue> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index].name == right[index].name && left[index].type == right[index].type;
    }

    return same;
}

bool Lists(Span<const Name> names, Name name) noexcept {
    for (const Name each : names) {
        if (each == name) {
            return true;
        }
    }

    return false;
}

// 지금 핀인 파라미터에 names를 더하거나 뺀 이름을 out에 모은다.
Result<void> CollectShown(const CallNode& call, Span<const Name> names, bool isPin,
                          Array<Name>& out) noexcept {
    for (const AnimationCallValue& current : call.parameters) {
        if (!isPin && Lists(names, current.name)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(current.name); !pushed) {
            return pushed;
        }
    }

    for (const Name name : names) {
        if (!isPin || Lists(out.View(), name)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// shown을 signature의 순서로 out에 놓는다. 서명에 없는 것은 노드의 순서로 뒤에 둔다.
Result<void> OrderParameters(const CallNode& call, const AnimationGraphSignature& signature,
                             Span<const Name> shown, Array<AnimationCallValue>& out) noexcept {
    for (usize index = 0; index < signature.parameters.Size(); ++index) {
        const AnimationCallValue& parameter = signature.parameters[index];
        if (!CanBePin(call, signature, index) || !Lists(shown, parameter.name)) {
            continue;
        }

        const AnimationCallValue* const current =
            FindAnimationCallParameter(call.parameters.View(), parameter.name);
        if (auto pushed = out.TryPushBack(current != nullptr ? *current : parameter); !pushed) {
            return pushed;
        }
    }

    for (const AnimationCallValue& current : call.parameters) {
        if (!Lists(shown, current.name) ||
            FindAnimationCallParameter(out.View(), current.name) != nullptr) {
            continue;
        }

        if (auto pushed = out.TryPushBack(current); !pushed) {
            return pushed;
        }
    }

    for (const Name name : shown) {
        if (FindAnimationCallParameter(out.View(), name) == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_call_edits

Result<AnimationPinChange> BuildAnimationCallSync(const AnimationGraphNodeContext& context,
                                                  const AnimationGraphMemberNode& place,
                                                  const AnimationGraphSignature& signature,
                                                  nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_call_edits;
    using Synced = Result<AnimationPinChange>;
    auto found = Locate(context, place);
    if (!found) {
        return Synced::Failure(found.Error());
    }

    const GraphNode& node = *found.Value().node;
    Array<uint8> properties(context.allocator);
    auto changed = SyncAnimationCallPins(node, context.catalog, signature, context.names,
                                         context.allocator, properties);
    if (!changed) {
        return Synced::Failure(changed.Error());
    }

    return EditPins(context,
                    {.found = found.Value(),
                     .properties = properties.View(),
                     .changesProperties = changed.Value(),
                     .removesRetained = true},
                    out);
}

Result<uint32> BuildAnimationCallGraphChange(const AnimationGraphNodeContext& context,
                                             const AnimationGraphMemberNode& place,
                                             const AnimationGraphSignature& signature,
                                             Array<uint8>& properties,
                                             nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_call_edits;
    using Changed = Result<uint32>;
    auto found = Locate(context, place);
    if (!found) {
        return Changed::Failure(found.Error());
    }

    // 핀을 맞추는 함수는 노드를 받는다. 새 속성을 가진 사본을 준다.
    GraphNode changed(context.allocator);
    if (auto copied = nodegraph::CloneGraphNode(*found.Value().node, changed); !copied) {
        return Changed::Failure(copied.Error());
    }

    changed.properties.bytes.Clear();
    if (auto copied = changed.properties.bytes.TryAppend(properties.View()); !copied) {
        return Changed::Failure(copied.Error());
    }

    Array<uint8> synced(context.allocator);
    if (auto done = SyncAnimationCallPins(changed, context.catalog, signature, context.names,
                                          context.allocator, synced);
        !done) {
        return Changed::Failure(done.Error());
    }

    auto edited = EditPins(context,
                           {.found = found.Value(),
                            .properties = synced.View(),
                            .changesProperties = false,
                            .keepsMissing = true},
                           out);
    if (!edited) {
        return Changed::Failure(edited.Error());
    }

    properties = Move(synced);
    return Changed::Success(edited.Value().lostConnections);
}

Result<void> CollectAnimationCallParameters(const AnimationGraphNodeContext& context,
                                            const AnimationGraphMemberNode& place,
                                            const AnimationGraphSignature& signature,
                                            Array<AnimationCallParameterChoice>& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_call_edits;
    out.Clear();
    CallNode call(context.allocator);
    if (auto read = ReadCall(context, place, call); !read) {
        return read;
    }

    for (usize index = 0; index < signature.parameters.Size(); ++index) {
        if (!CanBePin(call, signature, index)) {
            continue;
        }

        const AnimationCallValue& parameter = signature.parameters[index];
        const bool isPin =
            FindAnimationCallParameter(call.parameters.View(), parameter.name) != nullptr;
        if (auto pushed = out.TryPushBack(
                AnimationCallParameterChoice{parameter.name, parameter.type, isPin});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<AnimationPinChange> BuildAnimationCallParameters(const AnimationGraphNodeContext& context,
                                                        const AnimationGraphMemberNode& place,
                                                        const AnimationGraphSignature& signature,
                                                        Span<const Name> names, bool isPin,
                                                        nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_node_edits;
    using namespace animation_graph_call_edits;
    using Built = Result<AnimationPinChange>;
    CallNode call(context.allocator);
    if (auto read = ReadCall(context, place, call); !read) {
        return Built::Failure(read.Error());
    }

    Array<Name> shown(context.allocator);
    if (auto collected = CollectShown(call, names, isPin, shown); !collected) {
        return Built::Failure(collected.Error());
    }

    Array<AnimationCallValue> parameters(context.allocator);
    if (auto ordered = OrderParameters(call, signature, shown.View(), parameters); !ordered) {
        return Built::Failure(ordered.Error());
    }

    if (AreSameParameters(call.parameters.View(), parameters.View())) {
        return Built::Success(AnimationPinChange{});
    }

    const AnimationNodeType& type = *call.found.type;
    auto reader = OpenAnimationNodeProperties(type, call.found.node->properties.bytes.View(),
                                              context.allocator);
    if (!reader) {
        return Built::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(context.allocator, type.properties());
    const StringView replaced = AnimationCallParametersField;
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), Span<const StringView>(&replaced, 1));
        !copied) {
        return Built::Failure(copied.Error());
    }

    if (auto written = WriteAnimationCallParameters(writer, parameters, context.names); !written) {
        return Built::Failure(written.Error());
    }

    auto properties = writer.Finish();
    if (!properties) {
        return Built::Failure(properties.Error());
    }

    return EditPins(context, {.found = call.found, .properties = properties.Value().View()}, out);
}

} // namespace rocks
