#include "ControlRigValueOrder.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>

namespace rocks {

namespace {

using Problem = ControlRigConversionProblem;
using Checked = Result<ControlRigValueOrder::Found>;

Checked Fine() noexcept {
    return Checked::Success(ControlRigValueOrder::Found());
}

Checked Failed(Problem problem, const ControlRigGraphPin& at) noexcept {
    return Checked::Success(ControlRigValueOrder::Found{problem, at});
}

bool HasPinName(Span<const Name> names, Name name) noexcept {
    for (const Name each : names) {
        if (each == name) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<bool> ControlRigValueOrder::See(const nodegraph::GraphNode& node) noexcept {
    auto added = seen_.Add(reinterpret_cast<usize>(&node));
    return added ? Result<bool>::Success(added.Value() != InsertOutcome::AlreadyPresent)
                 : Result<bool>::Failure(added.Error());
}

Checked ControlRigValueOrder::CheckTarget(const ControlRigGraphPin& to, bool isExecuted,
                                          Array<ControlRigGraphPin>& open) noexcept {
    auto isNew = See(*to.node);
    if (!isNew || !isNew.Value()) {
        return isNew ? Fine() : Checked::Failure(isNew.Error());
    }

    auto execute = trace_.ExecutionInputOf(to);
    if (!execute) {
        // 핀을 셀 수 없는 노드는 컴파일이 진단한다.
        return execute.Error() == ErrorCode::OutOfMemory ? Checked::Failure(execute.Error())
                                                         : Fine();
    }

    const bool runs = !node_.pin.IsNone();
    if (!execute.Value().IsNone()) {
        if (auto added = readers_.TryPushBack(execute.Value()); !added) {
            return Checked::Failure(added.Error());
        }

        if (!runs || isExecuted) {
            return Fine();
        }

        auto order = order_.OrderOf(to);
        if (!order) {
            return Checked::Failure(order.Error());
        }

        return order.Value() == ControlRigOrder::After ||
                       order.Value() == ControlRigOrder::NotExecuted
                   ? Fine()
                   : Failed(Problem::OutputReadBeforeCall, to);
    }

    // 값 함수는 이 노드가 돌지 않는 곳에서도 부를 수 있다.
    if (runs && !isExecuted &&
        to.node->type == catalog_.FindName(ControlRigFunctionOutputNodeKey)) {
        return Failed(Problem::OutputReadBeforeCall, to);
    }

    for (const nodegraph::GraphEdge& edge : to.graph->edges) {
        if (edge.fromNode != to.node->id) {
            continue;
        }

        if (auto added = open.TryPushBack({to.graph, to.node, edge.fromPin}); !added) {
            return Checked::Failure(added.Error());
        }
    }

    return Fine();
}

Checked ControlRigValueOrder::CheckOutput(const Output& output, Span<const Name> inputs) noexcept {
    Array<ControlRigGraphPin> open(scratch_);
    if (auto added = open.TryPushBack({node_.graph, node_.node, output.pin}); !added) {
        return Checked::Failure(added.Error());
    }

    Array<ControlRigGraphPin> targets(scratch_);
    Array<ControlRigGraphPin> passed(scratch_);
    for (usize index = 0; index < open.Size(); ++index) {
        targets.Clear();
        passed.Clear();
        const ControlRigGraphPin from = open[index];
        if (auto traced = trace_.TargetsOf(from, targets, &passed); !traced) {
            return Checked::Failure(traced.Error());
        }

        for (const ControlRigGraphPin& pin : passed) {
            if (pin.node == node_.node && HasPinName(inputs, pin.pin)) {
                return Failed(Problem::OutputFeedsInput, pin);
            }
        }

        for (const ControlRigGraphPin& to : targets) {
            auto checked = CheckTarget(to, output.isExecuted, open);
            if (!checked || checked.Value().problem != Problem::None) {
                return checked;
            }
        }
    }

    return Fine();
}

Checked ControlRigValueOrder::CheckOutputs(Span<const Output> outputs,
                                           Span<const Name> inputs) noexcept {
    if (!node_.pin.IsNone()) {
        if (auto set = order_.SetOrigin(node_); !set) {
            return Checked::Failure(set.Error());
        }
    }

    // 노드마다 한 번만 보므로 차례를 볼 것이 먼저다.
    for (const bool isExecuted : {false, true}) {
        for (const Output& output : outputs) {
            if (output.isExecuted != isExecuted) {
                continue;
            }

            auto checked = CheckOutput(output, inputs);
            if (!checked || checked.Value().problem != Problem::None) {
                return checked;
            }
        }
    }

    return Fine();
}

Checked ControlRigValueOrder::CheckSource(const ControlRigGraphPin& source, Name input) noexcept {
    const ControlRigGraphPin at{node_.graph, node_.node, input};
    if (!node_.pin.IsNone()) {
        auto order = order_.OrderOf(source);
        if (!order) {
            return Checked::Failure(order.Error());
        }

        return order.Value() == ControlRigOrder::Before ? Fine()
                                                        : Failed(Problem::InputNotReady, at);
    }

    auto execute = trace_.ExecutionInputOf(source);
    if (!execute) {
        return Checked::Failure(execute.Error());
    }

    if (auto set = order_.SetOrigin(execute.Value()); !set) {
        return Checked::Failure(set.Error());
    }

    for (const ControlRigGraphPin& reader : readers_) {
        auto order = order_.OrderOf(reader);
        if (!order) {
            return Checked::Failure(order.Error());
        }

        if (order.Value() != ControlRigOrder::After &&
            order.Value() != ControlRigOrder::MaybeAfter &&
            order.Value() != ControlRigOrder::NotExecuted) {
            return Failed(Problem::InputNotReady, at);
        }
    }

    return Fine();
}

Checked ControlRigValueOrder::CheckInputs(Span<const Name> inputs) noexcept {
    // 돌지 않는 노드의 입력은 읽지 않는다.
    if (!node_.pin.IsNone() && !order_.IsOriginExecuted()) {
        return Fine();
    }

    seen_.Clear();
    Array<ControlRigGraphPin> open(scratch_);
    for (const Name input : inputs) {
        open.Clear();
        if (auto added = open.TryPushBack({node_.graph, node_.node, input}); !added) {
            return Checked::Failure(added.Error());
        }

        for (usize index = 0; index < open.Size(); ++index) {
            ControlRigGraphPin last;
            const ControlRigGraphPin source = trace_.SourceOf(open[index], last);
            if (source.IsNone()) {
                continue;
            }

            auto isNew = See(*source.node);
            if (!isNew) {
                return Checked::Failure(isNew.Error());
            }

            if (!isNew.Value()) {
                continue;
            }

            auto execute = trace_.ExecutionInputOf(source);
            if (!execute) {
                if (execute.Error() == ErrorCode::OutOfMemory) {
                    return Checked::Failure(execute.Error());
                }

                continue;
            }

            if (!execute.Value().IsNone()) {
                auto checked = CheckSource(source, input);
                if (!checked || checked.Value().problem != Problem::None) {
                    return checked;
                }

                continue;
            }

            for (const nodegraph::GraphEdge& edge :
                 view_.EdgesInto(*source.graph, source.node->id)) {
                if (auto added = open.TryPushBack({source.graph, source.node, edge.toPin});
                    !added) {
                    return Checked::Failure(added.Error());
                }
            }
        }
    }

    return Fine();
}

} // namespace rocks
