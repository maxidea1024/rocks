#include "AnimationGraphPlacement.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphDiagnosticCode.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Containers/Array.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 연결 판정과 새 그래프의 기본 노드다(Docs/Design/AnimationGraph 13.8절).
namespace rocks {

namespace {

// 번호는 AnimationPinType의 값이다.
constexpr nodegraph::PinTypeInfo AnimationPinTypeInfos[] = {
    {"Bool"}, {"Int"}, {"Float"}, {"Vec2"}, {"Vec3"}, {"Name"}, {"Pose"}, {"State"}, {"Transition"},
};
static_assert(sizeof(AnimationPinTypeInfos) / sizeof(AnimationPinTypeInfos[0]) ==
                  AnimationPinTypeCount,
              "every animation pin type needs a name");

const nodegraph::PinTypeTable AnimationPinTypes{
    Span<const nodegraph::PinTypeInfo>(AnimationPinTypeInfos)};

constexpr auto PosePinType = static_cast<nodegraph::PinTypeId>(AnimationPinType::Pose);

// 재경유 노드들이 나르는 것이다.
struct RerouteTraffic {
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    // 이어진 핀의 타입이 서로 다르다.
    bool mixed = false;
    // 갈라진 재경유가 있다.
    bool forked = false;

    void Add(nodegraph::PinTypeId other) noexcept {
        if (other == nodegraph::UnresolvedPinType) {
            return;
        }

        mixed = mixed || (type != nodegraph::UnresolvedPinType && type != other);
        type = other;
    }
};

// 재경유를 따라 위나 아래로 가며 나르는 타입을 구한다. 모든 함수의 오류는 할당 실패와 핀을 모으는
// 오류다.
class RerouteWalker {
public:
    RerouteWalker(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                  Allocator& scratch) noexcept
        : view_(view), graph_(graph), edges_(scratch), pending_(scratch), pins_(scratch) {
    }

    bool IsReroute(Guid node) const noexcept {
        const nodegraph::GraphNode* found = view_.FindNode(graph_, node);
        return found != nullptr && view_.Registry().IsReroute(found->type);
    }

    // node로 들어오는 것이다. node 자신의 갈라짐은 세지 않는다.
    Result<void> WalkUp(Guid node, RerouteTraffic& out) noexcept {
        // 재경유의 순환은 문서의 불변식이 막는다. 노드의 수로 한 번 더 막는다.
        for (usize step = 0; step < graph_.nodes.Size(); ++step) {
            const Span<const nodegraph::GraphEdge> into = view_.EdgesInto(graph_, node);
            if (into.IsEmpty()) {
                return Result<void>::Success();
            }

            const nodegraph::GraphEdge& edge = into[0];
            if (!IsReroute(edge.fromNode)) {
                return AddPin(edge.fromNode, edge.fromPin, out);
            }

            node = edge.fromNode;
            if (auto counted = CountOutputs(node, out); !counted) {
                return counted;
            }
        }

        return Result<void>::Success();
    }

    // node에서 나가는 것이다. node 자신의 갈라짐도 센다.
    Result<void> WalkDown(Guid node, RerouteTraffic& out) noexcept {
        pending_.Clear();
        if (auto pushed = pending_.TryPushBack(node); !pushed) {
            return pushed;
        }

        for (usize index = 0; index < pending_.Size() && index <= graph_.nodes.Size(); ++index) {
            if (auto counted = CountOutputs(pending_[index], out); !counted) {
                return counted;
            }

            for (const nodegraph::GraphEdge& edge : edges_) {
                if (auto followed = IsReroute(edge.toNode) ? pending_.TryPushBack(edge.toNode)
                                                           : AddPin(edge.toNode, edge.toPin, out);
                    !followed) {
                    return followed;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    // edges_에 node에서 나가는 간선을 남긴다.
    Result<void> CountOutputs(Guid node, RerouteTraffic& out) noexcept {
        if (auto collected = view_.CollectEdgesFrom(graph_, node, Name(), edges_); !collected) {
            return collected;
        }

        out.forked = out.forked || edges_.Size() > 1;
        return Result<void>::Success();
    }

    Result<void> AddPin(Guid node, Name pin, RerouteTraffic& out) noexcept {
        const nodegraph::GraphNode* found = view_.FindNode(graph_, node);
        if (found == nullptr) {
            return Result<void>::Success();
        }

        if (auto collected = view_.CollectPins(graph_, *found, pins_); !collected) {
            // 모르는 노드의 핀은 타입을 알 수 없다. 컴파일이 그 노드를 진단한다.
            return collected.Error() == ErrorCode::NotFound
                       ? Result<void>::Success()
                       : Result<void>::Failure(collected.Error());
        }

        if (const nodegraph::PinDescriptor* descriptor = pins_.Find(pin)) {
            out.Add(descriptor->type);
        }

        return Result<void>::Success();
    }

    const nodegraph::GraphReadView& view_;
    const nodegraph::Graph& graph_;
    Array<nodegraph::GraphEdge> edges_;
    Array<Guid> pending_;
    nodegraph::PinList pins_;
};

nodegraph::ConnectVerdict DenyConnect(AnimationGraphDiagnosticCode reason) noexcept {
    nodegraph::ConnectVerdict verdict;
    verdict.reasonCode = static_cast<uint32>(reason);
    return verdict;
}

bool IsStructuralPin(const nodegraph::PinDescriptor& pin) noexcept {
    return pin.kind == nodegraph::PinKind::Structural;
}

// 상태 기계의 구조 핀을 잇는 판정이다(16.3절). 순환을 허용한다. transitionType은 전이 노드의
// 종류다.
nodegraph::ConnectVerdict ConnectStructure(const nodegraph::ConnectQuery& query,
                                           Name transitionType) noexcept {
    using Code = AnimationGraphDiagnosticCode;
    if (!IsStructuralPin(*query.fromPin) || !IsStructuralPin(*query.toPin)) {
        return DenyConnect(Code::TypeMismatch);
    }

    const bool fromState =
        query.fromPin->type == static_cast<nodegraph::PinTypeId>(AnimationPinType::State);
    // 전이의 출발은 하나만 받고, 상태에는 여럿이 들어온다.
    const bool intoTransition = query.toPin->maxEdges != nodegraph::UnlimitedEdges;
    nodegraph::ConnectVerdict verdict;
    if (fromState && intoTransition) {
        verdict.action = query.toEdgeCount > 0 ? nodegraph::ConnectAction::MakeReplacingInput
                                               : nodegraph::ConnectAction::Make;
        return verdict;
    }

    if (intoTransition) {
        return DenyConnect(Code::TransitionToTransition);
    }

    if (!fromState) {
        verdict.action = query.fromEdgeCount > 0 ? nodegraph::ConnectAction::MakeReplacingOutput
                                                 : nodegraph::ConnectAction::Make;
        return verdict;
    }

    if (query.from.node == query.to.node) {
        return DenyConnect(Code::StateToItself);
    }

    verdict.action = nodegraph::ConnectAction::MakeWithConversion;
    verdict.conversionNodeType = transitionType;
    return verdict;
}

// 새 그래프에 드는 노드와 그 자리다.
struct DefaultNode {
    StringView key;
    float x = 0.0f;
    float y = 0.0f;
};

constexpr DefaultNode PoseGraphNodes[] = {{AnimationOutputNodeKey}};
constexpr DefaultNode MachineGraphNodes[] = {{AnimationStateEntryNodeKey}};
constexpr DefaultNode ConditionGraphNodes[] = {{AnimationConditionOutputNodeKey}};
// 두 상태의 자세가 결과의 왼쪽에 위아래로 놓인다.
constexpr DefaultNode TransitionGraphNodes[] = {
    {AnimationOutputNodeKey},
    {AnimationTransitionSourceNodeKey, -400.0f, -80.0f},
    {AnimationTransitionTargetNodeKey, -400.0f, 80.0f},
};

// 모르는 역할이면 비어 있다.
Span<const DefaultNode> DefaultNodesOf(AnimationGraphRole role) noexcept {
    switch (role) {
    case AnimationGraphRole::Main:
    case AnimationGraphRole::State:
        return PoseGraphNodes;
    case AnimationGraphRole::StateMachine:
        return MachineGraphNodes;
    case AnimationGraphRole::Condition:
        return ConditionGraphNodes;
    case AnimationGraphRole::Transition:
        return TransitionGraphNodes;
    }

    return {};
}

} // namespace

Name AnimationGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& AnimationGraphSchema::PinTypes() const noexcept {
    return AnimationPinTypes;
}

nodegraph::ConnectVerdict
AnimationGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                                 const nodegraph::ConnectQuery& query) const noexcept {
    using Code = AnimationGraphDiagnosticCode;
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr) {
        return DenyConnect(Code::None);
    }

    if (IsStructuralPin(*query.fromPin) || IsStructuralPin(*query.toPin)) {
        return ConnectStructure(query, catalog_.FindName(AnimationStateTransitionNodeKey));
    }

    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle || cycle.Value()) {
        return DenyConnect(cycle ? Code::Cycle : Code::None);
    }

    RerouteWalker walker(view, *query.graph, scratch_);
    RerouteTraffic from{.type = query.fromPin->type};
    if (walker.IsReroute(query.from.node)) {
        if (!walker.WalkUp(query.from.node, from)) {
            return DenyConnect(Code::None);
        }

        // 들어오는 것이 없으면 이미 이어진 곳이 타입을 정한다. 자기의 갈라짐은 자세면 바꿔 이으므로
        // 보지 않는다.
        if (from.type == nodegraph::UnresolvedPinType) {
            RerouteTraffic down;
            if (!walker.WalkDown(query.from.node, down)) {
                return DenyConnect(Code::None);
            }

            from.type = down.type;
            from.mixed = down.mixed;
        }
    }

    // 받는 쪽의 위는 바꿔 이을 간선이라 보지 않는다.
    RerouteTraffic to{.type = query.toPin->type};
    if (walker.IsReroute(query.to.node) && !walker.WalkDown(query.to.node, to)) {
        return DenyConnect(Code::None);
    }

    if (from.mixed || to.mixed) {
        return DenyConnect(Code::TypeMismatch);
    }

    const bool known =
        from.type != nodegraph::UnresolvedPinType && to.type != nodegraph::UnresolvedPinType;
    if (known && from.type != to.type) {
        const Name conversion =
            from.type < AnimationPinTypeCount && to.type < AnimationPinTypeCount
                ? catalog_.ConversionType(static_cast<AnimationPinType>(from.type),
                                          static_cast<AnimationPinType>(to.type))
                : Name();
        if (conversion.IsNone()) {
            return DenyConnect(Code::TypeMismatch);
        }

        nodegraph::ConnectVerdict verdict;
        verdict.action = nodegraph::ConnectAction::MakeWithConversion;
        verdict.conversionNodeType = conversion;
        return verdict;
    }

    const bool pose = from.type == PosePinType || to.type == PosePinType;
    if (pose && (from.forked || to.forked)) {
        return DenyConnect(Code::PoseOutputShared);
    }

    const bool replaceInput = query.toEdgeCount >= query.toPin->maxEdges;
    const bool replaceOutput = pose && query.fromEdgeCount > 0;
    nodegraph::ConnectVerdict verdict;
    if (replaceInput && replaceOutput) {
        verdict.action = nodegraph::ConnectAction::MakeReplacingBoth;
    } else if (replaceInput) {
        verdict.action = nodegraph::ConnectAction::MakeReplacingInput;
    } else {
        verdict.action = replaceOutput ? nodegraph::ConnectAction::MakeReplacingOutput
                                       : nodegraph::ConnectAction::Make;
    }

    return verdict;
}

StringView AnimationGraphSchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<AnimationGraphDiagnosticCode>(reasonCode)) {
    case AnimationGraphDiagnosticCode::Cycle:
        return "The connection would create a loop";
    case AnimationGraphDiagnosticCode::TypeMismatch:
        return "The pin types do not match";
    case AnimationGraphDiagnosticCode::PoseOutputShared:
        return "A pose can only go to one place. Save the pose to use it more than once";
    case AnimationGraphDiagnosticCode::StateToItself:
        return "A state cannot connect to itself. Use a state alias to draw this transition";
    case AnimationGraphDiagnosticCode::TransitionToTransition:
        return "A transition can only lead to a state";
    default:
        return StringView();
    }
}

Result<void>
AnimationGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                         nodegraph::GraphIdSource& ids,
                                         nodegraph::GraphCommandList& out) const noexcept {
    if (role == nodegraph::GraphRole::Collapsed) {
        return Result<void>::Success();
    }

    const Span<const DefaultNode> defaults = DefaultNodesOf(
        role == nodegraph::GraphRole::Main ? AnimationGraphRole::Main
                                           : static_cast<AnimationGraphRole>(domainRole));
    if (defaults.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const DefaultNode& entry : defaults) {
        const Name type = catalog_.FindName(entry.key);
        const AnimationNodeType* created = catalog_.Find(type);
        if (created == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto id = ids.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        nodegraph::GraphNode node(scratch_);
        node.id = id.Value();
        node.type = type;
        node.typeSchemaVersion = created->version;
        nodegraph::NodeLayout layout(scratch_);
        layout.node = node.id;
        layout.position = Vec2{entry.x, entry.y};
        if (auto added = out.AddNode(graph, node, layout); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphSchema::CanPlaceNode(const nodegraph::Graph& context,
                                        const nodegraph::NodeTypeDescriptor& type) const noexcept {
    const auto role = AnimationRoleOf(context);
    if (!role.HasValue()) {
        return false;
    }

    const AnimationNodeType* placed = catalog_.Find(type.type);
    return placed != nullptr ? CanPlaceAnimationNode(role.Value(), *placed)
                             : CanPlaceCommonNodes(role.Value());
}

} // namespace rocks
