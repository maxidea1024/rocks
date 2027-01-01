#include "AnimationGraphCompilation.h"

#include "AnimationGraphPlacement.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <NodeGraph/GraphValidation.h>

// 문서의 확인, 그래프의 색인, 결과의 확인이다.
namespace rocks {

namespace {

StringView MissingResultMessage(AnimationGraphRole role) noexcept {
    switch (role) {
    case AnimationGraphRole::StateMachine:
        return "The state machine has no entry";
    case AnimationGraphRole::Condition:
        return "The condition has no result";
    case AnimationGraphRole::Main:
    case AnimationGraphRole::State:
    case AnimationGraphRole::Transition:
        break;
    }

    return "The graph has no output";
}

StringView DuplicateResultMessage(AnimationGraphRole role) noexcept {
    switch (role) {
    case AnimationGraphRole::StateMachine:
        return "The state machine has more than one entry";
    case AnimationGraphRole::Condition:
        return "The condition has more than one result";
    case AnimationGraphRole::Main:
    case AnimationGraphRole::State:
    case AnimationGraphRole::Transition:
        break;
    }

    return "The graph has more than one output";
}

// role인 그래프와 함께 생기는 노드인지다.
bool IsResultOf(AnimationGraphRole role, AnimationNodeKind kind) noexcept {
    switch (role) {
    case AnimationGraphRole::StateMachine:
        return kind == AnimationNodeKind::StateEntry;
    case AnimationGraphRole::Condition:
        return kind == AnimationNodeKind::ConditionOutput;
    case AnimationGraphRole::Main:
    case AnimationGraphRole::State:
    case AnimationGraphRole::Transition:
        break;
    }

    return kind == AnimationNodeKind::Output;
}

} // namespace

AnimationGraphCompilation::AnimationGraphCompilation(
    const AnimationGraphCompileInput& input, Allocator& allocator,
    nodegraph::GraphDiagnosticList& diagnostics) noexcept
    : input_(input), allocator_(allocator), diagnostics_(diagnostics),
      names_(input.registry.Names()), scopes_(allocator), flats_(allocator), owners_(allocator),
      nodes_(allocator), byId_(allocator), incoming_(allocator), pins_(allocator),
      pinTexts_(allocator), inputs_(allocator), rerouteEnds_(allocator), values_(allocator),
      parameters_(allocator), savedPoses_(allocator), inputPoses_(allocator), calls_(allocator),
      slots_(allocator), syncGroups_(allocator), references_(allocator), assetChecks_(allocator),
      machines_(allocator), machineStates_(allocator), machineTransitions_(allocator),
      machineAliases_(allocator), aliasStates_(allocator), machineOutgoing_(allocator),
      machineNames_(allocator), stateNames_(allocator), links_(allocator), reached_(allocator),
      poseOrder_(allocator), stack_(allocator), tables_(allocator), nodeTypes_(allocator),
      constants_(allocator) {
}

Result<void> AnimationGraphCompilation::Run(Array<uint8>& out) noexcept {
    if (!input_.catalog.IsCurrent()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    using Step = Result<void> (AnimationGraphCompilation::*)() noexcept;
    constexpr Step Steps[] = {
        &AnimationGraphCompilation::CheckDocument,     &AnimationGraphCompilation::CheckParameters,
        &AnimationGraphCompilation::Flatten,           &AnimationGraphCompilation::IndexGraph,
        &AnimationGraphCompilation::FindRoots,         &AnimationGraphCompilation::Gather,
        &AnimationGraphCompilation::LinkMachineInputs, &AnimationGraphCompilation::CheckCycles,
        &AnimationGraphCompilation::CheckNodes,        &AnimationGraphCompilation::CheckCallCount,
        &AnimationGraphCompilation::CheckPoseUses,     &AnimationGraphCompilation::CheckMachines,
        &AnimationGraphCompilation::CheckSyncGroups,   &AnimationGraphCompilation::OrderPoses,
        &AnimationGraphCompilation::CheckPoseSpaces,   &AnimationGraphCompilation::BuildCommands,
        &AnimationGraphCompilation::BuildPoses,        &AnimationGraphCompilation::BuildMachines,
    };
    for (const Step step : Steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }

        if (hasErrors_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto written = Write(out); !written) {
        return written;
    }

    return hasErrors_ ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckDocument() noexcept {
    if (!(input_.document.domain == input_.catalog.Domain())) {
        return Report(Code::WrongDomain, None, Name(), "The document is not an animation graph");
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

Result<void> AnimationGraphCompilation::CheckParameters() noexcept {
    const usize count = input_.parameters.Size();
    if (count > AnimationMaxParameters) {
        return ReportFormat(Code::TooManyParameters, None, Name(),
                            "The graph has {} parameters. The limit is {}", count,
                            AnimationMaxParameters);
    }

    for (uint32 index = 0; index < count; ++index) {
        const AnimationGraphParameter& parameter = input_.parameters[index];
        if (parameter.name.IsNone()) {
            if (auto reported = ReportFormat(Code::InvalidParameter, None, Name(),
                                             "Parameter {} has no name", index);
                !reported) {
                return reported;
            }

            continue;
        }

        auto added = parameters_.FindOrAdd(parameter.name, uint32(index));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (*added.Value().value != index) {
            if (auto reported = ReportFormat(Code::DuplicateParameter, None, parameter.name,
                                             "Parameters {} and {} have the same name",
                                             *added.Value().value, index);
                !reported) {
                return reported;
            }
        }

        auto text = names_.Acquire(parameter.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        bool isValid = true;
        if (auto checked = CheckPathName(None, parameter.name, text.Value().View(), isValid);
            !checked) {
            return checked;
        }

        // 프로그램에는 이름을 글자로 적는다.
        const Name names[] = {parameter.name, parameter.type == AnimationValueType::Name
                                                  ? parameter.defaultValue.name
                                                  : Name()};
        for (const Name name : names) {
            auto tooLong = IsNameTooLong(name);
            if (!tooLong) {
                return Result<void>::Failure(tooLong.Error());
            }

            if (!tooLong.Value()) {
                continue;
            }

            if (auto reported = ReportFormat(Code::InvalidParameter, None, parameter.name,
                                             "Parameter {} uses a name longer than {} bytes", index,
                                             AnimationMaxNameBytes);
                !reported) {
                return reported;
            }

            break;
        }

        const bool typed = static_cast<uint32>(parameter.type) < AnimationValueTypeCount;
        AnimationValueSlot value =
            typed ? MakeAnimationValueSlot(parameter.type, parameter.defaultValue)
                  : AnimationValueSlot();
        if (!typed || SanitizeAnimationValue(parameter.type, value)) {
            if (auto reported =
                    ReportFormat(Code::InvalidParameter, None, parameter.name,
                                 "The default value of parameter {} is not valid", index);
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::Flatten() noexcept {
    const Array<nodegraph::Graph>& graphs = input_.document.graphs;
    if (auto reserved = flats_.TryReserve(graphs.Size()); !reserved) {
        return reserved;
    }

    // 주 그래프가 처음이고 나머지는 문서의 순서다. 주 그래프를 펼치지 못해도 나머지의 문제를 함께
    // 알린다.
    bool hasMain = false;
    for (const nodegraph::Graph& graph : graphs) {
        if (graph.id == input_.document.mainGraph) {
            hasMain = true;
            if (auto added = AddScope(graph, AnimationGraphRole::Main); !added) {
                return added;
            }
        }
    }

    if (!hasMain) {
        // 불변식(GI12)이 막는다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (const nodegraph::Graph& graph : graphs) {
        const auto role = AnimationRoleOf(graph);
        // 역할을 모르는 그래프는 모르는 종류의 노드만 가질 수 있다(GI17). 그 노드를 쓰면 진단한다.
        if (!role || *role == AnimationGraphRole::Main) {
            continue;
        }

        if (auto added = AddScope(graph, *role); !added) {
            return added;
        }
    }

    algo::Sort(owners_.View(), [](const nodegraph::FlattenedNodeOwner& left,
                                  const nodegraph::FlattenedNodeOwner& right) noexcept {
        return GuidLess(left.node, right.node);
    });
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::AddScope(const nodegraph::Graph& graph,
                                                 AnimationGraphRole role) noexcept {
    Scope scope;
    scope.source = &graph;
    scope.graph = &graph;
    scope.role = role;
    // 상태 기계 그래프에는 접힌 그래프를 둘 수 없다. Open이 그 노드를 진단하게 펴지 않는다.
    if (CanPlaceCommonNodes(role)) {
        auto flat = flats_.TryEmplaceBack(allocator_);
        if (!flat) {
            return Result<void>::Failure(flat.Error());
        }

        Array<nodegraph::FlattenProblem> problems(allocator_);
        auto flattened = nodegraph::FlattenCollapsedGraphs(input_.document, graph, names_,
                                                           *flat.Value(), owners_, problems);
        if (!flattened) {
            return Result<void>::Failure(flattened.Error());
        }

        for (const nodegraph::FlattenProblem& problem : problems) {
            hasErrors_ = true;
            const Code code = problem.kind == nodegraph::FlattenProblemKind::Loop
                                  ? Code::Cycle
                                  : Code::CollapsedInvalid;
            if (auto added = diagnostics_.Add(nodegraph::GraphDiagnosticSeverity::Error,
                                              static_cast<uint32>(code), input_.asset,
                                              problem.graph, problem.node, Name(),
                                              nodegraph::FlattenProblemMessage(problem.kind));
                !added) {
                return added;
            }
        }

        if (!problems.IsEmpty()) {
            return Result<void>::Success();
        }

        if (flattened.Value()) {
            scope.graph = flat.Value();
        } else {
            (void)flats_.TryPopBack();
        }
    }

    return scopes_.TryPushBack(scope);
}

Result<void> AnimationGraphCompilation::IndexGraph() noexcept {
    usize count = 0;
    for (Scope& scope : scopes_) {
        scope.nodes.first = static_cast<uint32>(count);
        scope.nodes.count = static_cast<uint32>(scope.graph->nodes.Size());
        count += scope.graph->nodes.Size();
    }

    if (auto sized = nodes_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = byId_.TryResize(count); !sized) {
        return sized;
    }

    for (uint32 each = 0; each < scopes_.Size(); ++each) {
        const Scope& scope = scopes_[each];
        for (uint32 at = 0; at < scope.nodes.count; ++at) {
            const uint32 index = scope.nodes.first + at;
            nodes_[index].graph = &scope.graph->nodes[at];
            nodes_[index].scope = each;
            byId_[index] = index;
        }
    }

    algo::Sort(byId_.View(), [this](uint32 left, uint32 right) noexcept {
        return GuidLess(nodes_[left].graph->id, nodes_[right].graph->id);
    });

    for (uint32 each = 1; each < scopes_.Size(); ++each) {
        const uint32 owner = IndexOf(scopes_[each].source->ownerNode);
        scopes_[each].owner = owner;
        if (owner == None) {
            continue;
        }

        if (scopes_[each].role == AnimationGraphRole::Transition) {
            nodes_[owner].transitionGraph = each;
        } else {
            nodes_[owner].owned = each;
        }
    }

    return IndexEdges();
}

// 계수 정렬이다. 같은 노드 안에서는 문서의 간선 순서다.
Result<void> AnimationGraphCompilation::IndexEdges() noexcept {
    for (const Scope& scope : scopes_) {
        for (const nodegraph::GraphEdge& edge : scope.graph->edges) {
            const uint32 to = IndexOf(edge.toNode);
            if (to == None) {
                // 불변식(GI1)이 막는다.
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            ++nodes_[to].edges.count;
        }
    }

    uint32 first = 0;
    for (Node& node : nodes_) {
        node.edges.first = first;
        first += node.edges.count;
        node.edges.count = 0;
    }

    if (auto sized = incoming_.TryResize(first); !sized) {
        return sized;
    }

    for (const Scope& scope : scopes_) {
        for (const nodegraph::GraphEdge& edge : scope.graph->edges) {
            AnimationProgramRange& edges = nodes_[IndexOf(edge.toNode)].edges;
            incoming_[edges.first + edges.count++] = &edge;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::FindRoots() noexcept {
    // 진단의 순서가 배열의 순서에 따라 달라지지 않게 id 순으로 본다.
    for (const uint32 index : byId_) {
        const AnimationNodeType* type = input_.catalog.Find(nodes_[index].graph->type);
        if (type == nullptr) {
            continue;
        }

        if (type->kind == AnimationNodeKind::SavePose) {
            if (auto added = AddSavedPose(index); !added) {
                return added;
            }
        }

        if (type->kind == AnimationNodeKind::InputPose) {
            if (auto added = AddInputPose(index); !added) {
                return added;
            }
        }

        Scope& scope = scopes_[nodes_[index].scope];
        if (!IsResultOf(scope.role, type->kind)) {
            continue;
        }

        if (scope.result != None) {
            if (auto reported = ReportClash(Code::DuplicateOutput, scope.result, index,
                                            DuplicateResultMessage(scope.role));
                !reported) {
                return reported;
            }

            continue;
        }

        scope.result = index;
    }

    for (const Scope& scope : scopes_) {
        if (scope.result != None) {
            continue;
        }

        hasErrors_ = true;
        if (auto reported = diagnostics_.Add(
                nodegraph::GraphDiagnosticSeverity::Error, static_cast<uint32>(Code::MissingOutput),
                input_.asset, scope.source->id, Guid{}, Name(), MissingResultMessage(scope.role));
            !reported) {
            return reported;
        }
    }

    output_ = scopes_[0].result;
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::AddSavedPose(uint32 index) noexcept {
    if (auto opened = Open(index); !opened) {
        return opened;
    }

    const Node& node = nodes_[index];
    if (node.type == nullptr) {
        return Result<void>::Success();
    }

    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the saved pose cannot be read");
    }

    if (text.Value().IsEmpty()) {
        return Report(Code::EmptySavedPoseName, index, Name(), "The saved pose has no name");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Report(Code::EmptySavedPoseName, index, Name(), "The saved pose has no name");
    }

    auto added = savedPoses_.FindOrAdd(name.Value(), uint32(index));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const uint32 first = *added.Value().value;
    return first == index ? Result<void>::Success()
                          : ReportSameName(Code::DuplicateSavedPose, first, index,
                                           "Another saved pose is also named '{}'", text.Value());
}

Result<void> AnimationGraphCompilation::Write(Array<uint8>& out) noexcept {
    for (const AnimationGraphParameter& parameter : input_.parameters) {
        AnimationProgramParameter entry;
        entry.name = parameter.name;
        entry.type = parameter.type;
        entry.defaultValue = parameter.defaultValue;
        if (auto pushed = tables_.parameters.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    if (auto appended = tables_.references.TryAppend(references_.View()); !appended) {
        return appended;
    }

    if (auto written = WriteAnimationProgram(tables_, names_, out); !written) {
        return written;
    }

    if (out.Size() > AnimationMaxProgramBytes) {
        return ReportTooLarge();
    }

    // 게임이 읽는 길로 다시 읽어 본다. 여기서 걸리면 문서가 아니라 컴파일러가 틀린 것이다.
    auto loaded = LoadAnimationProgram(out.View(), input_.catalog.Nodes(), names_, allocator_);
    if (loaded) {
        return Result<void>::Success();
    }

    return IsAnimationSystemError(loaded.Error())
               ? Result<void>::Failure(loaded.Error())
               : ReportFormat(Code::InternalError, None, Name(),
                              "The compiled program cannot be read back (error {})",
                              static_cast<uint32>(loaded.Error()));
}

uint32 AnimationGraphCompilation::IndexOf(Guid id) const noexcept {
    const usize at =
        algo::LowerBound(byId_.View(), id, [this](uint32 index, const Guid& key) noexcept {
            return GuidLess(nodes_[index].graph->id, key);
        });
    return at < byId_.Size() && nodes_[byId_[at]].graph->id == id ? byId_[at] : None;
}

bool AnimationGraphCompilation::IsReroute(const Node& node) const noexcept {
    return input_.registry.IsReroute(node.graph->type);
}

bool AnimationGraphCompilation::IsPoseInput(uint32 index, const Input& input) const noexcept {
    return input.pin == None || PinsOf(index)[input.pin].type.type == AnimationPinType::Pose;
}

bool AnimationGraphCompilation::IsValueInput(uint32 index, const Input& input) const noexcept {
    return !IsPoseInput(index, input);
}

bool AnimationGraphCompilation::HasPin(uint32 index, Name name, bool input) const noexcept {
    for (const Pin& pin : PinsOf(index)) {
        if (pin.type.input == input && pin.name == name) {
            return true;
        }
    }

    return false;
}

void AnimationGraphCompilation::ResetVisits() noexcept {
    for (Node& node : nodes_) {
        node.visit = Visit::New;
    }
}

Result<void>
AnimationGraphCompilation::Report(Code code, uint32 node, Name pin, StringView message,
                                  nodegraph::GraphDiagnosticSeverity severity) noexcept {
    hasErrors_ = hasErrors_ || severity == nodegraph::GraphDiagnosticSeverity::Error;
    const AnimationSourceNode source =
        node != None ? SourceOf(node) : AnimationSourceNode{input_.document.mainGraph, Guid{}};
    return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset, source.graph,
                            source.node, pin, message);
}

Result<void>
AnimationGraphCompilation::ReportClash(Code code, uint32 first, uint32 second, StringView message,
                                       nodegraph::GraphDiagnosticSeverity severity) noexcept {
    for (const uint32 index : {first, second}) {
        if (nodes_[index].clashReported) {
            continue;
        }

        nodes_[index].clashReported = true;
        if (auto reported = Report(code, index, Name(), message, severity); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::ReportSameName(Code code, uint32 first, uint32 second,
                                                       StringView format,
                                                       StringView name) noexcept {
    StringBuilder<> message(allocator_);
    if (auto formatted = message.TryAppendFormat(format, name); !formatted) {
        return formatted;
    }

    return ReportClash(code, first, second, message.View());
}

Result<void> CompileAnimationGraph(const AnimationGraphCompileInput& input, Allocator& allocator,
                                   nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                                   AnimationGraphSourceMap* sourceMap) noexcept {
    out.Clear();
    if (sourceMap != nullptr) {
        sourceMap->Clear();
    }

    AnimationGraphCompilation compilation(input, allocator, diagnostics);
    auto compiled = compilation.Run(out);
    if (compiled && sourceMap != nullptr) {
        compiled = compilation.FillSourceMap(out.View(), *sourceMap);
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
