#include "AnimationGraphCompilation.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Algorithms.h>
#include <NodeGraph/GraphValidation.h>

// 문서의 확인, 그래프의 색인, 결과의 확인이다.
namespace rocks {

AnimationGraphCompilation::AnimationGraphCompilation(
    const AnimationGraphCompileInput& input, Allocator& allocator,
    nodegraph::GraphDiagnosticList& diagnostics) noexcept
    : input_(input), allocator_(allocator), diagnostics_(diagnostics),
      names_(input.registry.Names()), flat_(allocator), owners_(allocator), nodes_(allocator),
      byId_(allocator), incoming_(allocator), pins_(allocator), inputs_(allocator),
      rerouteEnds_(allocator), values_(allocator), parameters_(allocator), savedPoses_(allocator),
      slots_(allocator), references_(allocator), reached_(allocator), poseOrder_(allocator),
      stack_(allocator), tables_(allocator), nodeTypes_(allocator), constants_(allocator) {
}

Result<void> AnimationGraphCompilation::Run(Array<uint8>& out) noexcept {
    if (!input_.catalog.IsCurrent()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    using Step = Result<void> (AnimationGraphCompilation::*)() noexcept;
    constexpr Step Steps[] = {
        &AnimationGraphCompilation::CheckDocument,   &AnimationGraphCompilation::CheckParameters,
        &AnimationGraphCompilation::Flatten,         &AnimationGraphCompilation::IndexGraph,
        &AnimationGraphCompilation::FindRoots,       &AnimationGraphCompilation::Gather,
        &AnimationGraphCompilation::CheckCycles,     &AnimationGraphCompilation::CheckNodes,
        &AnimationGraphCompilation::CheckPoseUses,   &AnimationGraphCompilation::OrderPoses,
        &AnimationGraphCompilation::CheckPoseSpaces, &AnimationGraphCompilation::BuildCommands,
        &AnimationGraphCompilation::BuildPoses,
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
    for (const nodegraph::Graph& graph : input_.document.graphs) {
        if (graph.id == input_.document.mainGraph) {
            graph_ = &graph;
        }
    }

    if (graph_ == nullptr) {
        // 불변식(GI12)이 막는다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    nodegraph::FlattenProblem problem;
    auto flattened = nodegraph::FlattenCollapsedGraphs(input_.document, *graph_, names_, flat_,
                                                       owners_, problem);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (problem.kind != nodegraph::FlattenProblemKind::None) {
        hasErrors_ = true;
        return diagnostics_.Add(nodegraph::GraphDiagnosticSeverity::Error,
                                static_cast<uint32>(Code::CollapsedInvalid), input_.asset,
                                graph_->id, problem.node, Name(),
                                "The collapsed graph cannot be expanded");
    }

    if (flattened.Value()) {
        graph_ = &flat_;
        algo::Sort(owners_.View(), [](const nodegraph::FlattenedNodeOwner& left,
                                      const nodegraph::FlattenedNodeOwner& right) noexcept {
            return GuidLess(left.node, right.node);
        });
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::IndexGraph() noexcept {
    const usize count = graph_->nodes.Size();
    if (auto sized = nodes_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = byId_.TryResize(count); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < count; ++index) {
        nodes_[index].graph = &graph_->nodes[index];
        byId_[index] = index;
    }

    algo::Sort(byId_.View(), [this](uint32 left, uint32 right) noexcept {
        return GuidLess(nodes_[left].graph->id, nodes_[right].graph->id);
    });

    // 계수 정렬이다. 같은 노드 안에서는 문서의 간선 순서다.
    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        const uint32 to = IndexOf(edge.toNode);
        if (to == None) {
            // 불변식(GI1)이 막는다.
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ++nodes_[to].edges.count;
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

    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        AnimationProgramRange& edges = nodes_[IndexOf(edge.toNode)].edges;
        incoming_[edges.first + edges.count++] = &edge;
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

        if (type->kind != AnimationNodeKind::Output) {
            continue;
        }

        if (output_ != None) {
            if (auto reported = Report(Code::DuplicateOutput, index, Name(),
                                       "The graph has more than one output");
                !reported) {
                return reported;
            }

            continue;
        }

        output_ = index;
    }

    return output_ == None ? Report(Code::MissingOutput, None, Name(), "The graph has no output")
                           : Result<void>::Success();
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

    return *added.Value().value == index
               ? Result<void>::Success()
               : ReportFormat(Code::DuplicateSavedPose, index, Name(),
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

void AnimationGraphCompilation::ResetVisits() noexcept {
    for (Node& node : nodes_) {
        node.visit = Visit::New;
    }
}

Result<void>
AnimationGraphCompilation::Report(Code code, uint32 node, Name pin, StringView message,
                                  nodegraph::GraphDiagnosticSeverity severity) noexcept {
    hasErrors_ = hasErrors_ || severity == nodegraph::GraphDiagnosticSeverity::Error;
    Guid graph = input_.document.mainGraph;
    Guid id{};
    if (node != None) {
        id = nodes_[node].graph->id;
        // 접힌 그래프에서 온 노드는 원래 그래프로 알린다.
        const usize at =
            algo::LowerBound(owners_.View(), id,
                             [](const nodegraph::FlattenedNodeOwner& owner,
                                const Guid& key) noexcept { return GuidLess(owner.node, key); });
        if (at < owners_.Size() && owners_[at].node == id) {
            graph = owners_[at].graph;
        }
    }

    return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset, graph, id, pin,
                            message);
}

Result<void> CompileAnimationGraph(const AnimationGraphCompileInput& input, Allocator& allocator,
                                   nodegraph::GraphDiagnosticList& diagnostics,
                                   Array<uint8>& out) noexcept {
    out.Clear();
    AnimationGraphCompilation compilation(input, allocator, diagnostics);
    auto compiled = compilation.Run(out);
    if (!compiled) {
        out.Clear();
    }

    return compiled;
}

} // namespace rocks
