#include "ControlRigCollapsedToFunction.h"
#include "ControlRigValueOrder.h"

#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Platform/Memory.h>

// 접은 노드를 함수로 바꿀 수 있는지 보고 핀을 정한다. 명령은
// ControlRigCollapsedToFunctionWrite.cpp가 만든다.
namespace rocks {

ControlRigCollapsedToFunction::ControlRigCollapsedToFunction(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout* layout,
    const ControlRigCatalog& catalog, const Source& source, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept
    : view_(view), layout_(layout), catalog_(catalog), source_(source), ids_(ids), out_(out),
      allocator_(out.GetAllocator()), inside_(view, source.child, allocator_),
      outside_(view, source.context, allocator_),
      types_(view, catalog, source.context.id, allocator_), inputs_(allocator_),
      outputs_(allocator_) {
}

ControlRigCollapsedToFunction::Checked
ControlRigCollapsedToFunction::Refuse(ControlRigConversionProblem problem,
                                      const ControlRigGraphPin& at) noexcept {
    result_ = ControlRigConversionFailure(problem, at.graph->id, at.node->id, at.pin);
    return Checked::Success(false);
}

ControlRigCollapsedToFunction::Checked
ControlRigCollapsedToFunction::IsLoopInside(ControlRigGraphPin node) noexcept {
    // 줄을 거꾸로 따라간다. 돌아오는 줄이 있는 문서에서는 노드의 수만큼만 본다.
    usize left = 1;
    for (const nodegraph::Graph& graph : view_.Document().graphs) {
        left += graph.nodes.Size();
    }

    for (; left > 0; --left) {
        auto input = inside_.ExecutionInputOf(node);
        if (!input) {
            return input.Error() == ErrorCode::OutOfMemory ? Checked::Failure(input.Error())
                                                           : Checked::Success(true);
        }

        ControlRigGraphPin last;
        const ControlRigGraphPin from =
            input.Value().IsNone() ? ControlRigGraphPin() : inside_.SourceOf(input.Value(), last);
        if (from.IsNone()) {
            break;
        }

        if (inside_.IsBoundary(from)) {
            return Checked::Success(false);
        }

        const ControlRigCatalogNode* const type = catalog_.Find(from.node->type);
        if (type != nullptr && type->flow != nullptr && from.pin == body_ &&
            (type->flow->kind == ControlRigFlowKind::ForLoop ||
             type->flow->kind == ControlRigFlowKind::ForEach)) {
            break;
        }

        node = from;
    }

    return Checked::Success(true);
}

ControlRigCollapsedToFunction::Checked
ControlRigCollapsedToFunction::CheckNode(const nodegraph::Graph& graph,
                                         const nodegraph::GraphNode& node) noexcept {
    const ControlRigGraphPin at{&graph, &node, Name()};
    const ControlRigCatalogNode* const type = catalog_.Find(node.type);
    if (type == nullptr || type->flow == nullptr) {
        return Checked::Success(true);
    }

    const ControlRigFlowKind kind = type->flow->kind;
    if (IsControlRigEvent(kind)) {
        return Refuse(ControlRigConversionProblem::HasEvent, at);
    }

    if (kind == ControlRigFlowKind::Break || kind == ControlRigFlowKind::Continue) {
        auto isInside = IsLoopInside(at);
        return !isInside || isInside.Value()
                   ? Move(isInside)
                   : Refuse(ControlRigConversionProblem::LoopIsOutside, at);
    }

    auto variable = ControlRigVariableUse::Read(catalog_, node, allocator_);
    if (!variable) {
        return Checked::Failure(variable.Error());
    }

    return variable.Value().isLocal ? Refuse(ControlRigConversionProblem::UsesLocalVariable, at)
                                    : Checked::Success(true);
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::CheckContents() noexcept {
    const ControlRigGraphPin edges[] = {{&source_.graph, &source_.collapsed, Name()},
                                        {&source_.child, &source_.input, Name()},
                                        {&source_.child, &source_.output, Name()}};
    for (ControlRigGraphPin at : edges) {
        if (!at.node->retainedPins.IsEmpty()) {
            at.pin = at.node->retainedPins[0].key;
            return Refuse(ControlRigConversionProblem::HasOrphanedPin, at);
        }
    }

    Array<const nodegraph::Graph*> graphs(allocator_);
    if (auto collected = CollectControlRigGraphs(view_, source_.child, graphs); !collected) {
        return Checked::Failure(collected.Error());
    }

    for (const nodegraph::Graph* const graph : graphs) {
        for (const nodegraph::GraphNode& node : graph->nodes) {
            auto checked = CheckNode(*graph, node);
            if (!checked || !checked.Value()) {
                return checked;
            }
        }
    }

    return Checked::Success(true);
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::PlanExecution() noexcept {
    ControlRigGraphPin entry{&source_.child, &source_.input, Name()};
    Array<ControlRigGraphPin> targets(allocator_);
    for (const nodegraph::GraphBoundaryPin& boundary : source_.child.inputs) {
        if (boundary.kind != nodegraph::PinKind::Flow) {
            continue;
        }

        targets.Clear();
        entry.pin = boundary.key;
        if (auto traced = inside_.TargetsOf(entry, targets); !traced) {
            return Checked::Failure(traced.Error());
        }

        if (targets.IsEmpty()) {
            continue;
        }

        if (!executeBoundary_.IsNone()) {
            return Refuse(ControlRigConversionProblem::ManyExecutionInputs, entry);
        }

        executeBoundary_ = boundary.key;
    }

    // 들어오는 실행이 없으면 안의 실행 노드는 돌지 않았다.
    if (executeBoundary_.IsNone()) {
        return Checked::Success(true);
    }

    ControlRigGraphPin exit{&source_.child, &source_.output, Name()};
    for (const nodegraph::GraphBoundaryPin& boundary : source_.child.outputs) {
        exit.pin = boundary.key;
        ControlRigGraphPin last;
        if (boundary.kind != nodegraph::PinKind::Flow || inside_.SourceOf(exit, last).IsNone()) {
            continue;
        }

        if (!thenBoundary_.IsNone()) {
            return Refuse(ControlRigConversionProblem::ManyExecutionOutputs, exit);
        }

        thenBoundary_ = boundary.key;
    }

    entry.pin = executeBoundary_;
    auto end = inside_.LineEnd(entry);
    if (!end) {
        // 핀을 셀 수 없는 노드가 줄에 있다. 그 뒤는 알 수 없다.
        if (end.Error() == ErrorCode::OutOfMemory) {
            return Checked::Failure(end.Error());
        }

        exit.pin = thenBoundary_;
        return Refuse(ControlRigConversionProblem::ExecutionLeavesEarly, exit);
    }

    end_ = end.Value();
    if (!thenBoundary_.IsNone() && !inside_.IsBoundary(end_)) {
        exit.pin = thenBoundary_;
        return Refuse(ControlRigConversionProblem::ExecutionLeavesEarly, exit);
    }

    return Checked::Success(true);
}

Result<nodegraph::PinTypeId>
ControlRigCollapsedToFunction::WrittenType(const ControlRigGraphPin& pin) noexcept {
    using Found = Result<nodegraph::PinTypeId>;
    nodegraph::PinList pins(allocator_);
    if (auto collected = view_.CollectPins(*pin.graph, *pin.node, pins); !collected) {
        return Found::Failure(collected.Error());
    }

    const nodegraph::PinDescriptor* const found = pins.Find(pin.pin);
    const bool isKnown =
        found != nullptr && IsRigValuePinType(found->type) && !IsRigUnknownEnumPinType(found->type);
    return Found::Success(isKnown ? nodegraph::PinTypeId(found->type)
                                  : nodegraph::PinTypeId(nodegraph::UnresolvedPinType));
}

Result<void> ControlRigCollapsedToFunction::PlanPreset(Span<const ControlRigGraphPin> targets,
                                                       Pin& pin) noexcept {
    for (usize index = 0; index < targets.Size(); ++index) {
        auto value = ControlRigPinValueOf(catalog_, *targets[index].node, targets[index].pin,
                                          pin.type, allocator_);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const Array<uint8>& bytes = value.Value();
        const bool isSame = index == 0 || (bytes.Size() == pin.preset.Size() &&
                                           platform::MemoryCompare(bytes.Data(), pin.preset.Data(),
                                                                   bytes.Size()) == 0);
        if (bytes.IsEmpty() || !isSame) {
            return Result<void>::Success();
        }

        pin.preset = Move(value.Value());
    }

    pin.isKept = !targets.IsEmpty();
    return Result<void>::Success();
}

Result<bool>
ControlRigCollapsedToFunction::IsVariableChanged(const ControlRigGraphPin& from,
                                                 Span<const ControlRigGraphPin> targets) noexcept {
    for (const ControlRigGraphPin& target : targets) {
        auto isChanged = ChangesControlRigVariable(catalog_, from, target, allocator_);
        if (!isChanged || isChanged.Value()) {
            return isChanged;
        }
    }

    return Result<bool>::Success(false);
}

ControlRigCollapsedToFunction::Checked
ControlRigCollapsedToFunction::PlanInput(Name boundary) noexcept {
    Pin pin(allocator_);
    pin.boundary = boundary;
    const ControlRigGraphPin inner{&source_.child, &source_.input, boundary};
    Array<ControlRigGraphPin> targets(allocator_);
    Array<ControlRigGraphPin> passed(allocator_);
    if (auto traced = inside_.TargetsOf(inner, targets, &passed); !traced) {
        return Checked::Failure(traced.Error());
    }

    const bool isUsed = !targets.IsEmpty();
    const usize reached = targets.Size();
    for (usize index = targets.Size(); index-- > 0;) {
        if (inside_.IsBoundary(targets[index])) {
            if (auto removed = targets.TryRemoveAt(index); !removed) {
                return Checked::Failure(removed.Error());
            }
        }
    }

    // 받는 핀들의 타입이 모두 같으면 그것이다.
    const bool isPassedThrough = targets.Size() != reached;
    bool isSame = !targets.IsEmpty();
    nodegraph::PinTypeId common = nodegraph::UnresolvedPinType;
    for (usize index = 0; index < targets.Size() && isSame; ++index) {
        auto type = types_.TypeOf(targets[index].node->id, targets[index].pin);
        if (!type) {
            return Checked::Failure(type.Error());
        }

        isSame = index == 0 || type.Value() == common;
        common = type.Value();
    }

    pin.type = isSame ? common : nodegraph::PinTypeId(nodegraph::UnresolvedPinType);
    pin.inner = targets.IsEmpty() ? ControlRigGraphPin() : targets[0];
    const ControlRigGraphPin outer{&source_.graph, &source_.collapsed, boundary};
    ControlRigGraphPin last;
    const ControlRigGraphPin from = outside_.SourceOf(outer, last);
    const Span<const uint8> written =
        from.IsNone() ? FindControlRigPinValue(*last.node, last.pin) : Span<const uint8>();
    pin.hasOuter = !from.IsNone() || !written.IsEmpty();
    if (isUsed && pin.hasOuter) {
        pin.isKept = true;
        // 적은 값은 경계의 타입으로 읽는다. 이은 값은 받는 핀의 타입으로 바뀐다. 그대로 나가기도
        // 하는 값은 바뀌면 안 된다.
        if (!written.IsEmpty() || isPassedThrough || pin.type == nodegraph::UnresolvedPinType) {
            auto type = from.IsNone() ? WrittenType(last) : types_.TypeOf(from.node->id, from.pin);
            if (!type) {
                return Checked::Failure(type.Error());
            }

            pin.type = type.Value() != nodegraph::UnresolvedPinType ? type.Value() : pin.type;
        }

        if (pin.type == nodegraph::UnresolvedPinType) {
            return Refuse(ControlRigConversionProblem::TypeUnknown, outer);
        }

        auto isChanged = IsVariableChanged(from, targets.View());
        if (!isChanged) {
            return isChanged;
        }

        if (isChanged.Value()) {
            return Refuse(ControlRigConversionProblem::VariableChangedAcross, outer);
        }

        if (last.node == outer.node && !written.IsEmpty()) {
            if (auto copied = pin.written.TryAppend(written); !copied) {
                return Checked::Failure(copied.Error());
            }
        }
    } else if (isUsed && pin.type != nodegraph::UnresolvedPinType) {
        // 지나온 접은 노드에 적은 값이 있으면 받는 핀마다 다를 수 있다.
        bool isWritten = false;
        for (const ControlRigGraphPin& each : passed) {
            isWritten = isWritten || !FindControlRigPinValue(*each.node, each.pin).IsEmpty();
        }

        if (!isWritten) {
            if (auto planned = PlanPreset(targets.View(), pin); !planned) {
                return Checked::Failure(planned.Error());
            }
        }
    }

    auto added = inputs_.TryPushBack(Move(pin));
    return added ? Checked::Success(true) : Checked::Failure(added.Error());
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::PlanInputs() noexcept {
    for (const nodegraph::GraphBoundaryPin& boundary : source_.child.inputs) {
        if (boundary.kind != nodegraph::PinKind::Data) {
            continue;
        }

        auto planned = PlanInput(boundary.key);
        if (!planned || !planned.Value()) {
            return planned;
        }
    }

    return Checked::Success(true);
}

ControlRigCollapsedToFunction::Checked
ControlRigCollapsedToFunction::PlanOutput(Name boundary) noexcept {
    Pin pin(allocator_);
    pin.boundary = boundary;
    const ControlRigGraphPin outer{&source_.child, &source_.output, boundary};
    ControlRigGraphPin last;
    const ControlRigGraphPin from = inside_.SourceOf(outer, last);
    if (from.IsNone()) {
        // 적은 값이다. 값도 없으면 바깥의 핀은 이어지지 않은 것과 같았다.
        const Span<const uint8> written = FindControlRigPinValue(*last.node, last.pin);
        pin.isKept = !written.IsEmpty();
        if (pin.isKept) {
            auto type = WrittenType(last);
            if (!type) {
                return Checked::Failure(type.Error());
            }

            pin.type = type.Value();
            if (last.node == outer.node) {
                if (auto copied = pin.written.TryAppend(written); !copied) {
                    return Checked::Failure(copied.Error());
                }
            }
        }
    } else if (inside_.IsBoundary(from)) {
        // 그대로 지나는 값이다. 바깥에서 받지 않았으면 이 출력에도 값이 없었다.
        const Pin* const input = FindPin(inputs_, from.pin);
        pin.isKept = input != nullptr && input->hasOuter;
        pin.type = pin.isKept ? input->type : pin.type;
    } else {
        auto type = types_.TypeOf(from.node->id, from.pin);
        if (!type) {
            return Checked::Failure(type.Error());
        }

        auto execute = inside_.ExecutionInputOf(from);
        if (!execute && execute.Error() == ErrorCode::OutOfMemory) {
            return Checked::Failure(execute.Error());
        }

        pin.isKept = true;
        pin.isExecuted = execute && !execute.Value().IsNone();
        pin.type = type.Value();
        pin.inner = from;
    }

    if (pin.isKept && pin.type == nodegraph::UnresolvedPinType) {
        return Refuse(ControlRigConversionProblem::TypeUnknown, outer);
    }

    if (pin.isKept && !from.IsNone()) {
        const ControlRigGraphPin source =
            inside_.IsBoundary(from)
                ? outside_.SourceOf({&source_.graph, &source_.collapsed, from.pin}, last)
                : from;
        Array<ControlRigGraphPin> readers(allocator_);
        if (auto traced =
                outside_.TargetsOf({&source_.graph, &source_.collapsed, boundary}, readers);
            !traced) {
            return Checked::Failure(traced.Error());
        }

        auto isChanged = IsVariableChanged(source, readers.View());
        if (!isChanged) {
            return isChanged;
        }

        if (isChanged.Value()) {
            return Refuse(ControlRigConversionProblem::VariableChangedAcross, outer);
        }
    }

    auto added = outputs_.TryPushBack(Move(pin));
    return added ? Checked::Success(true) : Checked::Failure(added.Error());
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::PlanOutputs() noexcept {
    bool isAnyKept = false;
    for (const nodegraph::GraphBoundaryPin& boundary : source_.child.outputs) {
        if (boundary.kind != nodegraph::PinKind::Data) {
            continue;
        }

        auto planned = PlanOutput(boundary.key);
        if (!planned || !planned.Value()) {
            return planned;
        }

        isAnyKept = isAnyKept || outputs_[outputs_.Size() - 1].isKept;
    }

    // 나가는 실행이 없으면 끝의 노드를 줄의 끝에 잇는다.
    const bool canEnd =
        inside_.IsBoundary(end_) || (end_.graph == &source_.child && !end_.pin.IsNone());
    if (!executeBoundary_.IsNone() && isAnyKept && !canEnd) {
        return Refuse(ControlRigConversionProblem::ExecutionEndsInside, end_);
    }

    return Checked::Success(true);
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::CheckOrder() noexcept {
    Array<ControlRigValueOrder::Output> outputs(allocator_);
    for (const Pin& pin : outputs_) {
        if (!pin.isKept) {
            continue;
        }

        if (auto added = outputs.TryPushBack({pin.boundary, pin.isExecuted}); !added) {
            return Checked::Failure(added.Error());
        }
    }

    Array<Name> inputs(allocator_);
    for (const Pin& pin : inputs_) {
        if (!pin.isKept) {
            continue;
        }

        if (auto added = inputs.TryPushBack(pin.boundary); !added) {
            return Checked::Failure(added.Error());
        }
    }

    ControlRigValueOrder order(view_, catalog_, outside_,
                               {&source_.graph, &source_.collapsed, executeBoundary_}, allocator_);
    auto checked = order.CheckOutputs(outputs.View(), inputs.View());
    if (checked && checked.Value().problem == ControlRigConversionProblem::None) {
        checked = order.CheckInputs(inputs.View());
    }

    if (!checked) {
        return Checked::Failure(checked.Error());
    }

    return checked.Value().problem == ControlRigConversionProblem::None
               ? Checked::Success(true)
               : Refuse(checked.Value().problem, checked.Value().at);
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::CheckNeighbor(
    const nodegraph::Graph& graph, const nodegraph::GraphEdge& edge, Guid moved) noexcept {
    const ControlRigGraphPin at = FindControlRigOrphan(view_, graph, edge, moved);
    return at.IsNone() ? Checked::Success(true)
                       : Refuse(ControlRigConversionProblem::HasOrphanedPin, at);
}

ControlRigCollapsedToFunction::Checked ControlRigCollapsedToFunction::CheckNeighbors() noexcept {
    for (const nodegraph::GraphEdge& edge : source_.child.edges) {
        const bool isIn = edge.fromNode == source_.input.id;
        const bool isOut = edge.toNode == source_.output.id;
        const bool isMoved = isIn
                                 ? edge.fromPin == executeBoundary_ || IsKept(inputs_, edge.fromPin)
                                 : edge.toPin == thenBoundary_ || IsKept(outputs_, edge.toPin);
        if (isIn == isOut || !isMoved) {
            continue;
        }

        auto checked =
            CheckNeighbor(source_.child, edge, isIn ? source_.input.id : source_.output.id);
        if (!checked.Value()) {
            return checked;
        }
    }

    const Guid old = source_.collapsed.id;
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        const bool isIn = edge.toNode == old;
        const bool isMoved = isIn ? edge.toPin == executeBoundary_ || IsKept(inputs_, edge.toPin)
                                  : edge.fromPin == thenBoundary_ || IsKept(outputs_, edge.fromPin);
        if (isIn == (edge.fromNode == old) || !isMoved) {
            continue;
        }

        auto checked = CheckNeighbor(source_.graph, edge, old);
        if (!checked.Value()) {
            return checked;
        }
    }

    return Checked::Success(true);
}

bool ControlRigCollapsedToFunction::IsKept(const Array<Pin>& pins, Name boundary) const noexcept {
    const Pin* const pin = FindPin(pins, boundary);
    return pin != nullptr && pin->isKept;
}

const ControlRigCollapsedToFunction::Pin*
ControlRigCollapsedToFunction::FindPin(const Array<Pin>& pins, Name boundary) const noexcept {
    for (const Pin& pin : pins) {
        if (pin.boundary == boundary) {
            return &pin;
        }
    }

    return nullptr;
}

Result<ControlRigConversionResult> ControlRigCollapsedToFunction::Build(StringView name) noexcept {
    using Built = Result<ControlRigConversionResult>;
    NamePool& names = catalog_.Names();
    auto execute = names.TryIntern("Execute");
    auto then = names.TryIntern("Then");
    auto body = names.TryIntern("Body");
    if (!execute || !then || !body) {
        return Built::Failure(!execute ? execute.Error() : !then ? then.Error() : body.Error());
    }

    execute_ = execute.Value();
    then_ = then.Value();
    body_ = body.Value();
    using Step = Checked (ControlRigCollapsedToFunction::*)() noexcept;
    constexpr Step Steps[] = {&ControlRigCollapsedToFunction::CheckContents,
                              &ControlRigCollapsedToFunction::PlanExecution,
                              &ControlRigCollapsedToFunction::PlanInputs,
                              &ControlRigCollapsedToFunction::PlanOutputs,
                              &ControlRigCollapsedToFunction::CheckNeighbors,
                              &ControlRigCollapsedToFunction::CheckOrder};
    for (const Step step : Steps) {
        auto checked = (this->*step)();
        if (!checked) {
            return Built::Failure(checked.Error());
        }

        if (!checked.Value()) {
            return Built::Success(result_);
        }
    }

    auto written = Write(name);
    return written ? Built::Success(result_) : Built::Failure(written.Error());
}

Result<ControlRigConversionResult> BuildCollapsedToFunctionCommands(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout* layout,
    const ControlRigCatalog& catalog, Guid graph, Guid collapsed, StringView name,
    nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& out) noexcept {
    using Built = Result<ControlRigConversionResult>;
    const nodegraph::Graph* const parent = view.FindGraph(graph);
    const nodegraph::GraphNode* const node =
        parent != nullptr ? view.FindNode(*parent, collapsed) : nullptr;
    if (node == nullptr || !view.Registry().IsCollapsed(node->type)) {
        return Built::Failure(ErrorCode::NotFound);
    }

    const nodegraph::Graph* const context = nodegraph::FindContextGraph(view.Document(), *parent);
    const ControlRigGraphTrace trace(view, *parent, out.GetAllocator());
    const nodegraph::Graph* const child = trace.ChildOf(*node);
    const nodegraph::GraphNode* const input = child != nullptr ? trace.InputOf(*child) : nullptr;
    const nodegraph::GraphNode* const output = child != nullptr ? trace.OutputOf(*child) : nullptr;
    if (context == nullptr || input == nullptr || output == nullptr) {
        return Built::Failure(ErrorCode::NotFound);
    }

    ControlRigCollapsedToFunction conversion(
        view, layout, catalog, {*context, *parent, *node, *child, *input, *output}, ids, out);
    return conversion.Build(name);
}

} // namespace rocks
