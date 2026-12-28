#include "ControlRigFunctionToCollapsed.h"
#include "ControlRigCallTarget.h"
#include "ControlRigConversion.h"
#include "ControlRigFunctionNames.h"
#include "ControlRigValueOrder.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphOwnership.h>

// 부르는 노드를 펼 수 있는지 보고 경계를 정한다. 명령은 ControlRigFunctionToCollapsedWrite.cpp가
// 만든다.
namespace rocks {

ControlRigFunctionToCollapsed::ControlRigFunctionToCollapsed(
    const ControlRigCatalog& catalog, const Source& source, Guid self, Guid asset,
    nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& out) noexcept
    : catalog_(catalog), source_(source), ids_(ids), out_(out), allocator_(out.GetAllocator()),
      rig_(asset != Guid{} ? asset : self), rebase_(catalog, self, asset, allocator_),
      copy_(source.functionView, source.functionLayout, ids, allocator_),
      trace_(source.functionView, *source.function.graph, allocator_),
      outside_(source.view, source.context, allocator_), call_(allocator_), inputs_(allocator_),
      outputs_(allocator_) {
}

ControlRigFunctionToCollapsed::Checked
ControlRigFunctionToCollapsed::Refuse(ControlRigConversionProblem problem,
                                      const ControlRigGraphPin& at, Guid asset) noexcept {
    result_ = ControlRigConversionFailure(problem, at.graph->id, at.node->id, at.pin);
    result_.at.asset = asset;
    return Checked::Success(false);
}

ControlRigFunctionToCollapsed::Checked ControlRigFunctionToCollapsed::CheckContents() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    Array<ControlRigGraphPin> ends(allocator_);
    if (auto added = ends.TryPushBack({function.graph, function.input, Name()}); !added) {
        return Checked::Failure(added.Error());
    }

    if (function.output != nullptr) {
        if (auto added = ends.TryPushBack({function.graph, function.output, Name()}); !added) {
            return Checked::Failure(added.Error());
        }
    }

    for (ControlRigGraphPin at : ends) {
        if (!at.node->retainedPins.IsEmpty()) {
            at.pin = at.node->retainedPins[0].key;
            return Refuse(ControlRigConversionProblem::HasOrphanedPin, at, rebase_.Asset());
        }
    }

    Array<const nodegraph::Graph*> graphs(allocator_);
    if (auto collected = CollectControlRigGraphs(source_.functionView, *function.graph, graphs);
        !collected) {
        return Checked::Failure(collected.Error());
    }

    const Name callType = catalog_.FindName(ControlRigCallFunctionNodeKey);
    for (const nodegraph::Graph* const graph : graphs) {
        for (const nodegraph::GraphNode& node : graph->nodes) {
            const ControlRigGraphPin at{graph, &node, Name()};
            auto variable = ControlRigVariableUse::Read(catalog_, node, allocator_);
            if (!variable) {
                return Checked::Failure(variable.Error());
            }

            if (variable.Value().isLocal) {
                return Refuse(ControlRigConversionProblem::UsesLocalVariable, at, rebase_.Asset());
            }

            if (node.type != callType) {
                continue;
            }

            auto target = ControlRigCallTarget::Read(node.properties.bytes.View(), allocator_);
            if (!target) {
                return Checked::Failure(target.Error());
            }

            const Guid rig = target.Value().rig;
            if (target.Value().function == function.graph->id && (rig == Guid{} || rig == rig_)) {
                return Refuse(ControlRigConversionProblem::FunctionCallsItself, at,
                              rebase_.Asset());
            }
        }
    }

    return rebase_.Asset() == Guid{} && source_.context.id == function.graph->id
               ? Refuse(ControlRigConversionProblem::FunctionCallsItself,
                        {&source_.graph, &source_.call, Name()}, Guid{})
               : Checked::Success(true);
}

ControlRigFunctionToCollapsed::Checked ControlRigFunctionToCollapsed::CheckExecution() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    if (isPure_) {
        return Checked::Success(true);
    }

    const ControlRigGraphPin start{function.graph, function.input, then_};
    auto end = trace_.LineEnd(start);
    if (!end) {
        // 핀을 셀 수 없는 노드가 줄에 있다.
        return end.Error() == ErrorCode::OutOfMemory
                   ? Checked::Failure(end.Error())
                   : Refuse(ControlRigConversionProblem::ExecutionEndsInside, start,
                            rebase_.Asset());
    }

    end_ = end.Value();
    endsAtOutput_ = end_.node == function.output;
    bool isContinued = false;
    bool readsOutput = false;
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        if (edge.fromNode == source_.call.id) {
            (edge.fromPin == then_ ? isContinued : readsOutput) = true;
        }
    }

    if (endsAtOutput_) {
        return Checked::Success(true);
    }

    // 끝이 아닌 곳에서 정한 출력은 닿지 않았을 때와 뒤에 바뀔 때의 값이 다르다.
    if (readsOutput) {
        return Refuse(
            ControlRigConversionProblem::OutputIsConditional,
            {function.graph, function.output != nullptr ? function.output : function.input, Name()},
            rebase_.Asset());
    }

    outputs_.Clear();
    const bool canContinue = end_.graph == function.graph && !end_.pin.IsNone();
    return isContinued && !canContinue
               ? Refuse(ControlRigConversionProblem::ExecutionEndsInside, end_, rebase_.Asset())
               : Checked::Success(true);
}

ControlRigFunctionToCollapsed::Checked
ControlRigFunctionToCollapsed::ReadPins(const nodegraph::GraphNode& node, StringView field,
                                        Array<Pin>& out) noexcept {
    const TypeSchema& schema = catalog_.Find(node.type)->Properties()();
    Array<ControlRigFunctionPinRecord> records(allocator_);
    Array<Array<uint8>> defaults(allocator_);
    if (auto read = ReadControlRigFunctionPins(schema, node.properties.bytes.View(), field, records,
                                               &defaults);
        !read) {
        return Checked::Failure(read.Error());
    }

    for (usize index = 0; index < records.Size(); ++index) {
        Pin pin(allocator_);
        pin.record = records[index];
        pin.type = pin.record.type.PinType(catalog_.PinTypes());
        auto key = catalog_.Names().TryIntern(ControlRigFunctionPinKey(pin.record.id).View());
        if (!key) {
            return Checked::Failure(key.Error());
        }

        pin.key = key.Value();
        if (IsRigUnknownEnumPinType(pin.type)) {
            return Refuse(ControlRigConversionProblem::TypeUnknown,
                          {source_.function.graph, &node, pin.key}, rebase_.Asset());
        }

        // 부르는 노드의 값은 뒤에 읽는다.
        const bool isInput = &node == source_.function.input;
        if (auto read = isInput ? Result<void>::Success() : ReadValue(node, defaults[index], pin);
            !read) {
            return Checked::Failure(read.Error());
        }

        if (isInput) {
            pin.value = Move(defaults[index]);
        }

        if (auto added = out.TryPushBack(Move(pin)); !added) {
            return Checked::Failure(added.Error());
        }
    }

    return Checked::Success(true);
}

Result<void> ControlRigFunctionToCollapsed::ReadValue(const nodegraph::GraphNode& node,
                                                      Array<uint8>& preset, Pin& pin) noexcept {
    // 배열의 기본값은 핀에 담기지 않는다. 함수의 속성에 적힌 것을 쓴다.
    if (IsRigArrayPinType(pin.type) && FindControlRigPinValue(node, pin.key).IsEmpty()) {
        pin.value = Move(preset);
        return Result<void>::Success();
    }

    auto value = ControlRigPinValueOf(catalog_, node, pin.key, pin.type, allocator_);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    pin.value = Move(value.Value());
    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::ReadCallValues() noexcept {
    // 타입이 바뀐 핀에 적은 값은 쓰지 않는다. 컴파일도 버린다.
    Array<ControlRigFunctionPinRecord> old(allocator_);
    if (auto read =
            ReadControlRigFunctionPins(GeneratedType<ControlRigCallFunctionProperties>::Schema(),
                                       source_.call.properties.bytes.View(), "inputs", old);
        !read && read.Error() == ErrorCode::OutOfMemory) {
        return read;
    }

    for (Pin& pin : inputs_) {
        bool isChanged = false;
        for (const ControlRigFunctionPinRecord& each : old) {
            isChanged =
                isChanged || (each.id == pin.record.id && !each.type.IsSame(pin.record.type));
        }

        for (usize entry = call_.inputDefaults.Size(); isChanged && entry-- > 0;) {
            if (call_.inputDefaults[entry].pin != pin.key) {
                continue;
            }

            if (auto removed = call_.inputDefaults.TryRemoveAt(entry); !removed) {
                return removed;
            }
        }

        Array<uint8> preset(Move(pin.value));
        if (auto read = ReadValue(call_, preset, pin); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

ControlRigFunctionToCollapsed::Checked ControlRigFunctionToCollapsed::ReadPins() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    auto properties = OpenRigNodeProperties(catalog_.Find(function.input->type)->Properties()(),
                                            function.input->properties.bytes.View(), allocator_);
    auto isPure = properties ? properties.Value().ReadBool("isPure", false)
                             : Result<bool>::Failure(properties.Error());
    if (!isPure) {
        return isPure;
    }

    isPure_ = isPure.Value();
    auto read = ReadPins(*function.input, "inputs", inputs_);
    if (!read || !read.Value() || function.output == nullptr) {
        return read;
    }

    return ReadPins(*function.output, "outputs", outputs_);
}

Result<void> ControlRigFunctionToCollapsed::NameBoundaries() noexcept {
    // 경계의 입력과 출력은 이름이 서로 달라야 한다.
    ControlRigUniqueNames used(allocator_);
    const auto choose = [&](StringView name, StringView fallback, Name& out) noexcept {
        StringBuilder<> chosen(allocator_);
        if (auto made = used.Choose(name, fallback, chosen); !made) {
            return made;
        }

        auto interned = catalog_.Names().TryIntern(chosen.View());
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        out = interned.Value();
        return Result<void>::Success();
    };
    if (!isPure_) {
        if (auto made = choose("Execute", {}, executeBoundary_); !made) {
            return made;
        }

        if (auto made = choose("Then", {}, thenBoundary_); !made) {
            return made;
        }
    }

    for (Array<Pin>* const pins : {&inputs_, &outputs_}) {
        for (Pin& pin : *pins) {
            if (auto made = choose(pin.record.name, "Value", pin.boundary); !made) {
                return made;
            }
        }
    }

    return Result<void>::Success();
}

Result<ControlRigFunctionToCollapsed::PinUse>
ControlRigFunctionToCollapsed::Find(Array<Pin>& pins, Name key, StringView side) noexcept {
    using Found = Result<PinUse>;
    for (Pin& pin : pins) {
        if (pin.key == key) {
            return Found::Success(PinUse{&pin, Name()});
        }
    }

    auto text = catalog_.Names().Acquire(key);
    if (!text) {
        return Found::Failure(text.Error());
    }

    // 성분의 핀은 "핀.성분"이다.
    const StringView written = text.Value().View();
    for (Pin& pin : pins) {
        const ControlRigFunctionPinKey own(pin.record.id);
        const usize size = own.View().ByteCount();
        if (written.ByteCount() <= size || written.Data()[size] != '.' ||
            StringView(written.Data(), size) != own.View()) {
            continue;
        }

        StringBuilder<> part(allocator_);
        if (auto added = part.TryAppend(side); !added) {
            return Found::Failure(added.Error());
        }

        if (auto added =
                part.TryAppend(StringView(written.Data() + size, written.ByteCount() - size));
            !added) {
            return Found::Failure(added.Error());
        }

        auto name = catalog_.Names().TryIntern(part.View());
        return name ? Found::Success(PinUse{&pin, name.Value()}) : Found::Failure(name.Error());
    }

    return Found::Success(PinUse());
}

Result<void> ControlRigFunctionToCollapsed::MarkPart(Array<Pin>& pins, Name key,
                                                     bool isInside) noexcept {
    auto use = Find(pins, key, StringView());
    if (!use) {
        return Result<void>::Failure(use.Error());
    }

    Pin* const pin = use.Value().pin;
    if (pin == nullptr) {
        return Result<void>::Success();
    }

    (isInside ? pin->isInsideConnected : pin->isOutsideConnected) = true;
    Guid& constant = isInside ? pin->inside : pin->outside;
    if (use.Value().part.IsNone() || constant != Guid{}) {
        return Result<void>::Success();
    }

    auto id = ids_.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    constant = id.Value();
    return Result<void>::Success();
}

bool ControlRigFunctionToCollapsed::HasSource(const ControlRigGraphTrace& trace,
                                              const ControlRigGraphPin& to) const noexcept {
    ControlRigGraphPin last;
    return !trace.SourceOf(to, last).IsNone() ||
           (last.node != to.node && !FindControlRigPinValue(*last.node, last.pin).IsEmpty());
}

bool ControlRigFunctionToCollapsed::HasInnerSource(
    const nodegraph::GraphEdge& edge) const noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    return HasSource(trace_, {function.graph, function.output, edge.toPin});
}

bool ControlRigFunctionToCollapsed::HasOuterSource(
    const nodegraph::GraphEdge& edge) const noexcept {
    return HasSource(outside_, {&source_.graph, &source_.call, edge.toPin});
}

Result<void> ControlRigFunctionToCollapsed::FindParts() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    for (const nodegraph::GraphEdge& edge : function.graph->edges) {
        if (edge.fromNode == function.input->id) {
            if (auto marked = MarkPart(inputs_, edge.fromPin, true); !marked) {
                return marked;
            }
        }

        if (function.output != nullptr && edge.toNode == function.output->id &&
            HasInnerSource(edge)) {
            if (auto marked = MarkPart(outputs_, edge.toPin, true); !marked) {
                return marked;
            }
        }
    }

    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        if (edge.toNode == source_.call.id && HasOuterSource(edge)) {
            if (auto marked = MarkPart(inputs_, edge.toPin, false); !marked) {
                return marked;
            }
        }

        if (edge.fromNode == source_.call.id) {
            if (auto marked = MarkPart(outputs_, edge.fromPin, false); !marked) {
                return marked;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::Separate(const ControlRigGraphPin& from,
                                                     Span<const ControlRigGraphPin> targets,
                                                     Guid& constant) noexcept {
    for (const ControlRigGraphPin& target : targets) {
        auto isChanged = ChangesControlRigVariable(catalog_, from, target, allocator_);
        if (!isChanged) {
            return Result<void>::Failure(isChanged.Error());
        }

        if (!isChanged.Value() || constant != Guid{}) {
            continue;
        }

        auto id = ids_.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        constant = id.Value();
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionToCollapsed::SeparateVariables() noexcept {
    const ControlRigFunctionNodes& function = source_.function;
    Array<ControlRigGraphPin> targets(allocator_);
    ControlRigGraphPin last;
    for (Pin& pin : inputs_) {
        const ControlRigGraphPin from =
            outside_.SourceOf({&source_.graph, &source_.call, pin.key}, last);
        targets.Clear();
        if (auto traced = trace_.TargetsOf({function.graph, function.input, pin.key}, targets);
            !traced) {
            return traced;
        }

        if (auto separated = Separate(from, targets.View(), pin.outside); !separated) {
            return separated;
        }
    }

    for (Pin& pin : outputs_) {
        ControlRigGraphPin from = trace_.SourceOf({function.graph, function.output, pin.key}, last);
        if (from.node == function.input) {
            from = outside_.SourceOf({&source_.graph, &source_.call, from.pin}, last);
        }

        targets.Clear();
        if (auto traced = outside_.TargetsOf({&source_.graph, &source_.call, pin.key}, targets);
            !traced) {
            return traced;
        }

        if (auto separated = Separate(from, targets.View(), pin.inside); !separated) {
            return separated;
        }
    }

    return Result<void>::Success();
}

ControlRigFunctionToCollapsed::Checked ControlRigFunctionToCollapsed::CheckCall() noexcept {
    const nodegraph::GraphNode& call = source_.call;
    ControlRigGraphPin at{&source_.graph, &call, Name()};
    if (!call.retainedPins.IsEmpty()) {
        at.pin = call.retainedPins[0].key;
        return Refuse(ControlRigConversionProblem::HasOrphanedPin, at, Guid{});
    }

    // 부르는 노드에 적힌 핀은 옛것일 수 있다. 함수에 지금 없는 핀의 연결은 옮길 곳이 없다.
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        const bool isIn = edge.toNode == call.id;
        if (!isIn && edge.fromNode != call.id) {
            continue;
        }

        at.pin = isIn ? edge.toPin : edge.fromPin;
        const ControlRigGraphPin orphan =
            FindControlRigOrphan(source_.view, source_.graph, edge, call.id);
        if (!orphan.IsNone()) {
            return Refuse(ControlRigConversionProblem::HasOrphanedPin, orphan, Guid{});
        }

        if (!isPure_ && at.pin == (isIn ? execute_ : then_)) {
            continue;
        }

        auto use = Find(isIn ? inputs_ : outputs_, at.pin, StringView());
        if (!use) {
            return Checked::Failure(use.Error());
        }

        if (use.Value().pin == nullptr) {
            return Refuse(ControlRigConversionProblem::HasOrphanedPin, at, Guid{});
        }
    }

    return Checked::Success(true);
}

ControlRigFunctionToCollapsed::Checked ControlRigFunctionToCollapsed::CheckOrder() noexcept {
    // 값 함수의 출력은 읽을 때 계산하던 것이다.
    if (isPure_) {
        return Checked::Success(true);
    }

    const ControlRigFunctionNodes& function = source_.function;
    if (function.output != nullptr) {
        for (Pin& pin : outputs_) {
            ControlRigGraphPin last;
            const ControlRigGraphPin from =
                trace_.SourceOf({function.graph, function.output, pin.key}, last);
            auto execute = from.IsNone() ? Result<ControlRigGraphPin>::Success(ControlRigGraphPin())
                                         : trace_.ExecutionInputOf(from);
            if (!execute && execute.Error() == ErrorCode::OutOfMemory) {
                return Checked::Failure(execute.Error());
            }

            pin.isExecuted = execute && !execute.Value().IsNone();
        }
    }

    Array<ControlRigValueOrder::Output> outputs(allocator_);
    for (const nodegraph::GraphEdge& edge : source_.graph.edges) {
        if (edge.fromNode != source_.call.id || edge.fromPin == then_) {
            continue;
        }

        auto use = Find(outputs_, edge.fromPin, StringView());
        if (!use) {
            return Checked::Failure(use.Error());
        }

        const Pin* const pin = use.Value().pin;
        if (pin == nullptr) {
            continue;
        }

        // 성분은 Constant 노드를 거친다.
        const bool isExecuted = pin->isExecuted && use.Value().part.IsNone();
        if (auto added = outputs.TryPushBack({edge.fromPin, isExecuted}); !added) {
            return Checked::Failure(added.Error());
        }
    }

    ControlRigValueOrder order(source_.view, catalog_, outside_,
                               {&source_.graph, &source_.call, execute_}, allocator_);
    auto checked = order.CheckOutputs(outputs.View(), {});
    if (!checked) {
        return Checked::Failure(checked.Error());
    }

    return checked.Value().problem == ControlRigConversionProblem::None
               ? Checked::Success(true)
               : Refuse(checked.Value().problem, checked.Value().at, Guid{});
}

Result<ControlRigConversionResult> ControlRigFunctionToCollapsed::Build() noexcept {
    using Built = Result<ControlRigConversionResult>;
    struct Interned {
        StringView text;
        Name* name;
    };

    const Interned names[] = {
        {"Execute", &execute_}, {"Then", &then_}, {"Value", &value_}, {"Result", &constantResult_}};
    for (const Interned& each : names) {
        auto name = catalog_.Names().TryIntern(each.text);
        if (!name) {
            return Built::Failure(name.Error());
        }

        *each.name = name.Value();
    }

    // 읽을 수 없는 함수나 부르는 노드다.
    const auto unreadable = [&](ErrorCode error) noexcept {
        (void)Refuse(ControlRigConversionProblem::FunctionMissing,
                     {&source_.graph, &source_.call, Name()}, Guid{});
        return error == ErrorCode::OutOfMemory ? Built::Failure(error) : Built::Success(result_);
    };
    const Span<const uint8> bytes = source_.call.properties.bytes.View();
    auto refreshed = RefreshControlRigFunctionCall(bytes, source_.function, allocator_);
    if (!refreshed) {
        return unreadable(refreshed.Error());
    }

    if (auto cloned = nodegraph::CloneGraphNode(source_.call, call_); !cloned) {
        return Built::Failure(cloned.Error());
    }

    call_.properties.bytes = Move(refreshed.Value());
    if (auto read = rebase_.ReadLinks(bytes); !read) {
        return unreadable(read.Error());
    }

    using Step = Checked (ControlRigFunctionToCollapsed::*)() noexcept;
    constexpr Step Steps[] = {
        &ControlRigFunctionToCollapsed::CheckContents, &ControlRigFunctionToCollapsed::ReadPins,
        &ControlRigFunctionToCollapsed::CheckCall, &ControlRigFunctionToCollapsed::CheckExecution,
        &ControlRigFunctionToCollapsed::CheckOrder};
    for (const Step step : Steps) {
        auto checked = (this->*step)();
        if (!checked) {
            return unreadable(checked.Error());
        }

        if (!checked.Value()) {
            return Built::Success(result_);
        }
    }

    auto id = ids_.Next();
    if (!id) {
        return Built::Failure(id.Error());
    }

    const Guid skipped[] = {source_.function.input->id, source_.function.output != nullptr
                                                            ? source_.function.output->id
                                                            : source_.function.input->id};
    auto prepared = copy_.Prepare(*source_.function.graph, id.Value(), skipped, rebase_);
    if (!prepared || prepared.Value().problem != ControlRigConversionProblem::None) {
        return prepared;
    }

    result_.graph = id.Value();
    if (auto read = ReadCallValues(); !read) {
        return Built::Failure(read.Error());
    }

    if (auto named = NameBoundaries(); !named) {
        return Built::Failure(named.Error());
    }

    if (auto found = FindParts(); !found) {
        return Built::Failure(found.Error());
    }

    if (auto separated = SeparateVariables(); !separated) {
        return Built::Failure(separated.Error());
    }

    auto written = Write();
    return written ? Built::Success(result_) : Built::Failure(written.Error());
}

Result<ControlRigConversionResult> BuildFunctionToCollapsedCommands(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout* layout,
    const ControlRigCatalog& catalog, Guid self, const ControlRigFunctionSource* functions,
    Guid graph, Guid call, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept {
    using Built = Result<ControlRigConversionResult>;
    auto called = ControlRigCalledFunction::Find(view, catalog, self, functions, graph, call,
                                                 out.GetAllocator());
    if (!called) {
        return Built::Failure(called.Error());
    }

    const ControlRigCalledFunction& found = called.Value();
    if (!found.nodes.isValid) {
        return Built::Success(
            ControlRigConversionFailure(ControlRigConversionProblem::FunctionMissing, graph, call));
    }

    const nodegraph::Graph* const context =
        nodegraph::FindContextGraph(view.Document(), *found.graph);
    const nodegraph::GraphReadView functionView(*found.document, view.Registry());
    ControlRigFunctionToCollapsed conversion(
        catalog,
        {view, layout, *found.graph, context != nullptr ? *context : *found.graph, *found.call,
         functionView, found.rig == Guid{} ? layout : functions->FindLayout(found.rig),
         found.nodes},
        self, found.rig, ids, out);
    return conversion.Build();
}

} // namespace rocks
