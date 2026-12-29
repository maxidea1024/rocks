#include "ExchangeRigSharedValues.h"

#include <Core/Move.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"

namespace rocks::exchange_detail {

Result<void> ExchangeRigSharedValues::Apply() noexcept {
    auto done = Prepare();
    done = done ? FindGroups() : Move(done);
    for (Group& group : groups_) {
        done = done && group.needsVariable ? MakeVariable(group) : Move(done);
    }

    for (Group& group : groups_) {
        done = done && !group.names.IsEmpty() ? FillVariable(group) : Move(done);
    }

    done = done ? WriteComputed() : Move(done);
    return done ? PlacePending() : Move(done);
}

Result<void> ExchangeRigSharedValues::Prepare() noexcept {
    const usize count = assembly_.source_.Pins().Size();
    for (usize pin = 0; pin < count; ++pin) {
        auto added = isComputed_.TryPushBack(false);
        added = added ? groupOf_.TryPushBack(ExchangeRigNone) : Move(added);
        added = added ? roots_.TryPushBack(Root{RootKind::Unknown, 0}) : Move(added);
        if (!added) {
            return added;
        }
    }

    for (const ExchangeRigAssembly::Computed& computed : assembly_.computed_) {
        isComputed_[computed.pin] = true;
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

const ExchangeRigPinPlace* ExchangeRigSharedValues::Giver(uint32 pin) const noexcept {
    // 핀 전체에 이은 것은 언제나 맨 앞이다.
    const Span<const uint32> links = assembly_.source_.LinksInto(pin);
    const ExchangeRigSourceLink* const first =
        links.IsEmpty() ? nullptr : &assembly_.source_.Link(links[0]);
    return first != nullptr && first->to.path.IsEmpty() ? &first->from : nullptr;
}

bool ExchangeRigSharedValues::IsVariablePart(const ExchangeRigPinPlace& place) const noexcept {
    const uint32 whole = assembly_.outputs_[place.pin];
    if (assembly_.source_.Nodes()[place.node].kind != ExchangeRigNodeKind::Variable ||
        whole == ExchangeRigNone) {
        return false;
    }

    const uint32 part = assembly_.expressions_.FindInside(whole, place.path);
    return part != ExchangeRigNone && assembly_.expressions_.IsLiveWhole(part);
}

ExchangeRigSharedValues::Root ExchangeRigSharedValues::FindRoot(uint32 pin, uint32 node,
                                                                bool& needsVariable) noexcept {
    const ExchangeRigGraphSource& source = assembly_.source_;
    // 출력의 식이 있는 입출력 핀은 자신도 묶음에 든다.
    const auto isEdited = [&](uint32 current) noexcept {
        return assembly_.outputs_[current] != ExchangeRigNone;
    };
    // 깨진 문서의 고리면 끝까지 찾지 못한다.
    Root root{RootKind::Part, pin};
    uint32 current = pin;
    bool isNear = true;
    for (usize step = 0; step < source.Pins().Size(); ++step) {
        if (isEdited(current) && roots_[current].kind != RootKind::Unknown) {
            root = roots_[current];
            break;
        }

        const ExchangeRigPinPlace* const from = Giver(current);
        if (from == nullptr) {
            root = {RootKind::Own, current};
            break;
        }

        if (!from->path.IsEmpty()) {
            root = {IsVariablePart(*from) ? RootKind::VariablePart : RootKind::Part, current};
            break;
        }

        const ExchangeRigSourceNode& giver = source.Nodes()[from->node];
        if (giver.kind == ExchangeRigNodeKind::Variable) {
            root = {RootKind::Variable, from->pin};
            break;
        }

        if (isNear) {
            needsVariable = needsVariable || assembly_.readerCounts_[from->pin] > 1 ||
                            RepeatsInside(node, from->node);
        }

        current = from->pin;
        isNear = isNear && !isEdited(current);
        if (giver.kind != ExchangeRigNodeKind::Reroute &&
            source.Pins()[current].direction != ExchangeRigPinDirection::IO) {
            root = {RootKind::Output, current};
            break;
        }
    }

    // 지나온 핀의 뿌리도 같다.
    uint32 passed = pin;
    while (roots_[passed].kind == RootKind::Unknown) {
        roots_[passed] = root;
        const ExchangeRigPinPlace* const from = Giver(passed);
        if (passed == root.pin || from == nullptr || !from->path.IsEmpty() ||
            from->pin == root.pin) {
            break;
        }

        passed = from->pin;
    }

    return root;
}

Result<void> ExchangeRigSharedValues::AddPin(uint32 pin, uint32 node) noexcept {
    bool needsVariable = isComputed_[pin];
    Root root = FindRoot(pin, node, needsVariable);
    if (root.kind == RootKind::VariablePart && !isComputed_[pin]) {
        assembly_.sharesInput_[pin] = true;
        return Result<void>::Success();
    }

    if (root.kind == RootKind::VariablePart || (root.kind == RootKind::Part && root.pin == pin)) {
        if (auto kept = assembly_.copied_.TryPushBack(node); !kept) {
            return kept;
        }

        root.pin = pin;
    }

    if (root.kind == RootKind::Part || root.kind == RootKind::VariablePart) {
        root.kind = RootKind::Own;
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
    groupOf_[pin] = index;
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

Result<void> ExchangeRigSharedValues::MakeVariable(Group& group) noexcept {
    const uint32 root = group.root.pin;
    const ExchangeRigSourcePin& pin = assembly_.source_.Pins()[root];
    assembly_.Begin(assembly_.source_.NodeOf(root));
    ExchangeRigTypeRef type;
    Array<ExchangeRigTypeRef> cells(assembly_.allocator_);
    const auto isKnown = ExchangeRigTypeRef::Read(pin.json, type)
                             ? assembly_.types_.CellTypes(type, cells)
                             : Result<bool>::Success(false);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    if (!isKnown.Value()) {
        return assembly_.Fail(ExchangeRigNodeProblem::Type,
                              "Rocks rigs have no value of the type of its pins");
    }

    Array<uint32> getters(assembly_.allocator_);
    for (const ExchangeRigTypeRef& cell : cells) {
        const auto name = assembly_.AddHidden(pin.name, cell);
        const auto value =
            name ? assembly_.ReadHidden(name.Value(), cell) : Result<uint32>::Failure(name.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        auto kept = group.names.TryPushBack(name.Value());
        kept = kept ? getters.TryPushBack(value.Value()) : Move(kept);
        if (!kept) {
            return kept;
        }
    }

    const auto value = assembly_.expressions_.Compose(type, getters.View());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    group.value = value.Value();
    group.previous = assembly_.outputs_[root];
    assembly_.outputs_[root] = group.value;
    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::FillVariable(Group& group) noexcept {
    const uint32 root = group.root.pin;
    const uint32 owner = assembly_.source_.NodeOf(root);
    assembly_.Begin(owner);
    ExchangeRigTypeRef type;
    Array<ExchangeRigTypeRef> cells(assembly_.allocator_);
    (void)ExchangeRigTypeRef::Read(assembly_.source_.Pins()[root].json, type);
    if (const auto isKnown = assembly_.types_.CellTypes(type, cells); !isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    // 자신이 뿌리인 계산한 핀은 자기 입력에서 시작한다. 그 밖에는 바꾸기 전의 출력이다.
    assembly_.outputs_[root] = group.previous;
    const auto raw = isComputed_[root] ? assembly_.ReadInput(root, StringView(), 0)
                                       : assembly_.ReadOutput({owner, root, StringView()}, 0);
    assembly_.outputs_[root] = group.value;
    if (!raw) {
        return Result<void>::Failure(raw.Error());
    }

    // 실행 노드의 출력은 그 노드 바로 뒤에서, 값 노드의 것은 처음 쓰는 자리의 앞에서 담는다. 여러
    // 이벤트가 쓰는 값 노드는 이벤트마다 다시 셈하므로 이벤트마다 한 번 담는다.
    Array<uint32> places(assembly_.allocator_);
    if (auto found = assembly_.order_.FindPlaces(owner, places); !found) {
        return found;
    }

    const bool isBefore = assembly_.order_.Where(owner) != owner || isComputed_[root];
    ExchangeRigAssembly::Placement value;
    value.node = owner;
    value.expression = raw.Value();
    for (const uint32 place : places) {
        Array<uint32> setters(assembly_.allocator_);
        auto done = assembly_.SetVariables(value, group.names.View(), cells.View(), false, setters);
        for (const uint32 setter : setters) {
            done = done ? pending_.TryPushBack(Pending{place, setter, isBefore}) : Move(done);
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::WriteComputed() noexcept {
    const Span<const ExchangeRigAssembly::Computed> all = assembly_.computed_.View();
    // 노드 하나의 핀들이다. 결과는 고치는 변수에서 셈하므로 모든 칸을 셈한 뒤에 적는다.
    Array<uint32> stages(assembly_.allocator_);
    Array<uint32> moves(assembly_.allocator_);
    for (usize index = 0; index < all.Size(); ++index) {
        const ExchangeRigAssembly::Computed& computed = all[index];
        const bool isFirst = index == 0 || all[index - 1].node != computed.node;
        const bool isLast = index + 1 == all.Size() || all[index + 1].node != computed.node;
        if (isFirst) {
            stages.Clear();
            moves.Clear();
        }

        auto done = WritePin(computed, !isFirst || !isLast, stages, moves);
        if (done && isLast) {
            assembly_.Begin(computed.node);
            done = stages.TryAppend(moves.View());
            done = done && !stages.IsEmpty() ? assembly_.ExtendChain(stages.View()) : Move(done);
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigSharedValues::WritePin(const ExchangeRigAssembly::Computed& computed,
                                               bool hasOthers, Array<uint32>& stages,
                                               Array<uint32>& moves) noexcept {
    if (groupOf_[computed.pin] == ExchangeRigNone) {
        return Result<void>::Success();
    }

    const Group& group = groups_[groupOf_[computed.pin]];
    assembly_.Begin(computed.node);
    ExchangeRigTypeRef type;
    Array<ExchangeRigTypeRef> cells(assembly_.allocator_);
    (void)ExchangeRigTypeRef::Read(assembly_.source_.Pins()[computed.pin].json, type);
    const auto isKnown = assembly_.types_.CellTypes(type, cells);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    Array<Name> names(assembly_.allocator_);
    bool isRig = false;
    if (group.root.kind == RootKind::Variable) {
        const uint32 getter = assembly_.source_.NodeOf(group.root.pin);
        const auto name = assembly_.draft_.Catalog().Names().TryIntern(
            assembly_.source_.Nodes()[getter].variable);
        if (name) {
            const uint32 function = assembly_.source_.VariableFunctionOf(getter);
            isRig = function == ExchangeRigNone;
            for (const ControlRigVariable& variable :
                 assembly_.variables_.Find(function, name.Value()).cells) {
                if (auto kept = names.TryPushBack(variable.name); !kept) {
                    return kept;
                }
            }
        }
    } else if (auto kept = names.TryAppend(group.names.View()); !kept) {
        return kept;
    }

    if (names.IsEmpty() || names.Size() != cells.Size()) {
        // 변수나 타입을 옮기지 못했다. 그 까닭은 이미 적었다.
        return Result<void>::Success();
    }

    const bool isStaged = hasOthers || cells.Size() > 1;
    Array<uint32> setters(assembly_.allocator_);
    ExchangeRigAssembly::Placement value;
    value.node = computed.node;
    value.expression = computed.expression;
    auto done = assembly_.SetVariables(value, names.View(), cells.View(), isStaged, setters, isRig);
    const usize stageCount = isStaged ? cells.Size() : 0;
    done = done ? stages.TryAppend(setters.View().Slice(0, stageCount)) : Move(done);
    return done ? moves.TryAppend(setters.View().Slice(stageCount, cells.Size())) : Move(done);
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
