#include "ControlRigLineOrder.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFlowKind.h>
#include <ControlRigTools/ControlRigFlowNodeType.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace {

usize KeyOf(const nodegraph::GraphNode& node) noexcept {
    return reinterpret_cast<usize>(&node);
}

} // namespace

Result<ControlRigGraphPin>
ControlRigLineOrder::PreviousOf(const ControlRigGraphPin& node) const noexcept {
    using Found = Result<ControlRigGraphPin>;
    auto input = trace_.ExecutionInputOf(node);
    if (!input) {
        return input.Error() == ErrorCode::OutOfMemory ? Move(input)
                                                       : Found::Success(ControlRigGraphPin());
    }

    ControlRigGraphPin last;
    return Found::Success(input.Value().IsNone() ? ControlRigGraphPin()
                                                 : trace_.SourceOf(input.Value(), last));
}

bool ControlRigLineOrder::IsStart(const nodegraph::GraphNode& node) const noexcept {
    const ControlRigCatalogNode* const type = catalog_.Find(node.type);
    return type != nullptr && type->flow != nullptr &&
           (IsControlRigEvent(type->flow->kind) ||
            type->flow->kind == ControlRigFlowKind::FunctionInput);
}

bool ControlRigLineOrder::IsConditional(const ControlRigGraphPin& pin) const noexcept {
    const ControlRigCatalogNode* const type = catalog_.Find(pin.node->type);
    if (type == nullptr || type->flow == nullptr) {
        return false;
    }

    switch (type->flow->kind) {
    case ControlRigFlowKind::Branch:
    case ControlRigFlowKind::Switch:
    case ControlRigFlowKind::ForLoop:
    case ControlRigFlowKind::ForEach: {
        auto completed = catalog_.Names().TryFind("Completed");
        return !completed || completed.Value() != pin.pin;
    }
    default:
        return false;
    }
}

Result<bool> ControlRigLineOrder::IsEarlier(const ControlRigGraphPin& left,
                                            Name right) const noexcept {
    nodegraph::PinList pins(path_.GetAllocator());
    if (auto collected = view_.CollectPins(*left.graph, *left.node, pins); !collected) {
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Result<bool>::Failure(collected.Error())
                   : Result<bool>::Success(false);
    }

    // 갈라지는 노드는 실행 출력을 핀의 차례로 돈다.
    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.key == left.pin || pin.key == right) {
            return Result<bool>::Success(pin.key == left.pin);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> ControlRigLineOrder::SetOrigin(const ControlRigGraphPin& execute) noexcept {
    steps_.Clear();
    orders_.Clear();
    isExecuted_ = false;
    if (auto added = steps_.Insert(KeyOf(*execute.node), Step{}); !added) {
        return Result<void>::Failure(added.Error());
    }

    ControlRigGraphPin last;
    ControlRigGraphPin previous = trace_.SourceOf(execute, last);
    Step step;
    step.isPrevious = true;
    while (!previous.IsNone()) {
        step.pin = previous.pin;
        step.isConditional = step.isConditional || IsConditional(previous);
        auto added = steps_.Insert(KeyOf(*previous.node), Step(step));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // 줄이 돌아오는 문서다.
        if (added.Value() == InsertOutcome::AlreadyPresent) {
            break;
        }

        step.isPrevious = false;
        isExecuted_ = IsStart(*previous.node);
        auto next = PreviousOf(previous);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        previous = next.Value();
    }

    return Result<void>::Success();
}

Result<ControlRigOrder> ControlRigLineOrder::OrderFrom(const ControlRigGraphPin& previous,
                                                       const Step& step) const noexcept {
    using Found = Result<ControlRigOrder>;
    if (!isExecuted_) {
        return Found::Success(ControlRigOrder::NotExecuted);
    }

    // 기준 노드에서 이어지거나, 기준 노드인 접힌 그래프를 지나왔다.
    if (step.pin.IsNone() || (step.isPrevious && previous.pin == step.pin)) {
        return Found::Success(ControlRigOrder::After);
    }

    auto isEarlier = IsEarlier(previous, step.pin);
    if (!isEarlier) {
        return Found::Failure(isEarlier.Error());
    }

    return Found::Success(isEarlier.Value()    ? ControlRigOrder::Before
                          : step.isConditional ? ControlRigOrder::MaybeAfter
                                               : ControlRigOrder::After);
}

Result<ControlRigOrder> ControlRigLineOrder::OrderOf(ControlRigGraphPin node) noexcept {
    using Found = Result<ControlRigOrder>;
    if (const Step* const step = steps_.Find(KeyOf(*node.node))) {
        return Found::Success(step->pin.IsNone() ? ControlRigOrder::Self
                              : isExecuted_      ? ControlRigOrder::Before
                                                 : ControlRigOrder::NotExecuted);
    }

    path_.Clear();
    ControlRigOrder order = ControlRigOrder::NotExecuted;
    for (;;) {
        if (const ControlRigOrder* const known = orders_.Find(KeyOf(*node.node))) {
            order = *known;
            break;
        }

        // 줄이 돌아오는 문서에서도 멈추도록 먼저 적는다.
        if (auto added = orders_.Insert(KeyOf(*node.node), ControlRigOrder(order)); !added) {
            return Found::Failure(added.Error());
        }

        if (auto added = path_.TryPushBack(KeyOf(*node.node)); !added) {
            return Found::Failure(added.Error());
        }

        auto previous = PreviousOf(node);
        if (!previous) {
            return Found::Failure(previous.Error());
        }

        if (previous.Value().IsNone()) {
            order = IsStart(*node.node) ? ControlRigOrder::Unrelated : ControlRigOrder::NotExecuted;
            break;
        }

        node = previous.Value();
        if (const Step* const step = steps_.Find(KeyOf(*node.node))) {
            auto found = OrderFrom(node, *step);
            if (!found) {
                return found;
            }

            order = found.Value();
            break;
        }
    }

    // 지나온 노드는 모두 같은 자리다.
    for (const usize key : path_) {
        *orders_.Find(key) = order;
    }

    return Found::Success(order);
}

} // namespace rocks
