#include "ControlRigAnyResolver.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigPinType.h>

namespace rocks {

namespace {

// 묶음 밖으로 이어진 연결 하나다.
struct AnyConstraint {
    // 묶음의 번호다.
    uint32 member = 0;
    // 밖의 핀의 타입이다.
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    // 묶음의 핀이 배열의 Any 핀인지다.
    bool isArrayPin = false;
    // 값이 묶음으로 들어오는지다.
    bool isInput = false;
};

// 묶음 안의 두 핀을 이은 연결이다.
struct AnyLink {
    uint32 first = 0;
    uint32 second = 0;
    bool isFirstArrayPin = false;
    bool isSecondArrayPin = false;
};

class AnyResolver {
public:
    AnyResolver(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                const ControlRigCatalog& catalog, const Optional<ControlRigPendingEdge>& pending,
                Allocator& scratch, ControlRigAnyType& out) noexcept
        : view_(view), graph_(graph), catalog_(catalog), links_(view, graph, pending, scratch),
          constraints_(scratch), anyLinks_(scratch), ends_(scratch), pins_(scratch),
          otherPins_(scratch), out_(out) {
    }

    Result<void> Resolve(Guid start) noexcept {
        out_.members.Clear();
        out_.status = ControlRigAnyStatus::Unknown;
        out_.element = nodegraph::UnresolvedPinType;
        auto first = AddMember(start);
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        for (uint32 index = 0; index < out_.members.Size(); ++index) {
            if (auto visited = Visit(index); !visited) {
                return visited;
            }
        }

        if (!SettleArrays()) {
            out_.status = ControlRigAnyStatus::Conflict;
            return Result<void>::Success();
        }

        if (!constraints_.IsEmpty()) {
            Choose();
        }

        return Result<void>::Success();
    }

private:
    const ControlRigCatalogNode* TypeOf(Guid node) const noexcept {
        const nodegraph::GraphNode* found = view_.FindNode(graph_, node);
        return found != nullptr ? catalog_.Find(found->type) : nullptr;
    }

    Result<uint32> AddMember(Guid node) noexcept {
        for (usize index = 0; index < out_.members.Size(); ++index) {
            if (out_.members[index].node == node) {
                return Result<uint32>::Success(static_cast<uint32>(index));
            }
        }

        // 배열을 받지 않는 노드의 배열이 아닌 핀은 늘 값 하나다.
        const ControlRigCatalogNode* type = TypeOf(node);
        ControlRigAnyType::Member member;
        member.node = node;
        member.isArrayKnown = type == nullptr || !type->AnyAcceptsArrays();
        if (auto pushed = out_.members.TryPushBack(member); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(out_.members.Size() - 1));
    }

    // 핀을 알 수 없으면 비어 있다.
    Result<void> CollectPins(Guid node, nodegraph::PinList& out) const noexcept {
        out.Clear();
        const nodegraph::GraphNode* found = view_.FindNode(graph_, node);
        if (found == nullptr) {
            return Result<void>::Success();
        }

        auto collected = view_.CollectPins(graph_, *found, out);
        return !collected && collected.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(collected.Error())
                   : Result<void>::Success();
    }

    Result<void> Visit(uint32 member) noexcept {
        const Guid node = out_.members[member].node;
        if (auto collected = CollectPins(node, pins_); !collected) {
            return collected;
        }

        for (const nodegraph::PinDescriptor& pin : pins_.View()) {
            if (!IsRigAnyPinType(pin.type)) {
                continue;
            }

            const nodegraph::PinRef here{node, pin.key};
            const bool isArrayPin = pin.type == RigAnyArrayPinType;
            if (pin.direction == nodegraph::PinDirection::Input) {
                const Optional<nodegraph::PinRef> source = links_.SourceOf(here);
                if (source.HasValue()) {
                    if (auto added = AddEnd(member, isArrayPin, true, *source); !added) {
                        return added;
                    }
                }

                continue;
            }

            ends_.Clear();
            bool forked = false;
            if (auto found = links_.TargetsOf(here, ends_, forked); !found) {
                return found;
            }

            for (const nodegraph::PinRef& end : ends_) {
                if (auto added = AddEnd(member, isArrayPin, false, end); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddEnd(uint32 member, bool isArrayPin, bool isInput,
                        nodegraph::PinRef end) noexcept {
        if (auto collected = CollectPins(end.node, otherPins_); !collected) {
            return collected;
        }

        const nodegraph::PinDescriptor* pin = otherPins_.Find(end.pin);
        if (pin == nullptr) {
            return Result<void>::Success();
        }

        if (!IsRigAnyPinType(pin->type)) {
            return IsRigValuePinType(pin->type)
                       ? constraints_.TryPushBack({member, pin->type, isArrayPin, isInput})
                       : Result<void>::Success();
        }

        // 접힌 그래프의 경계는 노드의 목록에 없다.
        if (TypeOf(end.node) == nullptr) {
            return Result<void>::Success();
        }

        const bool isOtherArrayPin = pin->type == RigAnyArrayPinType;
        auto other = AddMember(end.node);
        return other ? anyLinks_.TryPushBack({member, other.Value(), isArrayPin, isOtherArrayPin})
                     : Result<void>::Failure(other.Error());
    }

    // member의 핀에 배열이 흐른다는 것을 적는다. 어긋나면 거짓이다.
    bool SetArray(uint32 index, bool isArrayPin, bool isArray, bool& changed) noexcept {
        ControlRigAnyType::Member& member = out_.members[index];
        if (isArrayPin) {
            return isArray;
        }

        if (member.isArrayKnown) {
            return member.isArray == isArray;
        }

        member.isArray = isArray;
        member.isArrayKnown = true;
        changed = true;
        return true;
    }

    // 배열인지를 연결을 따라 퍼뜨린다.
    bool SettleArrays() noexcept {
        bool changed = true;
        for (const AnyConstraint& each : constraints_) {
            if (!SetArray(each.member, each.isArrayPin, IsRigArrayPinType(each.type), changed)) {
                return false;
            }
        }

        // 한 번 돌 때마다 정해진 노드가 늘어나므로 노드의 수만큼이면 끝난다.
        while (changed) {
            changed = false;
            for (const AnyLink& link : anyLinks_) {
                const ControlRigAnyType::Member& first = out_.members[link.first];
                const ControlRigAnyType::Member& second = out_.members[link.second];
                const bool isFirstKnown = link.isFirstArrayPin || first.isArrayKnown;
                const bool isSecondKnown = link.isSecondArrayPin || second.isArrayKnown;
                if (isFirstKnown && !SetArray(link.second, link.isSecondArrayPin,
                                              link.isFirstArrayPin || first.isArray, changed)) {
                    return false;
                }

                if (isSecondKnown && !SetArray(link.first, link.isFirstArrayPin,
                                               link.isSecondArrayPin || second.isArray, changed)) {
                    return false;
                }
            }
        }

        return true;
    }

    // 모든 노드가 type을 받는지다.
    bool AcceptsType(RigValueType type) const noexcept {
        for (const ControlRigAnyType::Member& member : out_.members) {
            const ControlRigCatalogNode* node = TypeOf(member.node);
            bool accepts = false;
            if (node != nullptr) {
                for (const RigValueType each : node->AnyTypes()) {
                    accepts = accepts || each == type;
                }
            }

            if (!accepts) {
                return false;
            }
        }

        return true;
    }

    // 원소가 element일 때 바꾸지 않고 이어지는 연결의 수다. 잇지 못하는 것이 있으면 거짓이다.
    bool CountExact(nodegraph::PinTypeId element, uint32& exact) const noexcept {
        exact = 0;
        for (const AnyConstraint& each : constraints_) {
            const nodegraph::PinTypeId type = RigPinTypeAs(element, IsRigArrayPinType(each.type));
            if (!(each.isInput ? CanConnectRigPinTypes(each.type, type)
                               : CanConnectRigPinTypes(type, each.type))) {
                return false;
            }

            exact += each.type == type ? 1 : 0;
        }

        return true;
    }

    // 바꾸지 않는 연결이 가장 많은 타입을 고른다. 같으면 번호가 작은 것이다. Int와 Float가 섞이면
    // 수에 상관없이 Float다.
    void Choose() noexcept {
        out_.status = ControlRigAnyStatus::Conflict;
        uint32 best = 0;
        for (uint32 index = 0; index < RigValueTypeCount; ++index) {
            const auto type = static_cast<RigValueType>(index);
            if (!AcceptsType(type)) {
                continue;
            }

            // 열거형은 이어진 것 가운데 하나여야 하므로 첫 연결만 보면 된다.
            const nodegraph::PinTypeId element = type == RigValueType::Enum
                                                     ? RigPinTypeAs(constraints_[0].type, false)
                                                     : RigPinTypeOf(type, false);
            uint32 exact = 0;
            if (RigPinValueType(element) != type || !CountExact(element, exact)) {
                continue;
            }

            // 반복의 번호를 나눠 비율을 만드는 일이 흔하다. Int로 계산하면 0과 1만 나온다.
            const bool isWider =
                type == RigValueType::Float && RigPinValueType(out_.element) == RigValueType::Int;
            const bool isBetter = isWider ? exact > 0 || best == 0 : exact > best;
            if (out_.status == ControlRigAnyStatus::Resolved && !isBetter) {
                continue;
            }

            best = exact;
            out_.element = element;
            out_.status = ControlRigAnyStatus::Resolved;
        }
    }

    const nodegraph::GraphReadView& view_;
    const nodegraph::Graph& graph_;
    const ControlRigCatalog& catalog_;
    ControlRigGraphLinks links_;
    Array<AnyConstraint> constraints_;
    Array<AnyLink> anyLinks_;
    Array<nodegraph::PinRef> ends_;
    nodegraph::PinList pins_;
    nodegraph::PinList otherPins_;
    ControlRigAnyType& out_;
};

} // namespace

nodegraph::PinTypeId ControlRigAnyType::PinType(Guid node,
                                                nodegraph::PinTypeId pinType) const noexcept {
    if (status != ControlRigAnyStatus::Resolved) {
        return nodegraph::UnresolvedPinType;
    }

    bool isArray = pinType == RigAnyArrayPinType;
    for (const Member& member : members) {
        isArray = isArray || (member.node == node && member.isArray);
    }

    return RigPinTypeAs(element, isArray);
}

Result<void> ResolveControlRigAnyType(const nodegraph::GraphReadView& view,
                                      const nodegraph::Graph& graph,
                                      const ControlRigCatalog& catalog, Guid start,
                                      const Optional<ControlRigPendingEdge>& pending,
                                      Allocator& scratch, ControlRigAnyType& out) noexcept {
    AnyResolver resolver(view, graph, catalog, pending, scratch, out);
    return resolver.Resolve(start);
}

} // namespace rocks
