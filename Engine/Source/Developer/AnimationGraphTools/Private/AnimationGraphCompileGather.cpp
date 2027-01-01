#include "AnimationGraphCompilation.h"

#include "AnimationGraphPlacement.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Graph/StrongComponents.h>
#include <NodeGraph/NodePropertyReader.h>

// 출력에서 입력을 따라 내려가며 쓰는 노드를 모은다.
namespace rocks {

namespace {

StringView PlacementMessage(const AnimationNodeType& type) noexcept {
    if (type.kind == AnimationNodeKind::InputPose) {
        return "An input pose can only be used in the main graph. Save the pose to use it in a "
               "state";
    }

    switch (type.placement) {
    case AnimationNodePlacement::Conditions:
        return "The node can only be used in a transition condition";
    case AnimationNodePlacement::Transitions:
        return "The node can only be used in a transition graph";
    case AnimationNodePlacement::Anywhere:
    case AnimationNodePlacement::PoseInputs:
        break;
    }

    return "The node cannot be used in this graph";
}

} // namespace

Result<void> AnimationGraphCompilation::Gather() noexcept {
    if (auto reached = Reach(output_); !reached) {
        return reached;
    }

    for (usize at = 0; at < reached_.Size(); ++at) {
        const uint32 index = reached_[at];
        if (auto opened = Open(index); !opened) {
            return opened;
        }

        if (nodes_[index].type == nullptr) {
            continue;
        }

        if (auto opened = OpenInputs(index); !opened) {
            return opened;
        }

        if (KindOf(index) == AnimationNodeKind::StateMachine) {
            if (auto opened = OpenMachine(index); !opened) {
                return opened;
            }
        }

        for (const Input& input : InputsOf(index)) {
            if (input.source == None) {
                continue;
            }

            if (auto reached = Reach(input.source); !reached) {
                return reached;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::Reach(uint32 index) noexcept {
    if (nodes_[index].reached) {
        return Result<void>::Success();
    }

    nodes_[index].reached = true;
    return reached_.TryPushBack(uint32(index));
}

Result<void> AnimationGraphCompilation::Open(uint32 index) noexcept {
    Node& node = nodes_[index];
    if (node.opened) {
        return Result<void>::Success();
    }

    node.opened = true;
    const AnimationNodeType* type = input_.catalog.Find(node.graph->type);
    const AnimationGraphRole role = scopes_[node.scope].role;
    if (type == nullptr) {
        if (input_.registry.IsCommonType(node.graph->type)) {
            if (!CanPlaceCommonNodes(role)) {
                return Report(Code::NodeNotAllowed, index, Name(),
                              "Reroute nodes and collapsed graphs cannot be used in a state "
                              "machine");
            }

            return Report(Code::CollapsedInvalid, index, Name(),
                          "The collapsed graph of this node is missing");
        }

        auto key = names_.Acquire(node.graph->type);
        return key ? ReportFormat(Code::UnknownNodeType, index, Name(),
                                  "The node type '{}' is not registered", key.Value().View())
                   : Result<void>::Failure(key.Error());
    }

    if (node.graph->typeSchemaVersion != type->version) {
        return ReportFormat(Code::NodeVersionMismatch, index, Name(),
                            "The node has version {}, but this build uses version {}",
                            node.graph->typeSchemaVersion, type->version);
    }

    if (!CanPlaceAnimationNode(role, *type)) {
        return Report(Code::NodeNotAllowed, index, Name(), PlacementMessage(*type));
    }

    if (type->properties != nullptr) {
        auto properties = OpenAnimationNodeProperties(*type, PropertiesOf(index), allocator_);
        if (!properties) {
            return ReportUnless(properties.Error(), Code::InvalidProperties, index, Name(),
                                "The node properties cannot be read");
        }
    }

    AnimationNodePinList pins(allocator_);
    if (auto collected = CollectAnimationNodePins(*type, PropertiesOf(index), allocator_, pins);
        !collected) {
        return ReportUnless(collected.Error(), Code::InvalidProperties, index, Name(),
                            "The node properties do not describe valid pins");
    }

    node.pins.first = static_cast<uint32>(pins_.Size());
    for (const AnimationNodePin& pin : pins.View()) {
        auto name = names_.TryIntern(pin.key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = pins_.TryPushBack(Pin{pin, name.Value()}); !pushed) {
            return pushed;
        }
    }

    node.pins.count = static_cast<uint32>(pins_.Size()) - node.pins.first;
    node.type = type;
    return pinTexts_.TryPushBack(Move(pins));
}

Result<void> AnimationGraphCompilation::OpenInputs(uint32 index) noexcept {
    Node& node = nodes_[index];
    const Span<const nodegraph::GraphEdge* const> edges =
        incoming_.View().Slice(node.edges.first, node.edges.count);
    node.inputs.first = static_cast<uint32>(inputs_.Size());
    uint32 connected = 0;
    for (uint32 at = 0; at < node.pins.count; ++at) {
        const Pin& pin = PinsOf(index)[at];
        if (!pin.type.input) {
            continue;
        }

        // 구조 핀의 간선은 OpenMachine이 읽는다.
        const bool structural = IsAnimationStructuralPin(pin.type.type);
        Input input;
        input.pin = at;
        for (const nodegraph::GraphEdge* edge : edges) {
            if (!(edge->toPin == pin.name)) {
                continue;
            }

            ++connected;
            if (structural) {
                continue;
            }

            if (auto followed = FollowEdge(*edge, input); !followed) {
                return followed;
            }
        }

        if (structural) {
            continue;
        }

        if (auto pushed = inputs_.TryPushBack(input); !pushed) {
            return pushed;
        }
    }

    if (node.type->kind == AnimationNodeKind::UsePose) {
        if (auto opened = OpenSavedPoseInput(index); !opened) {
            return opened;
        }
    }

    node.inputs.count = static_cast<uint32>(inputs_.Size()) - node.inputs.first;
    if (connected == edges.Size()) {
        return Result<void>::Success();
    }

    for (const nodegraph::GraphEdge* edge : edges) {
        bool found = false;
        for (const Pin& pin : PinsOf(index)) {
            found = found || (pin.type.input && pin.name == edge->toPin);
        }

        if (found) {
            continue;
        }

        if (auto reported = Report(Code::RetainedPinConnected, index, edge->toPin,
                                   "The pin no longer exists. Disconnect it");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::OpenSavedPoseInput(uint32 index) noexcept {
    const Node& node = nodes_[index];
    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the saved pose cannot be read");
    }

    if (text.Value().IsEmpty()) {
        return Report(Code::UnknownSavedPose, index, Name(), "No saved pose is selected");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const uint32* saved = savedPoses_.Find(name.Value());
    if (saved == nullptr) {
        return ReportFormat(Code::UnknownSavedPose, index, Name(),
                            "The graph has no saved pose named '{}'", text.Value());
    }

    // 이 그래프이거나 그 바깥의 것만 읽는다. 다른 상태나 전이의 것은 그것이 쉬는 동안 멈춰 있다.
    uint32 scope = node.scope;
    while (scope != nodes_[*saved].scope) {
        const uint32 owner = scopes_[scope].owner;
        if (owner == None) {
            return ReportFormat(Code::SavedPoseOutOfReach, index, Name(),
                                "The saved pose '{}' belongs to another state or transition",
                                text.Value());
        }

        scope = nodes_[owner].scope;
    }

    ++nodes_[*saved].readers;
    Input input;
    input.source = *saved;
    return inputs_.TryPushBack(input);
}

// 간선이 나르는 값이나 자세를 주는 노드를 찾는다. 재경유는 지나간다.
Result<void> AnimationGraphCompilation::FollowEdge(const nodegraph::GraphEdge& edge,
                                                   Input& out) noexcept {
    const uint32 from = IndexOf(edge.fromNode);
    if (from == None) {
        // 불변식(GI1)이 막는다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!IsReroute(nodes_[from])) {
        out.source = from;
        out.sourcePin = edge.fromPin;
        return Result<void>::Success();
    }

    auto end = FindRerouteEnd(from);
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    const RerouteEnd& found = rerouteEnds_[end.Value()];
    out.source = found.source;
    out.sourcePin = found.sourcePin;
    out.rerouteValue = found.value;
    out.dangling = found.dangling;
    return Result<void>::Success();
}

// 사슬의 끝을 찾아 지나온 재경유에 모두 적는다. 여러 노드가 사슬 하나를 함께 써도 한 번만 걷는다.
Result<uint32> AnimationGraphCompilation::FindRerouteEnd(uint32 index) noexcept {
    RerouteEnd end;
    uint32 last = index;
    const auto isOpen = [&](uint32 each) noexcept {
        return IsReroute(nodes_[each]) && nodes_[each].rerouteEnd == None &&
               nodes_[each].edges.count != 0;
    };
    for (usize step = 0; isOpen(last) && step <= nodes_.Size(); ++step) {
        const nodegraph::GraphEdge& edge = *incoming_[nodes_[last].edges.first];
        end.sourcePin = edge.fromPin;
        last = IndexOf(edge.fromNode);
        if (last == None) {
            // 불변식(GI1)이 막는다.
            return Result<uint32>::Failure(ErrorCode::CorruptData);
        }
    }

    const Node& node = nodes_[last];
    uint32 found = node.rerouteEnd;
    if (found == None) {
        if (!IsReroute(node)) {
            end.source = last;
        } else if (node.edges.count == 0) {
            end.dangling = true;
            if (!node.graph->inputDefaults.IsEmpty()) {
                end.value = node.graph->inputDefaults[0].value.bytes.View();
            }
        } else if (auto reported = ReportRerouteCycle(last); !reported) {
            // 접힌 그래프를 편 뒤에만 생긴다. 편집한 그래프 하나 안에서는 불변식(GI10)이 막는다.
            return Result<uint32>::Failure(reported.Error());
        }

        found = static_cast<uint32>(rerouteEnds_.Size());
        if (auto pushed = rerouteEnds_.TryPushBack(end); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    uint32 each = index;
    while (isOpen(each)) {
        nodes_[each].rerouteEnd = found;
        each = IndexOf(incoming_[nodes_[each].edges.first]->fromNode);
    }

    if (IsReroute(nodes_[each])) {
        nodes_[each].rerouteEnd = found;
    }

    return Result<uint32>::Success(found);
}

// last는 재경유로만 이어진 고리 위에 있다.
Result<void> AnimationGraphCompilation::ReportRerouteCycle(uint32 last) noexcept {
    uint32 index = last;
    do {
        if (auto reported =
                Report(Code::Cycle, index, Name(), "Reroute nodes are connected in a loop");
            !reported) {
            return reported;
        }

        index = IndexOf(incoming_[nodes_[index].edges.first]->fromNode);
    } while (index != last);

    return Result<void>::Success();
}

// 고리 위의 노드 모두에 알린다. 고리에 이어지기만 한 노드에는 알리지 않는다. 조건과 전이 그래프의
// 결과도 reached_에 들어 있다.
Result<void> AnimationGraphCompilation::CheckCycles() noexcept {
    const auto count = static_cast<uint32>(nodes_.Size());
    Array<uint32> first(allocator_);
    Array<uint32> targets(allocator_);
    if (auto reserved = first.TryReserve(count + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = targets.TryReserve(inputs_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto pushed = first.TryPushBack(static_cast<uint32>(targets.Size())); !pushed) {
            return pushed;
        }

        for (const Input& input : InputsOf(index)) {
            if (input.source == None) {
                continue;
            }

            if (auto pushed = targets.TryPushBack(uint32(input.source)); !pushed) {
                return pushed;
            }
        }
    }

    if (auto pushed = first.TryPushBack(static_cast<uint32>(targets.Size())); !pushed) {
        return pushed;
    }

    auto found = algo::ForEachStrongComponent(
        allocator_, count, first.View(), targets.View(),
        [this](Span<const uint32> members, bool cyclic) noexcept -> Result<void> {
            if (cyclic) {
                MarkCycle(members);
            }

            return Result<void>::Success();
        });
    if (!found) {
        return found;
    }

    for (const uint32 index : reached_) {
        const Node& node = nodes_[index];
        if (node.cycle == CycleKind::None) {
            continue;
        }

        const bool isSaved = node.cycle == CycleKind::SavedPose;
        StringView message = "The nodes are connected in a loop";
        if (isSaved) {
            message = KindOf(index) == AnimationNodeKind::UsePose
                          ? StringView("The saved pose uses itself, directly or through other "
                                       "nodes")
                          : StringView("The node is in a loop that goes through a saved pose");
        }

        if (auto reported =
                Report(isSaved ? Code::SavedPoseCycle : Code::Cycle, index, Name(), message);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

void AnimationGraphCompilation::MarkCycle(Span<const uint32> members) noexcept {
    CycleKind kind = CycleKind::Nodes;
    for (const uint32 index : members) {
        if (KindOf(index) == AnimationNodeKind::UsePose) {
            kind = CycleKind::SavedPose;
        }
    }

    for (const uint32 index : members) {
        nodes_[index].cycle = kind;
    }
}

} // namespace rocks
