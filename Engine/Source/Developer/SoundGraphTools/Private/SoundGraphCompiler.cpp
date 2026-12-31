#include "SoundGraphCompilation.h"
#include "SoundGraphPatchInterface.h"

#include <SoundGraphTools/SoundGraphProbeTable.h>

// SoundGraph 문서 컴파일러다(Docs/Design/AudioSystem 3.57.17절) — 준비·분류·가지치기·실행.
namespace rocks::soundgraph::compile {

Result<void> SoundGraphCompilation::ReportAt(SoundGraphDiagnosticCode code,
                                             nodegraph::GraphDiagnosticSeverity severity, Guid node,
                                             Name pin, StringView message) noexcept {
    Guid graph = main_ != nullptr ? main_->id : Guid{};
    for (const nodegraph::FlattenedNodeOwner& owner : owners_) {
        graph = owner.node == node ? owner.graph : graph;
    }

    errors_ += severity == nodegraph::GraphDiagnosticSeverity::Error ? 1 : 0;
    return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset, graph, node, pin,
                            message);
}

Result<void>
SoundGraphCompilation::ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems,
                                             Guid asset) noexcept {
    for (const nodegraph::FlattenProblem& problem : problems) {
        ++errors_;
        if (auto added = diagnostics_.Add(
                nodegraph::GraphDiagnosticSeverity::Error,
                static_cast<uint32>(patch_interface::CodeOf(problem.kind)), asset, problem.graph,
                problem.node, Name(), nodegraph::FlattenProblemMessage(problem.kind));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::Report(SoundGraphDiagnosticCode code, uint32 node, Name pin,
                                           StringView message) noexcept {
    if (node >= nodes_.Size()) {
        return ReportAt(code, nodegraph::GraphDiagnosticSeverity::Error, Guid{}, pin, message);
    }

    const CompileNode& entry = nodes_[node];
    if (auto reported = ReportIn(code, nodegraph::GraphDiagnosticSeverity::Error, entry.scope,
                                 entry.node->id, entry.node->type, pin, message);
        !reported) {
        return reported;
    }

    for (usize at = 0; entry.scope == NoCompileNode && at < sharedInputs_.Size(); ++at) {
        if (!(sharedInputs_[at].kept == entry.node->id)) {
            continue;
        }

        if (auto reported = ReportAt(code, nodegraph::GraphDiagnosticSeverity::Error,
                                     sharedInputs_[at].removed, pin, message);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<Name> SoundGraphCompilation::PinKey(StringView name) const noexcept {
    // 핀 키는 등록 때 intern했다. 없으면 그 이름의 간선·값도 없다(None).
    auto found = input_.names.TryFind(name);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<Name>::Success(Name())
                                                    : Result<Name>::Failure(found.Error());
    }

    return found;
}

// 도메인·불변식·평탄화다. 문서 오류면 false다.
Result<bool> SoundGraphCompilation::Prepare() noexcept {
    const nodegraph::GraphDocument& document = input_.document;
    if (!(document.domain == input_.catalog.Domain())) {
        if (auto reported = ReportAt(SoundGraphDiagnosticCode::WrongDomain,
                                     nodegraph::GraphDiagnosticSeverity::Error, Guid{}, Name(),
                                     "The document domain is not Sound");
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    nodegraph::GraphViolationList violations(allocator_);
    auto valid = nodegraph::ValidateGraphDocument(document, nullptr, input_.registry, allocator_,
                                                  violations);
    if (!valid) {
        if (valid.Error() != ErrorCode::InvalidArgument) {
            return Result<bool>::Failure(valid.Error());
        }

        ++errors_;
        auto appended =
            nodegraph::AppendViolationDiagnostics(violations, input_.asset, diagnostics_);
        return appended ? Result<bool>::Success(false) : Result<bool>::Failure(appended.Error());
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        main_ = graph.id == document.mainGraph ? &graph : main_;
    }

    if (main_ == nullptr) {
        // GI12가 막는다(검사를 지난 문서에는 주 그래프가 있다).
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<nodegraph::FlattenProblem> problems(allocator_);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *main_, input_.names, flat_, owners_, problems);
    if (!flattened) {
        return Result<bool>::Failure(flattened.Error());
    }

    if (!problems.IsEmpty()) {
        auto reported = ReportFlattenProblems(problems.View(), input_.asset);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    // 같은 입력을 여러 곳에 둔 노드는 한 입력이다(3.60a.7절).
    const nodegraph::Graph& seen = flattened.Value() ? flat_ : *main_;
    auto merged = MergeSharedInputs(seen, flattened.Value(), input_.catalog, allocator_, flat_,
                                    &sharedInputs_);
    if (!merged) {
        return Result<bool>::Failure(merged.Error());
    }

    graph_ = merged.Value() ? &flat_ : main_;
    return Result<bool>::Success(true);
}

Result<void> SoundGraphCompilation::IndexNodes() noexcept {
    const usize mainCount = graph_->nodes.Size();
    const usize count = mainCount + copies_.nodes.Size();
    if (!nodes_.TryResize(count) || !order_.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        nodes_[index].node = &NodeAt(static_cast<uint32>(index));
        nodes_[index].scope = index < mainCount ? NoCompileNode : copyScopes_[index - mainCount];
        order_[index] = static_cast<uint32>(index);
    }

    for (uint32 call = 0; call < calls_.Size(); ++call) {
        nodes_[calls_[call].node].call = call;
    }

    algo::Sort(order_.View(), [&](uint32 left, uint32 right) noexcept {
        return GuidLess(nodes_[left].node->id, nodes_[right].node->id);
    });

    // 들어오는 간선을 받는 노드 색인 순으로 모은다(계수 정렬 — 같은 노드 안은 간선 순서).
    const nodegraph::Graph* const edgeSets[] = {graph_, &copies_};
    for (const nodegraph::Graph* set : edgeSets) {
        for (const nodegraph::GraphEdge& edge : set->edges) {
            const uint32 to = IndexOf(edge.toNode);
            if (to == NoCompileNode) {
                // GI1이 막는다(사본 간선은 같은 Patch 문서 안에서 옮겼다).
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            ++nodes_[to].edgeCount;
        }
    }

    uint32 first = 0;
    for (CompileNode& node : nodes_) {
        node.firstEdge = first;
        first += node.edgeCount;
        node.edgeCount = 0;
    }

    if (!incoming_.TryResize(graph_->edges.Size() + copies_.edges.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const nodegraph::Graph* set : edgeSets) {
        for (const nodegraph::GraphEdge& edge : set->edges) {
            CompileNode& node = nodes_[IndexOf(edge.toNode)];
            incoming_[node.firstEdge + node.edgeCount++] = &edge;
        }
    }

    return Result<void>::Success();
}

uint32 SoundGraphCompilation::IndexOf(Guid id) const noexcept {
    const usize at =
        algo::LowerBound(order_.View(), id, [&](uint32 index, const Guid& key) noexcept {
            return GuidLess(nodes_[index].node->id, key);
        });
    return at < order_.Size() && nodes_[order_[at]].node->id == id ? order_[at] : NoCompileNode;
}

// 지연 속성(최대 지연 초 — Delay·Stereo Delay·Grain Delay)을 설정 floats[0]에 둔다(런타임이
// [0.001, 1000]으로 자른다).
template <typename Properties>
Result<void> SoundGraphCompilation::ReadMaxDelayProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, node.node->properties.bytes.View(), GeneratedType<Properties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The delay node properties cannot be read");
    }

    auto value = reader.Value().ReadFloat("maxDelayTime", Properties{}.maxDelayTime);
    if (!value) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The delay node properties cannot be read");
    }

    node.settings.floats[0] = value.Value();
    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ClassifyNodes() noexcept {
    Array<uint32> outputs(allocator_);
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        CompileNode& node = nodes_[index];
        if (input_.registry.IsReroute(node.node->type)) {
            node.reroute = true;
            continue;
        }

        node.document = input_.catalog.Find(node.node->type);
        if (node.document == nullptr) {
            if (auto reported = Report(SoundGraphDiagnosticCode::UnknownNodeType, index, Name(),
                                       "The node type is not a sound graph node");
                !reported) {
                return reported;
            }

            continue;
        }

        if (node.node->typeSchemaVersion != SoundDocumentNodeVersion) {
            if (auto reported = Report(SoundGraphDiagnosticCode::NodeVersionMismatch, index, Name(),
                                       "The node version differs from this build (migrate first)");
                !reported) {
                return reported;
            }

            continue;
        }

        const SoundDocumentRole role = node.document->role;
        // Patch 범위: 사본 안이거나 Patch 검사(3.57.46절).
        const bool patchScope = node.scope != NoCompileNode || patchMode_;
        if (role == SoundDocumentRole::Patch || role == SoundDocumentRole::InputFormat) {
            // 호출 노드는 펼쳤고 입력 형식은 경계 노드다.
            if (!patchScope && node.document->patchOnly) {
                if (auto reported = Report(SoundGraphDiagnosticCode::PatchOnlyNode, index, Name(),
                                           "The node can only be used in a sound graph patch");
                    !reported) {
                    return reported;
                }
            }

            continue;
        }

        if (!patchScope && node.document->patchOnly) {
            if (auto reported = Report(SoundGraphDiagnosticCode::PatchOnlyNode, index, Name(),
                                       "The node can only be used in a sound graph patch");
                !reported) {
                return reported;
            }

            continue;
        }

        if (patchScope &&
            (role == SoundDocumentRole::OnPlay || role == SoundDocumentRole::StartTime)) {
            if (auto reported =
                    Report(SoundGraphDiagnosticCode::SourceOnlyNode, index, Name(),
                           "The node can only be used in a sound graph source, not in a patch");
                !reported) {
                return reported;
            }

            continue;
        }

        if (role == SoundDocumentRole::Output && patchScope) {
            auto finished = PinKey(SoundOutputFinishedPinName);
            if (!finished) {
                return Result<void>::Failure(finished.Error());
            }

            if (FindIncoming(index, finished.Value()) != nullptr) {
                if (auto reported =
                        Report(SoundGraphDiagnosticCode::SourceOnlyNode, index, finished.Value(),
                               "On Finished can only be connected in a sound graph source");
                    !reported) {
                    return reported;
                }
            }
        }

        // 사본 안 출력·값 출력·입력은 경계 노드다(프로그램 interface가 아니다).
        if (node.scope != NoCompileNode &&
            (role == SoundDocumentRole::Output || role == SoundDocumentRole::ValueOutput ||
             role == SoundDocumentRole::Input)) {
            continue;
        }

        if (role == SoundDocumentRole::Output) {
            if (!outputs.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            outputNode_ = outputNode_ == NoCompileNode ? index : outputNode_;
            continue;
        }

        if (role == SoundDocumentRole::ValueOutput) {
            if (!valueOutputs_.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        if (IsVariableRole(role)) {
            if (auto read = ReadVariable(index); !read) {
                return read;
            }

            if (role == SoundDocumentRole::VariableGetDelayed) {
                // 같은 변수의 Get Delayed는 한 delayed 노드를 함께 쓴다(출력 핀 찾기용 설명).
                node.runtime = FindSoundNodeType(SoundVariableDelayedRuntimeId);
                node.settings.ints[0] = static_cast<int32>(node.document->valueType);
                if (node.runtime == nullptr) {
                    if (auto reported =
                            Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                                   "The runtime node type is missing from this build");
                        !reported) {
                        return reported;
                    }
                }
            }

            continue;
        }

        if (role == SoundDocumentRole::Constant) {
            if (auto read = ReadConstant(index); !read) {
                return read;
            }

            continue;
        }

        if (role != SoundDocumentRole::Runtime) {
            continue;
        }

        node.runtime = FindSoundNodeType(node.document->runtimeId);
        node.settings = node.document->settings;
        if (node.runtime == nullptr) {
            if (auto reported = Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                                       "The runtime node type is missing from this build");
                !reported) {
                return reported;
            }

            continue;
        }

        if (node.document->properties == SoundDocumentProperties::Delay) {
            if (auto read = ReadMaxDelayProperties<SoundDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::StereoDelay) {
            if (auto read = ReadMaxDelayProperties<SoundStereoDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::GrainDelay) {
            if (auto read = ReadMaxDelayProperties<SoundGrainDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::ArrayRandom) {
            if (auto read = ReadArrayRandomProperties(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::SuperOscillator) {
            if (auto read = ReadSuperOscillatorProperties(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::ClipPlayer) {
            if (auto read = ReadClipPlayerProperties(index); !read) {
                return read;
            }
        }
    }

    // Patch는 출력 노드가 선택이다(3.57.46절).
    if (outputNode_ == NoCompileNode && !patchMode_) {
        if (auto reported = ReportAt(SoundGraphDiagnosticCode::MissingOutput,
                                     nodegraph::GraphDiagnosticSeverity::Error, Guid{}, Name(),
                                     "The sound graph has no output node");
            !reported) {
            return reported;
        }
    }

    if (auto reported = ReportDuplicateOutputs(outputs.View()); !reported) {
        return reported;
    }

    if (auto reported = ReportVariableConflicts(); !reported) {
        return reported;
    }

    return ReportNameConflicts();
}

const nodegraph::GraphEdge* SoundGraphCompilation::FindIncoming(uint32 node,
                                                                Name pin) const noexcept {
    const CompileNode& entry = nodes_[node];
    for (uint32 edge = 0; edge < entry.edgeCount; ++edge) {
        if (incoming_[entry.firstEdge + edge]->toPin == pin) {
            return incoming_[entry.firstEdge + edge];
        }
    }

    return nullptr;
}

PinSource SoundGraphCompilation::Trace(const nodegraph::GraphEdge& edge) const noexcept {
    return TraceSource(PinSource{IndexOf(edge.fromNode), edge.fromPin});
}

PinSource SoundGraphCompilation::TraceSource(PinSource source) const noexcept {
    // Reroute 사슬은 순환이 없다(GI10). 노드 수만큼이면 끝난다.
    for (usize step = 0;
         step < nodes_.Size() && source.node != NoCompileNode && nodes_[source.node].reroute;
         ++step) {
        const nodegraph::GraphEdge* into = FindIncoming(source.node, rerouteIn_);
        source = into != nullptr ? PinSource{IndexOf(into->fromNode), into->fromPin} : PinSource{};
    }

    return source;
}

// 그래프 입력에서 닿거나 출력으로 닿는 노드와 그 출처만 남긴다(UE
// PruneNodesWithoutExternalDependency). 지운 노드는 Warning이다.
Result<void> SoundGraphCompilation::Prune() noexcept {
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].reroute || nodes_[index].document == nullptr) {
            continue;
        }

        // Patch 호출 노드는 연결 목록에 넣지 않고 키 단위로 건너뛰어 잇는다(3.57.46절).
        if (nodes_[index].call != NoCompileNode) {
            if (auto linked = LinkCallInputs(index); !linked) {
                return linked;
            }

            continue;
        }

        for (uint32 edge = 0; edge < nodes_[index].edgeCount; ++edge) {
            const PinSource source = LinkSource(Trace(*incoming_[nodes_[index].firstEdge + edge]));
            if (source.node != NoCompileNode &&
                !links_.TryPushBack(CompileLink{source.node, index})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 변수: Set → 같은 변수의 Get·Get Delayed(값이 Set 출처를 따른다 — 3.57.28절).
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const CompileNode& node = nodes_[index];
        if (node.variable == NoSoundSlot || node.document->role == SoundDocumentRole::VariableSet) {
            continue;
        }

        const uint32 set = variables_[node.variable].setNode;
        if (set != NoCompileNode && !links_.TryPushBack(CompileLink{set, index})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto marked = MarkKept(false); !marked) {
        return marked;
    }

    // 사본 노드의 NodePruned는 내지 않는다(Patch 검사가 낸다).
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const CompileNode& node = nodes_[order_[position]];
        if (node.reroute || node.kept || node.scope != NoCompileNode) {
            continue;
        }

        if (auto reported = ReportAt(SoundGraphDiagnosticCode::NodePruned,
                                     nodegraph::GraphDiagnosticSeverity::Warning, node.node->id,
                                     Name(), "The node does not reach a graph input or output");
            !reported) {
            return reported;
        }
    }

    // 쿠킹 컴파일은 에디터 전용 노드 없이 다시 고른다(진단 없음 — 3.57.44절 f7a2).
    return input_.stripEditorOnly ? MarkKept(true) : Result<void>::Success();
}

// 그래프 입력에서 앞으로 닿는 노드, 출력(값 출력·효과 노드 포함)과 남은 노드에서 뒤로 닿는 노드를
// kept로 표시한다(links_는 Prune이 채운다). strip이면 에디터 전용 노드를 건너뛴다(앞으로 가지 않고
// 뒤로 가는 시작점도 아니다).
Result<void> SoundGraphCompilation::MarkKept(bool strip) noexcept {
    const auto stripped = [&](uint32 index) noexcept {
        return strip && nodes_[index].document != nullptr && nodes_[index].document->editorOnly;
    };

    for (CompileNode& node : nodes_) {
        node.kept = false;
    }

    Array<uint32> stack(allocator_);
    const auto visit = [&](bool forward) noexcept -> Result<void> {
        while (!stack.IsEmpty()) {
            auto top = stack.TryPopBack();
            const uint32 at = top.Value();
            for (const CompileLink& link : links_) {
                const uint32 from = forward ? link.from : link.to;
                const uint32 next = forward ? link.to : link.from;
                if (from == at && !nodes_[next].kept && !stripped(next)) {
                    nodes_[next].kept = true;
                    if (!stack.TryPushBack(next)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }
        }

        return Result<void>::Success();
    };

    // 그래프 입력(주 범위 — Patch 검사면 입력 형식 포함)에서 앞으로.
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const SoundDocumentNodeType* document = nodes_[index].document;
        if (document != nullptr && nodes_[index].scope == NoCompileNode &&
            (IsInterfaceInput(document->role) ||
             document->role == SoundDocumentRole::InputFormat)) {
            nodes_[index].kept = true;
            if (!stack.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    if (auto forward = visit(true); !forward) {
        return forward;
    }

    // 출력(값 출력·효과 노드 포함)과 남은 노드 모두에서 뒤로(남은 노드의 출처도 남긴다).
    if (outputNode_ != NoCompileNode) {
        nodes_[outputNode_].kept = true;
    }

    for (const uint32 output : valueOutputs_) {
        nodes_[output].kept = true;
    }

    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const SoundDocumentNodeType* document = nodes_[index].document;
        if (document != nullptr && document->sink && !stripped(index)) {
            nodes_[index].kept = true;
        }
    }

    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].kept && !stack.TryPushBack(index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto backward = visit(false); !backward) {
        return backward;
    }

    // 남은 사본이 있는 호출 노드도 남긴다(사본은 그 호출 노드 뒤 색인이라 거꾸로 한 번이면 된다).
    for (uint32 index = static_cast<uint32>(nodes_.Size()); index-- > 0;) {
        if (nodes_[index].kept && nodes_[index].scope != NoCompileNode) {
            nodes_[calls_[nodes_[index].scope].node].kept = true;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ReportBuilderError(uint32 fallbackNode) noexcept {
    const SoundGraphBuildError& error = builder_.LastError();
    if (IsLimitCode(error.code)) {
        const SoundGraphDiagnosticCode code = BuildDiagnosticCode(error.code);
        for (const SoundGraphDiagnosticCode reported : reportedLimits_) {
            if (reported == code) {
                return Result<void>::Success();
            }
        }

        if (!reportedLimits_.TryPushBack(code)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return ReportAt(code, nodegraph::GraphDiagnosticSeverity::Error, Guid{}, Name(),
                        BuildDiagnosticMessage(error.code));
    }

    const uint32 origin =
        error.node < builderOrigins_.Size() ? builderOrigins_[error.node] : fallbackNode;
    return Report(BuildDiagnosticCode(error.code), origin, Name(),
                  BuildDiagnosticMessage(error.code));
}

Result<SharedPtr<const SoundGraphProgram>>
SoundGraphCompilation::Run(SoundGraphProbeTable* probes) noexcept {
    if (!input_.catalog.IsRegistered()) {
        return Compiled::Failure(ErrorCode::NotFound);
    }

    auto rerouteIn = input_.names.TryIntern(nodegraph::ReroutePinIn);
    if (!rerouteIn) {
        return Compiled::Failure(rerouteIn.Error());
    }

    rerouteIn_ = rerouteIn.Value();
    // 프로그램 clip 표는 입력 표와 같은 순서의 PCM 없는 칸이다(쓰이지 않는 칸도 둔다 — 실행 때 같은
    // 수의 PCM으로 읽는다).
    for (usize slot = 0; slot < input_.clips.Size(); ++slot) {
        if (auto added = builder_.AddClipSlot(); !added) {
            return Compiled::Failure(added.Error());
        }
    }

    // 모듈레이터·매개변수 칸도 입력 표 순서다(3.57.44절 f7c).
    if (input_.modulators.Size() > MaxSoundGraphModulators ||
        input_.modulationParameters.Size() > MaxSoundGraphModulationParameters) {
        if (auto reported = Report(SoundGraphDiagnosticCode::TooManyModulators, NoSoundSlot, Name(),
                                   BuildDiagnosticMessage(SoundGraphBuildCode::TooManyModulators));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < input_.modulators.Size(); ++slot) {
        (void)builder_.AddModulatorSlot();
    }

    for (usize slot = 0; slot < input_.modulationParameters.Size(); ++slot) {
        (void)builder_.AddModulationParameterSlot();
    }

    // 신호 버스 칸도 입력 표 순서다(3.57.44절 f7d).
    if (input_.signalBuses.Size() > MaxSoundGraphSignalBuses) {
        if (auto reported =
                Report(SoundGraphDiagnosticCode::TooManySignalBuses, NoSoundSlot, Name(),
                       BuildDiagnosticMessage(SoundGraphBuildCode::TooManySignalBuses));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < input_.signalBuses.Size(); ++slot) {
        (void)builder_.AddSignalBusSlot();
    }

    // WaveTable bank 칸도 입력 표 순서다(3.57.47절 f10d2).
    if (input_.waveTableBanks.Size() > MaxSoundGraphWaveTableBanks) {
        if (auto reported =
                Report(SoundGraphDiagnosticCode::TooManyWaveTableBanks, NoSoundSlot, Name(),
                       BuildDiagnosticMessage(SoundGraphBuildCode::TooManyWaveTableBanks));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < input_.waveTableBanks.Size(); ++slot) {
        (void)builder_.AddWaveTableBankSlot();
    }

    auto prepared = Prepare();
    if (!prepared) {
        return Compiled::Failure(prepared.Error());
    }

    if (!prepared.Value()) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    if (auto expanded = ExpandPatches(); !expanded) {
        return Compiled::Failure(expanded.Error());
    }

    if (auto indexed = IndexNodes(); !indexed) {
        return Compiled::Failure(indexed.Error());
    }

    if (patchMode_) {
        if (auto boundaries = AddRootBoundaries(); !boundaries) {
            return Compiled::Failure(boundaries.Error());
        }
    }

    if (auto classified = ClassifyNodes(); !classified) {
        return Compiled::Failure(classified.Error());
    }

    if (errors_ != 0) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    if (auto pruned = Prune(); !pruned) {
        return Compiled::Failure(pruned.Error());
    }

    if (auto cycles = ReportCycles(); !cycles) {
        return Compiled::Failure(cycles.Error());
    }

    if (errors_ != 0) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    // 노드 id 순으로 빌더에 넣는다(그래프 입력 번호·빌더 노드 번호가 결정적이다).
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        const CompileNode& node = nodes_[index];
        if (!node.kept || node.reroute) {
            continue;
        }

        const SoundDocumentRole role = node.document->role;
        Result<void> added = Result<void>::Success();
        if (IsInterfaceInput(role)) {
            // 주 범위 입력만 프로그램 그래프 입력이다(Patch 입력은 경계 — 3.57.46절).
            if (node.scope == NoCompileNode && !patchMode_) {
                added = AddGraphInput(index);
            }
        } else if (node.call != NoCompileNode) {
            added = CheckCallPins(index);
        } else if (role == SoundDocumentRole::Runtime) {
            added = AddRuntimeNode(index);
        } else if (role == SoundDocumentRole::VariableGetDelayed) {
            added = AddVariableDelayed(index);
        }

        if (!added) {
            return Compiled::Failure(added.Error());
        }
    }

    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        const CompileNode& node = nodes_[index];
        if (!node.kept || node.reroute || node.builderNode == NoSoundSlot ||
            node.document->role == SoundDocumentRole::VariableGetDelayed) {
            continue;
        }

        if (auto connected = ConnectRuntimeNode(index); !connected) {
            return Compiled::Failure(connected.Error());
        }
    }

    if (auto variables = ConnectVariables(); !variables) {
        return Compiled::Failure(variables.Error());
    }

    if (patchMode_) {
        if (auto outputs = ConnectPatchOutputs(); !outputs) {
            return Compiled::Failure(outputs.Error());
        }
    } else {
        if (auto output = ConnectOutput(outputNode_); !output) {
            return Compiled::Failure(output.Error());
        }

        for (const uint32 output : valueOutputs_) {
            if (auto connected = ConnectValueOutput(output); !connected) {
                return Compiled::Failure(connected.Error());
            }
        }
    }

    if (errors_ != 0) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    // Patch 검사는 순환·첫 오류만 보고 프로그램을 만들지 않는다.
    if (patchMode_) {
        SoundGraphBuildError error;
        auto checked = builder_.Check(error);
        if (checked) {
            return Compiled::Success(SharedPtr<const SoundGraphProgram>());
        }

        if (checked.Error() == ErrorCode::OutOfMemory) {
            return Compiled::Failure(checked.Error());
        }

        const uint32 origin =
            error.node < builderOrigins_.Size() ? builderOrigins_[error.node] : NoCompileNode;
        if (auto reported = Report(BuildDiagnosticCode(error.code), origin, Name(),
                                   BuildDiagnosticMessage(error.code));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    SoundGraphBuildError error;
    auto built = builder_.Build(allocator_, error);
    if (!built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return built;
        }

        const uint32 origin =
            error.node < builderOrigins_.Size() ? builderOrigins_[error.node] : outputNode_;
        if (auto reported = Report(BuildDiagnosticCode(error.code), origin, Name(),
                                   BuildDiagnosticMessage(error.code));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    if (probes != nullptr) {
        probes->origins.Clear();
        if (auto collected = CollectPinOrigins(*built.Value(), *probes); !collected) {
            return Compiled::Failure(collected.Error());
        }
    }

    return built;
}

} // namespace rocks::soundgraph::compile

namespace rocks::soundgraph {

Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraph(const SoundGraphCompileInput& input, Allocator& allocator,
                  nodegraph::GraphDiagnosticList& diagnostics,
                  SoundGraphProbeTable* probes) noexcept {
    compile::SoundGraphCompilation compilation(input, allocator, diagnostics);
    return compilation.Run(probes);
}

} // namespace rocks::soundgraph
