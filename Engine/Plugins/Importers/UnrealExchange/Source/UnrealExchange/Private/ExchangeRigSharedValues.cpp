#include "ExchangeRigSharedValues.h"

#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"

namespace rocks::exchange_detail {

Result<void> ExchangeRigSharedValues::Apply() noexcept {
    auto done = CountReaders();
    done = done ? FindGroups() : Move(done);
    for (usize index = 0; index < groups_.Size() && done; ++index) {
        if (groups_[index].needsVariable) {
            done = MakeVariable(groups_[index]);
        }
    }

    done = done ? WriteComputed() : Move(done);
    return done ? PlacePending() : Move(done);
}

uint32 ExchangeRigSharedValues::NodeOf(uint32 pin) const noexcept {
    // 노드의 핀은 이어져 있고 노드의 차례로 늘어서 있다.
    const Span<const ExchangeRigSourceNode> nodes = assembly_.source_.Nodes();
    usize low = 0;
    usize high = nodes.Size();
    while (high - low > 1) {
        const usize middle = low + (high - low) / 2;
        if (nodes[middle].firstPin <= pin) {
            low = middle;
        } else {
            high = middle;
        }
    }

    return static_cast<uint32>(low);
}

Result<void> ExchangeRigSharedValues::CountReaders() noexcept {
    const ExchangeRigGraphSource& source = assembly_.source_;
    for (usize index = 0; index < source.Pins().Size(); ++index) {
        if (auto added = readers_.TryPushBack(0); !added) {
            return added;
        }
    }

    for (const ExchangeRigSourceGraph& graph : source.Graphs()) {
        for (const ExchangeRigSourceLink& link : source.LinksOf(graph)) {
            ++readers_[link.from.pin];
        }
    }

    return Result<void>::Success();
}

bool ExchangeRigSharedValues::RepeatsInside(uint32 node, uint32 source) const noexcept {
    const ExchangeRigExecutionOrder& order = assembly_.order_;
    if (order.Where(source) != source) {
        // 값 노드는 쓰는 자리에서 다시 셈한다.
        return false;
    }

    const uint32 outer =
        IsExchangeRigLoop(assembly_.source_.Nodes()[source]) ? source : order.Loop(source);
    uint32 loop = order.Loop(node);
    if (loop == outer) {
        return false;
    }

    while (loop != ExchangeRigNone) {
        loop = order.Loop(loop);
        if (loop == outer) {
            return true;
        }
    }

    return false;
}

ExchangeRigSharedValues::Root
ExchangeRigSharedValues::FindRoot(uint32 pin, uint32 node, bool& needsVariable) const noexcept {
    const ExchangeRigGraphSource& source = assembly_.source_;
    uint32 current = pin;
    for (usize step = 0; step < source.Pins().Size(); ++step) {
        const ExchangeRigPinPlace* from = nullptr;
        for (const uint32 link : source.LinksInto(current)) {
            if (source.Link(link).to.path.IsEmpty()) {
                from = &source.Link(link).from;
            }
        }

        if (from == nullptr) {
            return {RootKind::Own, current};
        }

        if (!from->path.IsEmpty()) {
            return {RootKind::Part, from->pin};
        }

        const ExchangeRigSourceNode& giver = source.Nodes()[from->node];
        if (giver.kind == ExchangeRigNodeKind::Variable) {
            return {RootKind::Variable, from->pin};
        }

        needsVariable = needsVariable || readers_[from->pin] > 1 || RepeatsInside(node, from->node);
        current = from->pin;
        if (giver.kind != ExchangeRigNodeKind::Reroute &&
            source.Pins()[current].direction != ExchangeRigPinDirection::IO) {
            return {RootKind::Output, current};
        }
    }

    // 깨진 문서의 고리다.
    return {RootKind::Part, pin};
}

Result<void> ExchangeRigSharedValues::AddPin(uint32 pin, uint32 node) noexcept {
    bool needsVariable = false;
    for (const ExchangeRigAssembly::Computed& computed : assembly_.computed_) {
        needsVariable = needsVariable || computed.pin == pin;
    }

    Root root = FindRoot(pin, node, needsVariable);
    if (root.kind == RootKind::Part) {
        if (auto kept = assembly_.copied_.TryPushBack(node); !kept) {
            return kept;
        }

        root = {RootKind::Own, pin};
    }

    if (root.kind == RootKind::Own && root.pin == pin && !needsVariable && !byRoot_.Contains(pin)) {
        // 뒤에서 이 핀을 뿌리로 삼는 노드가 있으면 그때 묶음을 만든다.
        return Result<void>::Success();
    }

    uint32 index = static_cast<uint32>(groups_.Size());
    if (const uint32* const found = byRoot_.Find(root.pin)) {
        index = *found;
    } else {
        Group group(assembly_.allocator_);
        group.root = root;
        const auto inserted = byRoot_.Insert(root.pin, index);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (auto added = groups_.TryPushBack(Move(group)); !added) {
            return added;
        }
    }

    Group& group = groups_[index];
    group.needsVariable = root.kind != RootKind::Variable && (group.needsVariable || needsVariable);
    return group.pins.TryPushBack(pin);
}

Result<void> ExchangeRigSharedValues::FindGroups() noexcept {
    const ExchangeRigGraphSource& source = assembly_.source_;
    for (uint32 node = 0; node < source.Nodes().Size(); ++node) {
        const ExchangeRigSourceNode& item = source.Nodes()[node];
        for (uint32 pin = item.firstPin; pin < item.firstPin + item.pinCount; ++pin) {
            // 규칙이 출력의 식을 정한 입출력 핀만 본다.
            const ExchangeRigSourcePin& candidate = source.Pins()[pin];
            if (candidate.isExecute || candidate.direction != ExchangeRigPinDirection::IO ||
                assembly_.outputs_[pin] == ExchangeRigNone) {
                continue;
            }

            if (auto added = AddPin(pin, node); !added) {
                return added;
            }
        }
    }

    for (const Group& group : groups_) {
        if (group.root.kind != RootKind::Variable && !group.needsVariable) {
            continue;
        }

        for (const uint32 pin : group.pins) {
            assembly_.sharesInput_[pin] = pin != group.root.pin;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::AddSetters(uint32 owner, uint32 value, Span<const Name> names,
                                                 Span<const ExchangeRigTypeRef> cells,
                                                 Array<uint32>& out) noexcept {
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto made = ExchangeRigVariables::AddNode(
            assembly_.draft_, ControlRigSetVariableNodeKey, names[cell],
            assembly_.expressions_.PinTypeOf(cells[cell]));
        const auto target = made ? assembly_.draft_.Port(made.Value(), "Value")
                                 : Result<ExchangeRigPort>::Failure(made.Error());
        const auto part = target ? assembly_.expressions_.Cell(value, cell)
                                 : Result<uint32>::Failure(target.Error());
        if (!part) {
            return Result<void>::Failure(part.Error());
        }

        ExchangeRigAssembly::Placement placement;
        placement.node = owner;
        placement.expression = part.Value();
        placement.target = target.Value();
        auto kept = assembly_.placements_.TryPushBack(placement);
        kept = kept ? out.TryPushBack(made.Value()) : Move(kept);
        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::MakeVariable(Group& group) noexcept {
    const ExchangeRigGraphSource& source = assembly_.source_;
    const uint32 root = group.root.pin;
    const uint32 owner = NodeOf(root);
    assembly_.Begin(owner);
    ExchangeRigTypeRef type;
    Array<ExchangeRigTypeRef> cells(assembly_.allocator_);
    const auto isKnown = ExchangeRigTypeRef::Read(source.Pins()[root].json, type)
                             ? assembly_.types_.CellTypes(type, cells)
                             : Result<bool>::Success(false);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    if (!isKnown.Value()) {
        return assembly_.Fail(ExchangeRigNodeProblem::Type,
                              "Rocks rigs have no value of the type of its pins");
    }

    // 자신이 뿌리인 계산한 핀은 자기 입력에서 시작한다.
    bool isComputed = false;
    for (const ExchangeRigAssembly::Computed& computed : assembly_.computed_) {
        isComputed = isComputed || computed.pin == root;
    }

    const auto raw = isComputed ? assembly_.ReadInput(root, StringView(), 0)
                                : assembly_.ReadOutput({owner, root, StringView()}, 0);
    if (!raw) {
        return Result<void>::Failure(raw.Error());
    }

    Array<uint32> getters(assembly_.allocator_);
    for (const ExchangeRigTypeRef& cell : cells) {
        const nodegraph::PinTypeId pinType = assembly_.expressions_.PinTypeOf(cell);
        const auto name = assembly_.variables_.AddHidden(assembly_.draft_, assembly_.Node().name,
                                                         source.Pins()[root].name, pinType);
        const auto getter =
            name ? ExchangeRigVariables::AddNode(assembly_.draft_, ControlRigGetVariableNodeKey,
                                                 name.Value(), pinType)
                 : Result<uint32>::Failure(name.Error());
        const auto value = getter ? assembly_.Value(getter.Value(), "Value", cell, true)
                                  : Result<uint32>::Failure(getter.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        auto kept = group.names.TryPushBack(name.Value());
        kept = kept ? getters.TryPushBack(value.Value()) : Move(kept);
        if (!kept) {
            return kept;
        }
    }

    // 실행 노드의 출력은 그 노드 바로 뒤에서, 값 노드의 것은 처음 쓰는 자리의 앞에서 담는다. 쓰는
    // 자리가 여러 이벤트에 있으면 고치는 노드마다 담는다.
    Array<uint32> places(assembly_.allocator_);
    const uint32 where = assembly_.order_.Where(owner);
    const bool isBefore = where != owner || isComputed;
    if (where != ExchangeRigNone) {
        if (auto kept = places.TryPushBack(where); !kept) {
            return kept;
        }
    } else {
        for (const uint32 pin : group.pins) {
            if (auto kept = places.TryPushBack(NodeOf(pin)); !kept) {
                return kept;
            }
        }
    }

    for (const uint32 place : places) {
        Array<uint32> setters(assembly_.allocator_);
        if (auto added = AddSetters(owner, raw.Value(), group.names.View(), cells.View(), setters);
            !added) {
            return added;
        }

        for (const uint32 setter : setters) {
            if (auto kept = pending_.TryPushBack(Pending{place, setter, isBefore}); !kept) {
                return kept;
            }
        }
    }

    const auto value = assembly_.expressions_.Compose(type, getters.View());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    assembly_.outputs_[root] = value.Value();
    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::WriteComputed() noexcept {
    for (const ExchangeRigAssembly::Computed& computed : assembly_.computed_) {
        const Group* group = nullptr;
        for (const Group& candidate : groups_) {
            group = candidate.pins.Contains(computed.pin) ? &candidate : group;
        }

        if (group == nullptr) {
            continue;
        }

        assembly_.Begin(computed.node);
        ExchangeRigTypeRef type;
        Array<ExchangeRigTypeRef> cells(assembly_.allocator_);
        (void)ExchangeRigTypeRef::Read(assembly_.source_.Pins()[computed.pin].json, type);
        const auto isKnown = assembly_.types_.CellTypes(type, cells);
        if (!isKnown) {
            return Result<void>::Failure(isKnown.Error());
        }

        Array<Name> names(assembly_.allocator_);
        if (group->root.kind == RootKind::Variable) {
            const ExchangeRigSourceNode& getter =
                assembly_.source_.Nodes()[NodeOf(group->root.pin)];
            StringView text;
            (void)ReadString(Member(getter.json, "variable"), text);
            const auto name = assembly_.draft_.Catalog().Names().TryIntern(text);
            if (name) {
                for (const ControlRigVariable& variable : assembly_.variables_.Find(name.Value())) {
                    if (auto kept = names.TryPushBack(variable.name); !kept) {
                        return kept;
                    }
                }
            }
        } else if (auto kept = names.TryAppend(group->names.View()); !kept) {
            return kept;
        }

        if (names.IsEmpty() || names.Size() != cells.Size()) {
            // 변수나 타입을 옮기지 못했다. 그 까닭은 이미 적었다.
            continue;
        }

        Array<uint32> setters(assembly_.allocator_);
        auto done =
            AddSetters(computed.node, computed.expression, names.View(), cells.View(), setters);
        done = done ? assembly_.Chain(setters.View()) : Move(done);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::PlacePending() noexcept {
    for (const Pending& pending : pending_) {
        ExchangeRigPort place = assembly_.entries_[pending.node];
        if (!pending.isBefore) {
            assembly_.Begin(pending.node);
            const ExchangeRigPort* const exit = assembly_.exits_.Find(
                ExchangeRigAssembly::ExitKey(assembly_.FindExecutePin(true), ExchangeRigNone));
            place = exit != nullptr ? *exit : ExchangeRigPort{};
        }

        if (place.node == ExchangeRigNone) {
            // 자리의 노드를 옮기지 못했다.
            continue;
        }

        if (auto kept = assembly_.inserts_.TryPushBack(
                ExchangeRigAssembly::Insert{place, pending.made, pending.isBefore});
            !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
