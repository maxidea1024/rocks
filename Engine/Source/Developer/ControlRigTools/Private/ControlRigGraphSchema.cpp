#include "ControlRigAnyResolver.h"
#include "ControlRigGraphLinks.h"
#include "ControlRigNodeBuilder.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigGraphSchema.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 연결 판정과 새 문서의 노드다(Docs/Design/ControlRig 8.4절).
namespace rocks {

namespace {

using Code = ControlRigDiagnosticCode;

// 이으려는 연결 하나를 판정한다. 재경유는 지나서 실제 핀끼리 본다.
class ConnectionCheck {
public:
    ConnectionCheck(const nodegraph::GraphReadView& view, const nodegraph::ConnectQuery& query,
                    const ControlRigCatalog& catalog, Allocator& scratch) noexcept
        : view_(view), query_(query), catalog_(catalog), scratch_(scratch), targets_(scratch),
          pins_(scratch) {
        pending_ = ControlRigPendingEdge{query.from, query.to, false};
    }

    // 오류: 할당 실패.
    Result<Code> Run() noexcept {
        using Checked = Result<Code>;
        auto hasExecution = FindExecution();
        if (!hasExecution || hasExecution.Value() != Code::None) {
            return hasExecution;
        }

        pending_->replacesOutput = isExecution_;
        ControlRigGraphLinks links(view_, *query_.graph, pending_, scratch_);
        // 이은 뒤에 값이 오는 곳이다. 없으면 재경유가 아직 아무것에도 이어지지 않은 것이다.
        Optional<nodegraph::PinRef> source;
        if (links.IsReroute(query_.from.node)) {
            source = links.SourceOf({query_.from.node, Name()});
        } else {
            source = query_.from;
        }

        bool forked = false;
        targets_.Clear();
        if (auto found =
                links.TargetsOf(source.HasValue() ? *source : query_.from, targets_, forked);
            !found) {
            return Checked::Failure(found.Error());
        }

        if (isExecution_) {
            return Checked::Success(forked ? Code::ExecutionForked : Code::None);
        }

        if (!source.HasValue()) {
            return Checked::Success(Code::None);
        }

        auto from = PinTypeOf(*source);
        if (!from) {
            return Checked::Failure(from.Error());
        }

        for (const nodegraph::PinRef& target : targets_) {
            auto to = PinTypeOf(target);
            if (!to) {
                return Checked::Failure(to.Error());
            }

            auto connects = Connects(source->node, from.Value(), target.node, to.Value());
            if (!connects || !connects.Value()) {
                return connects ? Checked::Success(Code::TypeMismatch)
                                : Checked::Failure(connects.Error());
            }
        }

        return Checked::Success(Code::None);
    }

    bool IsExecution() const noexcept {
        return isExecution_;
    }

private:
    // 두 쪽에 이어진 핀들이 실행 핀인지 값 핀인지다. 섞여 있으면 ExecutionMismatch다.
    Result<Code> FindExecution() noexcept {
        using Found = Result<Code>;
        // 지금의 연결만 본다. 바꿔 이을 입력으로 들어오던 것은 보지 않는다.
        const Optional<ControlRigPendingEdge> none{};
        ControlRigGraphLinks links(view_, *query_.graph, none, scratch_);
        bool hasExecution = false;
        bool hasValue = false;
        const auto add = [&](nodegraph::PinTypeId type) noexcept {
            hasExecution = hasExecution || type == RigExecutionPinType;
            hasValue =
                hasValue || (type != RigExecutionPinType && type != nodegraph::UnresolvedPinType);
        };
        add(query_.fromPin->type);
        add(query_.toPin->type);
        targets_.Clear();
        bool forked = false;
        if (links.IsReroute(query_.from.node)) {
            const Optional<nodegraph::PinRef> source = links.SourceOf({query_.from.node, Name()});
            if (source.HasValue()) {
                if (auto pushed = targets_.TryPushBack(*source); !pushed) {
                    return Found::Failure(pushed.Error());
                }
            }

            if (auto found = links.TargetsOf(query_.from, targets_, forked); !found) {
                return Found::Failure(found.Error());
            }
        }

        if (links.IsReroute(query_.to.node)) {
            if (auto found = links.TargetsOf({query_.to.node, Name()}, targets_, forked); !found) {
                return Found::Failure(found.Error());
            }
        }

        for (const nodegraph::PinRef& pin : targets_) {
            auto type = PinTypeOf(pin);
            if (!type) {
                return Found::Failure(type.Error());
            }

            add(type.Value());
        }

        isExecution_ = hasExecution;
        return Found::Success(hasExecution && hasValue ? Code::ExecutionMismatch : Code::None);
    }

    // 모르는 핀이면 UnresolvedPinType이다. 컴파일이 그 노드를 진단한다.
    Result<nodegraph::PinTypeId> PinTypeOf(nodegraph::PinRef pin) noexcept {
        using Found = Result<nodegraph::PinTypeId>;
        // 화면이 아직 문서에 없는 노드의 핀을 물을 수 있다.
        if (pin.node == query_.from.node && pin.pin == query_.from.pin) {
            return Found::Success(nodegraph::PinTypeId(query_.fromPin->type));
        }

        if (pin.node == query_.to.node && pin.pin == query_.to.pin) {
            return Found::Success(nodegraph::PinTypeId(query_.toPin->type));
        }

        const nodegraph::GraphNode* node = view_.FindNode(*query_.graph, pin.node);
        if (node == nullptr) {
            return Found::Success(nodegraph::PinTypeId(nodegraph::UnresolvedPinType));
        }

        auto collected = view_.CollectPins(*query_.graph, *node, pins_);
        if (!collected && collected.Error() == ErrorCode::OutOfMemory) {
            return Found::Failure(collected.Error());
        }

        const nodegraph::PinDescriptor* found = collected ? pins_.Find(pin.pin) : nullptr;
        return Found::Success(
            nodegraph::PinTypeId(found != nullptr ? found->type : nodegraph::UnresolvedPinType));
    }

    Result<bool> Connects(Guid fromNode, nodegraph::PinTypeId from, Guid toNode,
                          nodegraph::PinTypeId to) const noexcept {
        if (from == nodegraph::UnresolvedPinType || to == nodegraph::UnresolvedPinType) {
            return Result<bool>::Success(true);
        }

        if (!IsRigAnyPinType(from) && !IsRigAnyPinType(to)) {
            return Result<bool>::Success(CanConnectRigPinTypes(from, to));
        }

        // 문서에 없는 노드는 끌어오는 핀에서 만드는 노드다. 받을 수 있는 타입인지만 본다.
        if (view_.FindNode(*query_.graph, fromNode) == nullptr ||
            view_.FindNode(*query_.graph, toNode) == nullptr) {
            return Result<bool>::Success(MayConnect(from, to));
        }

        // 접은 노드와 그래프의 경계에 있는 Any 핀은 건너편이 타입을 정한다. 컴파일러가 이어서 본다.
        const bool startsAtTo = IsRigAnyPinType(to) && IsCatalogNode(toNode);
        if (!startsAtTo && !(IsRigAnyPinType(from) && IsCatalogNode(fromNode))) {
            return Result<bool>::Success(MayConnect(from, to));
        }

        const Guid start = startsAtTo ? toNode : fromNode;

        ControlRigAnyType type(scratch_);
        if (auto resolved = ResolveControlRigAnyType(view_, *query_.graph, catalog_, start,
                                                     pending_, scratch_, type);
            !resolved) {
            return Result<bool>::Failure(resolved.Error());
        }

        return Result<bool>::Success(type.status != ControlRigAnyStatus::Conflict);
    }

    bool IsCatalogNode(Guid node) const noexcept {
        const nodegraph::GraphNode* const found = view_.FindNode(*query_.graph, node);
        return found != nullptr && catalog_.Find(found->type) != nullptr;
    }

    // 배열인지만 견준다. Any 핀은 배열을 받는 노드일 수 있어 넘어간다.
    static bool MayConnect(nodegraph::PinTypeId from, nodegraph::PinTypeId to) noexcept {
        return from == RigAnyPinType || to == RigAnyPinType ||
               IsRigArrayPinType(from) == IsRigArrayPinType(to);
    }

    const nodegraph::GraphReadView& view_;
    const nodegraph::ConnectQuery& query_;
    const ControlRigCatalog& catalog_;
    Allocator& scratch_;
    Optional<ControlRigPendingEdge> pending_;
    Array<nodegraph::PinRef> targets_;
    nodegraph::PinList pins_;
    bool isExecution_ = false;
};

nodegraph::ConnectVerdict DenyConnect(Code reason) noexcept {
    nodegraph::ConnectVerdict verdict;
    verdict.reasonCode = static_cast<uint32>(reason);
    return verdict;
}

} // namespace

Name ControlRigGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& ControlRigGraphSchema::PinTypes() const noexcept {
    return catalog_.PinTypes().Table();
}

nodegraph::ConnectVerdict
ControlRigGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                                  const nodegraph::ConnectQuery& query) const noexcept {
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr) {
        return DenyConnect(Code::None);
    }

    // 값과 실행을 가리지 않고 본다. 뒤에 도는 노드의 값은 앞에서 읽을 수 없다.
    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle || cycle.Value()) {
        return DenyConnect(cycle ? Code::Cycle : Code::None);
    }

    ConnectionCheck check(view, query, catalog_, scratch_);
    auto checked = check.Run();
    if (!checked || checked.Value() != Code::None) {
        return DenyConnect(checked ? checked.Value() : Code::None);
    }

    using Action = nodegraph::ConnectAction;
    const bool replacesInput = query.toEdgeCount >= query.toPin->maxEdges;
    const bool replacesOutput = check.IsExecution() && query.fromEdgeCount > 0;
    nodegraph::ConnectVerdict verdict;
    if (replacesInput) {
        verdict.action = replacesOutput ? Action::MakeReplacingBoth : Action::MakeReplacingInput;
    } else {
        verdict.action = replacesOutput ? Action::MakeReplacingOutput : Action::Make;
    }

    return verdict;
}

StringView ControlRigGraphSchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<Code>(reasonCode)) {
    case Code::Cycle:
        return "The connection would create a loop. Use a loop node to repeat";
    case Code::ExecutionMismatch:
        return "An execution pin only connects to an execution pin";
    case Code::ExecutionForked:
        return "An execution output can only go to one place. Use Sequence to run more than one";
    case Code::TypeMismatch:
        return "The pin types do not match";
    default:
        return StringView();
    }
}

Result<void>
ControlRigGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                          nodegraph::GraphIdSource& ids,
                                          nodegraph::GraphCommandList& out) const noexcept {
    ControlRigNodeBuilder builder(catalog_, graph, ids, scratch_, out);
    if (role == nodegraph::GraphRole::Main) {
        auto added = builder.Add(ControlRigForwardNodeKey, Vec2());
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (role != nodegraph::GraphRole::DomainDefined || domainRole != ControlRigFunctionGraphRole) {
        return Result<void>::Success();
    }

    auto input = builder.Add(ControlRigFunctionInputNodeKey, Vec2());
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    auto output =
        builder.Add(ControlRigFunctionOutputNodeKey, ControlRigNodeBuilder::OutputPosition);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    return builder.Connect(input.Value(), "Then", output.Value(), "Execute");
}

} // namespace rocks
