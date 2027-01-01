#include "ControlRigCompilation.h"
#include "ControlRigCompileUnused.h"

#include <ContentHashing/ContentHasher.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigSourceMap.h>
#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 문서의 확인, 그래프의 색인, 결과의 확인이다.
namespace rocks {

ControlRigCompilation::ControlRigCompilation(ControlRigCompileLibrary& library, Reported& reported,
                                             Allocator& allocator,
                                             nodegraph::GraphDiagnosticList& diagnostics) noexcept
    : input_(library.Input()), allocator_(allocator), diagnostics_(diagnostics),
      names_(library.Input().registry.Names()), library_(library), reported_(reported),
      scopes_(allocator), nodes_(allocator), reached_(allocator), connections_(allocator),
      uses_(allocator), ends_(allocator), events_(allocator), calls_(allocator),
      namedEvents_(allocator), variableIndices_(allocator), storages_(allocator),
      instructions_(allocator), instructionNodes_(allocator), operands_(allocator),
      constants_(allocator), constantIndices_(allocator), nextConstants_(allocator),
      pendingNumbers_(allocator), numbers_(allocator), constantNames_(allocator),
      nameIndices_(allocator), works_(allocator), variables_(allocator), programNodes_(allocator),
      programNodeSources_(allocator), copies_(allocator), jumps_(allocator), loops_(allocator),
      programEvents_(allocator), code_(allocator), codeNodes_(allocator), insertions_(allocator),
      insertionKeys_(allocator), blocks_(allocator), places_(allocator), pending_(allocator) {
}

Result<void> ControlRigCompilation::RunSteps(Span<const Step> steps) noexcept {
    for (const Step step : steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }

        if (hasErrors_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::Run(Array<uint8>& out) noexcept {
    if (!input_.catalog.IsCurrent()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    constexpr Step Steps[] = {
        &ControlRigCompilation::CheckDocument,    &ControlRigCompilation::CheckVariables,
        &ControlRigCompilation::OpenDocument,     &ControlRigCompilation::FindEvents,
        &ControlRigCompilation::Gather,           &ControlRigCompilation::SettleAnyTypes,
        &ControlRigCompilation::CheckConnections, &ControlRigCompilation::CheckVariableNodes,
        &ControlRigCompilation::CheckCycles,      &ControlRigCompilation::WalkEvents,
        &ControlRigCompilation::CheckEventCalls,  &ControlRigCompilation::WarnUnexecuted,
        &ControlRigCompilation::MarkLive,         &ControlRigCompilation::EmitEvents,
    };
    if (auto done = RunSteps(Steps); !done) {
        return done;
    }

    if (auto written = Write(out); !written) {
        return written;
    }

    return hasErrors_ ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

Result<void> ControlRigCompilation::CheckDocument() noexcept {
    if (!(input_.document.domain == input_.catalog.Domain())) {
        return Report(Code::WrongDomain, None, Name(), "The document is not a control rig graph");
    }

    nodegraph::GraphViolationList violations(allocator_);
    auto valid = nodegraph::ValidateGraphDocument(input_.document, nullptr, input_.registry,
                                                  allocator_, violations);
    if (valid) {
        return Result<void>::Success();
    }

    if (valid.Error() != ErrorCode::InvalidArgument || violations.items.IsEmpty()) {
        return valid;
    }

    hasErrors_ = true;
    return nodegraph::AppendViolationDiagnostics(violations, input_.asset, diagnostics_);
}

Result<void> ControlRigCompilation::OpenDocument() noexcept {
    auto document = library_.OpenMain();
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    const Guid mainGraph = input_.document.mainGraph;
    Array<nodegraph::FlattenProblem> problems(allocator_);
    auto main = library_.OpenGraph(*document.Value(), mainGraph, problems);
    if (!main) {
        // 주 그래프가 있는지는 불변식(GI12)이 본다.
        return Result<void>::Failure(main.Error() == ErrorCode::NotFound ? ErrorCode::CorruptData
                                                                         : main.Error());
    }

    if (main.Value() == nullptr) {
        hasErrors_ = true;
        return ReportFlattenProblems(problems.View(), nodegraph::GraphDiagnosticSeverity::Error);
    }

    return AddScope(*main.Value());
}

Result<void> ControlRigCompilation::AddScope(const ControlRigCompileGraph& graph,
                                             uint32 call) noexcept {
    const auto scope = static_cast<uint32>(scopes_.Size());
    Scope opened;
    opened.graph = &graph;
    opened.firstNode = static_cast<uint32>(nodes_.Size());
    opened.call = call;
    if (auto added = scopes_.TryPushBack(opened); !added) {
        return added;
    }

    const Array<nodegraph::GraphNode>& sources = graph.Source().nodes;
    for (const nodegraph::GraphNode& source : sources) {
        Node node;
        node.graph = &source;
        node.type = input_.catalog.Find(source.type);
        node.scope = scope;
        if (auto added = nodes_.TryPushBack(Move(node)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

RigProgramTables ControlRigCompilation::Tables() const noexcept {
    RigProgramTables tables;
    tables.instructions = instructions_.View();
    tables.operands = operands_.View();
    tables.constants = constants_.View();
    tables.numbers = numbers_.View();
    tables.names = constantNames_.View();
    tables.works = works_.View();
    tables.variables = variables_.View();
    tables.nodes = programNodes_.View();
    tables.copies = copies_.View();
    tables.jumps = jumps_.View();
    tables.loops = loops_.View();
    tables.events = programEvents_.View();
    return tables;
}

Result<void> ControlRigCompilation::Write(Array<uint8>& out) noexcept {
    auto written = WriteRigProgram(Tables(), names_, out);
    if (!written && written.Error() != ErrorCode::CapacityExceeded) {
        return written;
    }

    if (!written || out.Size() > RigMaxProgramBytes) {
        return Report(Code::ProgramTooLarge, None, Name(), "The compiled rig is too large");
    }

    // 게임이 읽는 길로 다시 읽어 본다. 여기서 걸리면 문서가 아니라 컴파일러가 틀린 것이다.
    auto loaded = LoadRigProgram(out.View(), input_.catalog.Nodes(), names_, allocator_);
    if (loaded) {
        return Result<void>::Success();
    }

    return IsControlRigDocumentError(loaded.Error())
               ? ReportFormat(Code::InternalError, None, Name(),
                              "The compiled program cannot be read back (error {})",
                              static_cast<uint32>(loaded.Error()))
               : Result<void>::Failure(loaded.Error());
}

Result<void> ControlRigCompilation::FillSourceMap(Span<const uint8> program,
                                                  ControlRigSourceMap& out) const noexcept {
    out.Clear();
    for (const uint32 node : programNodeSources_) {
        if (auto added = out.nodes.TryPushBack(SourceOf(node)); !added) {
            return added;
        }
    }

    for (const uint32 node : instructionNodes_) {
        if (auto added = out.instructions.TryPushBack(SourceOf(node)); !added) {
            return added;
        }
    }

    for (const Scope& scope : scopes_) {
        if (scope.call == None) {
            continue;
        }

        if (auto added = out.calls.TryPushBack(SourceOf(scope.call)); !added) {
            return added;
        }
    }

    out.program = ContentHasher::Hash(program);
    return Result<void>::Success();
}

uint32 ControlRigCompilation::IndexOf(uint32 node, Guid id) const noexcept {
    const Scope& scope = scopes_[nodes_[node].scope];
    const uint32 found = scope.graph->IndexOf(id);
    return found != ControlRigCompileGraph::NoNode ? scope.firstNode + found : None;
}

bool ControlRigCompilation::IsFlow(uint32 node, Kind kind) const noexcept {
    const ControlRigCatalogNode* const type = nodes_[node].type;
    return type != nullptr && type->flow != nullptr && type->flow->kind == kind;
}

bool ControlRigCompilation::IsLoop(uint32 node) const noexcept {
    return IsFlow(node, Kind::ForLoop) || IsFlow(node, Kind::ForEach);
}

bool ControlRigCompilation::IsValueNode(uint32 node) const noexcept {
    const ControlRigCatalogNode* const type = nodes_[node].type;
    if (type == nullptr) {
        return false;
    }

    if (IsFlow(node, Kind::CallFunction)) {
        return nodes_[node].pins && !HasExecutionPin(node);
    }

    return type->flow != nullptr ? IsFlow(node, Kind::If) || IsFlow(node, Kind::Select) ||
                                       IsFlow(node, Kind::Constant)
                                 : type->node.type.kind == RigNodeKind::Pure;
}

Result<bool> ControlRigCompilation::IsExecuted(uint32 node) const noexcept {
    const ControlRigCatalogNode& type = *nodes_[node].type;
    if (type.flow == nullptr) {
        return Result<bool>::Success(type.node.type.kind == RigNodeKind::Execution);
    }

    switch (type.flow->kind) {
    case Kind::Construction:
    case Kind::Forward:
    case Kind::Backward:
    case Kind::Interaction:
    case Kind::PostConstruction:
    case Kind::PreForward:
    case Kind::PostForward:
    case Kind::Connect:
    case Kind::NamedEvent:
    case Kind::If:
    case Kind::Select:
    case Kind::GetVariable:
    case Kind::Constant:
    case Kind::FunctionInput:
        return Result<bool>::Success(false);
    case Kind::CallFunction:
    case Kind::FunctionOutput:
        break;
    default:
        return Result<bool>::Success(true);
    }

    // 닿지 않은 노드는 열지 않았으므로 핀이 없다.
    auto properties = OpenRigNodeProperties(
        type.Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto isPure = properties ? properties.Value().ReadBool("isPure", false)
                             : Result<bool>::Failure(properties.Error());
    if (!isPure) {
        return isPure.Error() == ErrorCode::OutOfMemory ? Move(isPure)
                                                        : Result<bool>::Success(false);
    }

    return Result<bool>::Success(!isPure.Value());
}

Span<const ControlRigNodePin> ControlRigCompilation::PinsOf(uint32 node) const noexcept {
    const UniquePtr<ControlRigNodePinList>& pins = nodes_[node].pins;
    return pins ? pins->View() : Span<const ControlRigNodePin>();
}

uint32 ControlRigCompilation::FindPinIndex(uint32 node, StringView key) const noexcept {
    const Span<const ControlRigNodePin> pins = PinsOf(node);
    for (uint32 index = 0; index < pins.Size(); ++index) {
        if (pins[index].pin.key == key) {
            return index;
        }
    }

    return None;
}

uint32 ControlRigCompilation::TargetOf(uint32 node, StringView key) const noexcept {
    return uses_[nodes_[node].firstUse + FindPinIndex(node, key)].target;
}

uint32 ControlRigCompilation::NextOf(uint32 node) const noexcept {
    const Span<const ControlRigNodePin> pins = PinsOf(node);
    for (uint32 index = 0; index < pins.Size(); ++index) {
        if (pins[index].pin.kind == RigPinKind::Execution &&
            pins[index].pin.direction == RigPinDirection::Output) {
            return uses_[nodes_[node].firstUse + index].target;
        }
    }

    return None;
}

bool ControlRigCompilation::HasAnyPin(uint32 node) const noexcept {
    for (const ControlRigNodePin& pin : PinsOf(node)) {
        if (IsRigAnyPinType(pin.type)) {
            return true;
        }
    }

    return false;
}

nodegraph::PinTypeId ControlRigCompilation::TypeOf(uint32 node, uint32 pin) const noexcept {
    const nodegraph::PinTypeId type = PinsOf(node)[pin].type;
    return IsRigAnyPinType(type) ? RigPinTypeAs(nodes_[node].element, type == RigAnyArrayPinType ||
                                                                          nodes_[node].isAnyArray)
                                 : type;
}

nodegraph::PinTypeId ControlRigCompilation::TypeOf(uint32 node, uint32 pin,
                                                   RigValueComponent component) const noexcept {
    const nodegraph::PinTypeId type = TypeOf(node, pin);
    RigComponentLayout layout;
    return component != RigValueComponent::Whole &&
                   FindRigValueComponent(RigPinValueType(type), component, layout)
               ? RigPinTypeOf(layout.type, false)
               : type;
}

StringView ControlRigCompilation::TypeName(nodegraph::PinTypeId type) const noexcept {
    const Span<const nodegraph::PinTypeInfo> types = input_.catalog.PinTypes().Table().types;
    return type < types.Size() ? types[type].name : StringView("None");
}

ControlRigSourceNode ControlRigCompilation::SourceOf(uint32 node, Name* pin) const noexcept {
    ControlRigSourceNode source = GraphOf(node).SourceOf(nodes_[node].graph->id, pin);
    source.asset = IsOwnNode(node) ? Guid{} : GraphOf(node).Document().Asset();
    // 첫 scope는 주 그래프라 calls에 없다.
    source.call = nodes_[node].scope != 0 ? nodes_[node].scope - 1 : ControlRigSourceNode::NoCall;
    return source;
}

Result<void> ControlRigCompilation::Report(Code code, uint32 node, Name pin, StringView message,
                                           nodegraph::GraphDiagnosticSeverity severity) noexcept {
    const bool isError = severity == nodegraph::GraphDiagnosticSeverity::Error;
    hasErrors_ = hasErrors_ || isError;
    if (node == None) {
        // 검사하는 중이면 앞의 컴파일이 이미 적었다.
        return IsChecking()
                   ? Result<void>::Success()
                   : AddDiagnostic(code, severity, input_.document.mainGraph, Guid{}, pin, message);
    }

    // 편집기가 열고 있는 문서의 노드라야 찾아갈 수 있다.
    uint32 place = node;
    while (place != None && !IsProbe(place) && !IsOwnNode(place)) {
        place = scopes_[nodes_[place].scope].call;
    }

    if (place == None) {
        // 검사하려고 만든 이벤트다. 함수 전체의 잘못이므로 시작 노드에 알린다.
        node = probe_;
        place = probe_;
    }

    // 없는 요소는 부르는 rig의 것이라 그 rig를 컴파일해서는 알 수 없다.
    if (place != node && !isError && code != Code::UnknownElement) {
        return Result<void>::Success();
    }

    // 값 노드는 블록마다 다시 만들고 함수는 부르는 자리마다 펼치므로 같은 잘못을 여러 번 만난다.
    const nodegraph::GraphNode* const at = IsProbe(node) ? checked_.input : nodes_[node].graph;
    uint64 key = HashCombine(Hash<Name>{}(pin), reinterpret_cast<usize>(at));
    key = HashCombine(key, place == node ? reinterpret_cast<usize>(at)
                                         : reinterpret_cast<usize>(nodes_[place].graph));
    key = HashCombine(key, static_cast<uint64>(code));
    auto added = reported_.FindOrAdd(key, uint32(node));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
        return Result<void>::Success();
    }

    if (IsProbe(node)) {
        // 부르는 노드의 핀은 Function Input의 것이다.
        return AddDiagnostic(code, severity, checked_.graph->id, checked_.input->id, pin, message);
    }

    if (place == node) {
        const ControlRigSourceNode source = SourceOf(node, &pin);
        return AddDiagnostic(code, severity, source.graph, source.node, pin, message);
    }

    auto properties =
        OpenRigNodeProperties(nodes_[place].type->Properties()(),
                              nodes_[place].graph->properties.bytes.View(), allocator_);
    auto name = properties ? properties.Value().ReadText("name")
                           : Result<StringView>::Failure(properties.Error());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    StringBuilder<> text(allocator_);
    if (auto built = text.TryAppendFormat("In the function '{}': {}", name.Value(), message);
        !built) {
        return built;
    }

    const ControlRigSourceNode source = SourceOf(place);
    return AddDiagnostic(code, severity, source.graph, source.node, Name(), text.View());
}

Result<void>
ControlRigCompilation::ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems,
                                             nodegraph::GraphDiagnosticSeverity severity) noexcept {
    for (const nodegraph::FlattenProblem& problem : problems) {
        const Code code = problem.kind == nodegraph::FlattenProblemKind::Loop
                              ? Code::Cycle
                              : Code::CollapsedInvalid;
        // 함수는 부르는 자리마다 열므로 같은 문제를 여러 번 만난다.
        const uint64 key =
            HashCombine(Hash<Guid>{}(problem.node), static_cast<uint64>(problem.kind));
        auto first = reported_.FindOrAdd(key, uint32(None));
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        if (first.Value().outcome == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (auto added = AddDiagnostic(code, severity, problem.graph, problem.node, Name(),
                                       nodegraph::FlattenProblemMessage(problem.kind));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::AddDiagnostic(Code code,
                                                  nodegraph::GraphDiagnosticSeverity severity,
                                                  Guid graph, Guid node, Name pin,
                                                  StringView message) noexcept {
    const bool isLowered = IsChecking() && !input_.reportsUnusedErrors;
    return diagnostics_.Add(isLowered ? nodegraph::GraphDiagnosticSeverity::Warning : severity,
                            static_cast<uint32>(code), input_.asset, graph, node, pin, message);
}

Result<void> ControlRigCompilation::Stop(Code code, uint32 node, StringView message) noexcept {
    if (auto reported = Report(code, node, Name(), message); !reported) {
        return reported;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CompileControlRigGraph(const ControlRigCompileInput& input, Allocator& allocator,
                                    nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                                    ControlRigSourceMap* sourceMap) noexcept {
    out.Clear();
    if (sourceMap != nullptr) {
        sourceMap->Clear();
    }

    ControlRigCompileLibrary library(input, allocator);
    ControlRigCompilation::Reported reported(allocator);
    ControlRigCompilation compilation(library, reported, allocator, diagnostics);
    auto compiled = compilation.Run(out);
    if (compiled && sourceMap != nullptr) {
        compiled = compilation.FillSourceMap(out.View(), *sourceMap);
    }

    if (compiled) {
        compiled = CheckUnusedControlRigFunctions(library, reported, allocator, diagnostics);
    }

    if (!compiled) {
        out.Clear();
        if (sourceMap != nullptr) {
            sourceMap->Clear();
        }
    }

    return compiled;
}

} // namespace rocks
