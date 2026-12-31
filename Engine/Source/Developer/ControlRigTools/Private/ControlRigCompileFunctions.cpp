#include "ControlRigCompilation.h"
#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <ControlRigTools/ControlRigTypeRecord.h>

#include <ControlRig/ControlRigVariable.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigVariableLink.generated.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>

// 함수를 부르는 자리에 펼친다(Docs/Design/ControlRig 16장). 펼친 함수는 nodes_의 새 칸들이고,
// 문서의 노드는 부르는 자리들이 함께 가리킨다.
namespace rocks {

namespace {

// 함수가 함수를 부르는 깊이다. 컴파일러의 스택을 지킨다.
constexpr uint32 MaxFunctionDepth = 32;
// 펼친 함수들의 노드의 합이다. 작은 문서도 서로 여러 번 부르면 매우 커진다.
constexpr usize MaxFunctionNodes = 65536;

} // namespace

// --- 찾기 ---

Result<void> ControlRigCompilation::OpenCall(uint32 node) noexcept {
    if (IsProbe(node)) {
        // 출력을 모두 읽는 것으로 하고 본다. 출력은 핀의 끝에 있다.
        for (uint32 pin = 0; pin < PinsOf(node).Size(); ++pin) {
            const RigNodePin& each = PinsOf(node)[pin].pin;
            uses_[nodes_[node].firstUse + pin].isRead =
                each.kind != RigPinKind::Execution && each.direction == RigPinDirection::Output;
        }

        Array<nodegraph::FlattenProblem> problems(allocator_);
        const ControlRigCompileDocument& document = library_.Main();
        auto graph = library_.OpenGraph(document, checked_.graph->id, problems);
        return graph ? OpenFunction(node, document, *graph.Value(), checked_)
                     : Result<void>::Failure(graph.Error());
    }

    auto properties = OpenRigNodeProperties(
        nodes_[node].type->Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto rig = properties ? properties.Value().ReadGuid("rig", Guid{})
                          : Result<Guid>::Failure(properties.Error());
    auto id =
        rig ? properties.Value().ReadGuid("function", Guid{}) : Result<Guid>::Failure(rig.Error());
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    const ControlRigCompileDocument& caller = GraphOf(node).Document();
    if (library_.Find(rig.Value(), caller) == nullptr) {
        return Report(Code::FunctionMissing, node, Name(),
                      "The rig that has the function is not found");
    }

    auto document = library_.Open(rig.Value(), caller);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    if (document.Value() == nullptr) {
        return Report(Code::FunctionInvalid, node, Name(),
                      "The rig that has the function is broken. Open it and fix its errors");
    }

    const ControlRigFunctionNodes function =
        FindControlRigFunction(document.Value()->Document(), id.Value(), input_.catalog);
    if (function.graph == nullptr) {
        return Report(Code::FunctionMissing, node, Name(), "The function is not found");
    }

    if (!function.isValid) {
        return Report(Code::FunctionInvalid, node, Name(),
                      "The graph of the function needs one Function Input and at most one Function "
                      "Output");
    }

    Array<nodegraph::FlattenProblem> problems(allocator_);
    auto graph = library_.OpenGraph(*document.Value(), id.Value(), problems);
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    return graph.Value() != nullptr
               ? OpenFunction(node, *document.Value(), *graph.Value(), function)
               : ReportFunctionProblems(node, *document.Value(), problems.View());
}

Result<void> ControlRigCompilation::ReportFunctionProblems(
    uint32 node, const ControlRigCompileDocument& document,
    Span<const nodegraph::FlattenProblem> problems) noexcept {
    bool hasLoop = false;
    for (const nodegraph::FlattenProblem& problem : problems) {
        hasLoop = hasLoop || problem.kind == nodegraph::FlattenProblemKind::Loop;
    }

    // 편집기가 열고 있는 문서의 함수면 그 자리에도 알린다. 검사하는 중이면 CheckFunction이 그
    // 함수를 볼 때 알린다.
    if (!IsChecking() && &document == &library_.Main()) {
        if (auto reported =
                ReportFlattenProblems(problems, nodegraph::GraphDiagnosticSeverity::Error);
            !reported) {
            return reported;
        }
    }

    return hasLoop ? Report(Code::Cycle, node, Name(),
                            "The function has a cycle that has only collapsed graphs and reroute "
                            "nodes")
                   : Report(Code::CollapsedInvalid, node, Name(),
                            "The function has a collapsed graph that cannot be expanded");
}

Result<void> ControlRigCompilation::OpenFunction(uint32 node,
                                                 const ControlRigCompileDocument& document,
                                                 const ControlRigCompileGraph& graph,
                                                 const ControlRigFunctionNodes& function) noexcept {
    uint32 depth = 1;
    for (uint32 scope = nodes_[node].scope; scope != 0; scope = nodes_[scopes_[scope].call].scope) {
        if (scopes_[scope].graph == &graph) {
            return Report(Code::FunctionCycle, node, Name(), "The function runs itself");
        }

        ++depth;
    }

    const usize mainNodes = scopes_[0].graph->Source().nodes.Size();
    if (depth > MaxFunctionDepth ||
        nodes_.Size() - mainNodes + graph.Source().nodes.Size() > MaxFunctionNodes) {
        return Stop(Code::FunctionTooLarge, node,
                    "The functions call each other too deeply or have too many nodes");
    }

    auto properties =
        OpenRigNodeProperties(input_.catalog.Find(function.input->type)->Properties()(),
                              function.input->properties.bytes.View(), allocator_);
    auto isPublic = properties ? properties.Value().ReadBool("isPublic", false)
                               : Result<bool>::Failure(properties.Error());
    // 읽을 수 없으면 아래에서 Function Input을 열 때 진단한다.
    if (!isPublic && !IsControlRigDocumentError(isPublic.Error())) {
        return Result<void>::Failure(isPublic.Error());
    }

    if (isPublic && !isPublic.Value() && !IsProbe(node) && &document != &GraphOf(node).Document()) {
        return Report(Code::FunctionNotPublic, node, Name(),
                      "The function is not public. Only its own rig can use it");
    }

    const auto index = static_cast<uint32>(scopes_.Size());
    if (auto added = AddScope(graph, node); !added) {
        return added;
    }

    Scope& scope = scopes_[index];
    scope.input = scope.firstNode + graph.IndexOf(function.input->id);
    scope.output =
        function.output != nullptr ? scope.firstNode + graph.IndexOf(function.output->id) : None;
    nodes_[node].callee = index;
    for (uint32 each = scope.firstNode; each < nodes_.Size(); ++each) {
        const ControlRigCatalogNode* const type = nodes_[each].type;
        if (type == nullptr || type->flow == nullptr || !IsControlRigEvent(type->flow->kind)) {
            continue;
        }

        if (auto reported =
                Report(Code::FunctionInvalid, each, Name(), "An event cannot be inside a function");
            !reported) {
            return reported;
        }
    }

    const uint32 ends[] = {scope.input, scope.output};
    for (const uint32 end : ends) {
        if (end == None) {
            continue;
        }

        if (auto opened = Open(end); !opened) {
            return opened;
        }

        if (auto reached = Reach(end); !reached) {
            return reached;
        }
    }

    if (!nodes_[scope.input].pins || (scope.output != None && !nodes_[scope.output].pins)) {
        return Result<void>::Success();
    }

    const bool isExecuted = HasExecutionPin(scope.input);
    if (scope.output != None && isExecuted != HasExecutionPin(scope.output)) {
        return Report(Code::FunctionInvalid, scope.output, Name(),
                      "Function Input and Function Output do not agree on whether the function is "
                      "pure");
    }

    // 문서를 준비할 때 함수의 핀으로 맞추었다. 아니면 컴파일러가 틀린 것이다.
    const usize executions = isExecuted ? 2 : 0;
    const usize outputs =
        scope.output != None ? PinsOf(scope.output).Size() - (isExecuted ? 1 : 0) : 0;
    if (PinsOf(node).Size() !=
        executions + PinsOf(scope.input).Size() - (isExecuted ? 1 : 0) + outputs) {
        return Report(Code::InternalError, node, Name(),
                      "The pins of the node do not match the function");
    }

    return AddLocals(index);
}

Result<void> ControlRigCompilation::AddLocals(uint32 scope) noexcept {
    const uint32 node = scopes_[scope].input;
    auto properties = OpenRigNodeProperties(
        nodes_[node].type->Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto list = properties ? properties.Value().OpenStructArray(
                                 "locals", GeneratedType<ControlRigVariable>::Schema())
                           : Result<nodegraph::NodePropertyList>::Failure(properties.Error());
    const auto fail = [&](ErrorCode error) noexcept {
        return IsControlRigDocumentError(error)
                   ? Report(Code::InvalidProperties, node, Name(),
                            "The properties of the node cannot be read")
                   : Result<void>::Failure(error);
    };
    if (!list) {
        return fail(list.Error());
    }

    scopes_[scope].firstLocal = static_cast<uint32>(storages_.Size());
    Array<double> numbers(allocator_);
    Array<StringView> texts(allocator_);
    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto source = list.Value().Element(index);
        auto type = source ? ControlRigTypeRecord::Read(source.Value())
                           : Result<ControlRigTypeRecord>::Failure(source.Error());
        auto text =
            type ? source.Value().ReadText("name") : Result<StringView>::Failure(type.Error());
        if (!text) {
            return fail(text.Error());
        }

        if (auto read = ReadControlRigValueField(source.Value(), "defaultValue", numbers, texts);
            !read) {
            return fail(read.Error());
        }

        auto name = names_.TryIntern(text.Value());
        auto enumType = names_.TryIntern(type.Value().enumType);
        if (!name || !enumType) {
            return Result<void>::Failure(!name ? name.Error() : enumType.Error());
        }

        ControlRigVariable variable(allocator_);
        variable.name = text.Value().IsEmpty() ? Name() : name.Value();
        variable.type = type.Value().type;
        variable.isArray = type.Value().isArray;
        variable.enumType = type.Value().enumType.IsEmpty() ? Name() : enumType.Value();
        if (auto copied = variable.defaultValue.numbers.TryAppend(numbers.View()); !copied) {
            return copied;
        }

        for (const StringView each : texts) {
            auto value = each.IsEmpty() ? Result<Name>::Success(Name()) : names_.TryIntern(each);
            auto added = value ? variable.defaultValue.names.TryPushBack(value.Value())
                               : Result<void>::Failure(value.Error());
            if (!added) {
                return added;
            }
        }

        for (uint32 other = 0; other < scopes_[scope].localCount; ++other) {
            if (!variable.name.IsNone() &&
                storages_[scopes_[scope].firstLocal + other].name == variable.name) {
                return Report(Code::DuplicateVariable, node, variable.name,
                              "Another local variable has the same name");
            }
        }

        auto storage = ReadVariable(variable, node);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        // 틀린 변수도 자리를 두어 그것을 쓰는 노드를 또 진단하지 않는다.
        if (!storage.Value().initial.IsNone()) {
            auto work = NewWork(storage.Value().type);
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            storage.Value().place = work.Value();
        }

        if (auto added = storages_.TryPushBack(storage.Value()); !added) {
            return added;
        }

        ++scopes_[scope].localCount;
    }

    return Result<void>::Success();
}

Result<Optional<Name>> ControlRigCompilation::FindOuterVariable(uint32 call, Name inner) noexcept {
    using Found = Result<Optional<Name>>;
    auto properties = OpenRigNodeProperties(
        nodes_[call].type->Properties()(), nodes_[call].graph->properties.bytes.View(), allocator_);
    auto list = properties ? properties.Value().OpenStructArray(
                                 "variables", GeneratedType<ControlRigVariableLink>::Schema())
                           : Result<nodegraph::NodePropertyList>::Failure(properties.Error());
    if (!list) {
        return Found::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto link = list.Value().Element(index);
        auto from =
            link ? link.Value().ReadText("inner") : Result<StringView>::Failure(link.Error());
        auto to = from ? link.Value().ReadText("outer") : Result<StringView>::Failure(from.Error());
        if (!to) {
            return Found::Failure(to.Error());
        }

        if (from.Value().IsEmpty() || to.Value().IsEmpty()) {
            continue;
        }

        auto name = names_.TryIntern(from.Value());
        auto outer = names_.TryIntern(to.Value());
        if (!name || !outer) {
            return Found::Failure(!name ? name.Error() : outer.Error());
        }

        if (name.Value() == inner) {
            return Found::Success(Optional<Name>(outer.Value()));
        }
    }

    return Found::Success(Optional<Name>());
}

// --- 핀 ---

bool ControlRigCompilation::HasExecutionPin(uint32 node) const noexcept {
    for (const ControlRigNodePin& pin : PinsOf(node)) {
        if (pin.pin.kind == RigPinKind::Execution) {
            return true;
        }
    }

    return false;
}

uint32 ControlRigCompilation::CallPinOf(uint32 output, uint32 pin) const noexcept {
    // 부르는 노드의 핀은 출력들로 끝난다.
    const uint32 call = scopes_[nodes_[output].scope].call;
    return static_cast<uint32>(PinsOf(call).Size() - PinsOf(output).Size()) + pin;
}

bool ControlRigCompilation::IsCallPinRead(uint32 output, uint32 pin) const noexcept {
    const uint32 call = scopes_[nodes_[output].scope].call;
    return uses_[nodes_[call].firstUse + CallPinOf(output, pin)].isRead;
}

Result<void> ControlRigCompilation::ReadFunctionDefault(uint32 node, uint32 pin,
                                                        ControlRigValue& out) noexcept {
    // 부르는 노드도 Function Output도 실행 입력 뒤에 입력들이 온다.
    const uint32 index = pin - (HasExecutionPin(node) ? 1 : 0);
    const StringView field = IsFlow(node, Kind::CallFunction) ? "inputs" : "outputs";
    auto properties = OpenRigNodeProperties(
        nodes_[node].type->Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto list = properties ? properties.Value().OpenStructArray(
                                 field, GeneratedType<ControlRigFunctionPin>::Schema())
                           : Result<nodegraph::NodePropertyList>::Failure(properties.Error());
    auto source = list ? list.Value().Element(index)
                       : Result<nodegraph::NodePropertyReader>::Failure(list.Error());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    Array<StringView> texts(allocator_);
    if (auto read = ReadControlRigValueField(source.Value(), "defaultValue", out.numbers, texts);
        !read) {
        return read;
    }

    for (const StringView text : texts) {
        auto name = text.IsEmpty() ? Result<Name>::Success(Name()) : names_.TryIntern(text);
        auto added =
            name ? out.names.TryPushBack(name.Value()) : Result<void>::Failure(name.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// --- 명령 ---

Result<void> ControlRigCompilation::BindInputs(uint32 node) noexcept {
    const Scope& scope = scopes_[nodes_[node].callee];
    if (auto added = AddPlaces(scope.input); !added) {
        return added;
    }

    // 두 노드 모두 실행 핀이 있으면 첫째라 입력의 번호가 같다.
    const bool isPure = IsValueNode(node);
    for (uint32 pin = isPure ? 0 : 1; pin < PinsOf(scope.input).Size(); ++pin) {
        if (!uses_[nodes_[scope.input].firstUse + pin].isRead) {
            continue;
        }

        auto place = ReadInput(node, pin);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        // 함수가 그 변수를 고쳐도 입력은 부를 때의 값이다. 값 함수는 아무것도 고치지 않는다.
        if (!isPure && IsStorage(place.Value())) {
            auto work = NewWork(TypeOf(node, pin));
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            RigProgramCopy copy;
            copy.source = place.Value();
            copy.target = work.Value();
            if (auto copied = EmitCopy(copy); !copied) {
                return copied;
            }

            place = Move(work);
        }

        PlaceOf(scope.input, pin) = place.Value();
    }

    for (uint32 index = 0; index < scope.localCount; ++index) {
        const Storage& local = storages_[scope.firstLocal + index];
        if (!local.isUsed) {
            continue;
        }

        RigProgramCopy copy;
        copy.source = local.initial;
        copy.target = local.place;
        if (auto copied = EmitCopy(copy); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitPureCall(uint32 node) noexcept {
    if (auto entered = EnterNesting(); !entered) {
        return entered;
    }

    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    if (auto bound = BindInputs(node); !bound) {
        return bound;
    }

    const uint32 output = scopes_[nodes_[node].callee].output;
    const uint32 count = output != None ? static_cast<uint32>(PinsOf(output).Size()) : 0;
    for (uint32 pin = 0; pin < count; ++pin) {
        if (!IsCallPinRead(output, pin)) {
            continue;
        }

        if (auto ensured = EnsureInput(output, pin); !ensured) {
            return ensured;
        }

        auto place = ReadInput(output, pin);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        // 변수를 읽은 것이면 지금의 값을 담는다. 나머지는 바뀌지 않으므로 그대로 쓴다.
        if (IsStorage(place.Value())) {
            auto work = NewWork(TypeOf(output, pin));
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            RigProgramCopy copy;
            copy.source = place.Value();
            copy.target = work.Value();
            if (auto copied = EmitCopy(copy); !copied) {
                return copied;
            }

            place = Move(work);
        }

        PlaceOf(node, CallPinOf(output, pin)) = place.Value();
    }

    --nesting_;
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitCallFunction(uint32 node) noexcept {
    const uint32 callee = nodes_[node].callee;
    const uint32 output = scopes_[callee].output;
    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    if (auto bound = BindInputs(node); !bound) {
        return bound;
    }

    // 출력은 언제나 자기 자리에 있다. 남의 자리를 함께 쓰면, 돌지 않은 부르기의 출력을 기본값으로
    // 되돌릴 때 그 값까지 지운다.
    bool isRead = false;
    const uint32 count = output != None ? static_cast<uint32>(PinsOf(output).Size()) : 0;
    for (uint32 pin = 1; pin < count; ++pin) {
        if (!IsCallPinRead(output, pin)) {
            continue;
        }

        auto work = NewWork(TypeOf(output, pin));
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        PlaceOf(node, CallPinOf(output, pin)) = work.Value();
        isRead = true;
    }

    const uint32 start = Here();
    const uint32 outerBase = loopBase_;
    loopBase_ = loopDepth_;
    if (auto emitted = EmitNested(NextOf(scopes_[callee].input)); !emitted) {
        return emitted;
    }

    loopBase_ = outerBase;
    const uint32 outputBlock = scopes_[callee].outputBlock;
    if (!isRead || outputBlock == block_) {
        return Result<void>::Success();
    }

    if (outputBlock == None && IsProbe(node)) {
        // 읽는 노드가 없다. 돌지 않는 것은 WarnUnexecuted가 알렸다.
        return Result<void>::Success();
    }

    if (outputBlock == None) {
        return Report(Code::ValueNotReady, output, Name(),
                      "The outputs of the function are used but this node does not run. Connect it "
                      "to the execution line");
    }

    // 갈래나 반복 안에 있어 돌지 않을 수 있다. 부를 때마다 한 번 되돌린다. 반복 안에서는 되돌리지
    // 않으므로 마지막으로 닿은 때의 값이 남는다.
    for (uint32 pin = 1; pin < count; ++pin) {
        if (!IsCallPinRead(output, pin)) {
            continue;
        }

        if (auto added = InsertReset(TypeOf(output, pin), node,
                                     PlaceOf(node, CallPinOf(output, pin)), start);
            !added) {
            return added;
        }
    }

    return Report(Code::ValueMaybeMissing, output, Name(),
                  "The node may not run. The outputs of the function are then the default of their "
                  "types",
                  nodegraph::GraphDiagnosticSeverity::Warning);
}

Result<void> ControlRigCompilation::EmitFunctionOutput(uint32 node) noexcept {
    const uint32 scope = nodes_[node].scope;
    const uint32 call = scopes_[scope].call;
    scopes_[scope].outputBlock = block_;
    for (uint32 pin = 1; pin < PinsOf(node).Size(); ++pin) {
        if (!IsCallPinRead(node, pin)) {
            continue;
        }

        if (auto ensured = EnsureInput(node, pin); !ensured) {
            return ensured;
        }

        if (auto assigned = AssignInput(node, pin, PlaceOf(call, CallPinOf(node, pin)));
            !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
