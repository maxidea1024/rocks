#include "SoundGraphCompilation.h"
#include "SoundGraphPatchInterface.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphClone.h>

// SoundGraph 컴파일 — Patch 펼치기·경계 해석·진단 위치(Docs/Design/AudioSystem 3.57.46절).
namespace rocks::soundgraph::compile {

namespace {

// 사본 노드 id의 DeriveGuid 도메인이다(호출 노드 id, 원래 노드 id — 호출 노드가 사본이면 그 id가
// 이미 경로를 담는다).
constexpr StringView PatchCopyIdDomain = "Rocks.SoundGraph.PatchNode.v1";
// 공유 묶음 키의 DeriveGuid 도메인이다(3.57.46절 f9b1): SameNode(원래 노드 id, 가장 안쪽 Patch
// 에셋), SameNodeInComposition(원래 노드 id, Patch 사슬), 사슬 접기(사슬, 에셋 — 바깥에서 안으로).
constexpr StringView SharedNodeKeyDomain = "Rocks.SoundGraph.SharedNode.v1";
constexpr StringView SharedCompositionKeyDomain = "Rocks.SoundGraph.SharedComposition.v1";
constexpr StringView PatchChainDomain = "Rocks.SoundGraph.PatchChain.v1";
// 진단 문구의 노드 종류 접두에서 떼는 도메인 접두다.
constexpr StringView SoundTypePrefix = "Sound.";
constexpr usize DiagnosticTextBytes = 256;

StringView ProblemMessage(SoundGraphDiagnosticCode code) noexcept {
    switch (code) {
    case SoundGraphDiagnosticCode::EmptyInputName:
        return "The patch input has no name";
    case SoundGraphDiagnosticCode::EmptyOutputName:
        return "The patch output has no name";
    case SoundGraphDiagnosticCode::DuplicateInputFormat:
        return "The patch has more than one input format node";
    case SoundGraphDiagnosticCode::PatchPinNameClash:
        return "Another patch input or output has the same name";
    default:
        return "The patch interface node properties cannot be read";
    }
}

// nodes 안 id의 위치다(없으면 NoCompileNode).
uint32 PositionOf(const nodegraph::Graph& graph, Guid id) noexcept {
    for (usize position = 0; position < graph.nodes.Size(); ++position) {
        if (graph.nodes[position].id == id) {
            return static_cast<uint32>(position);
        }
    }

    return NoCompileNode;
}

} // namespace

const nodegraph::GraphNode& SoundGraphCompilation::NodeAt(uint32 index) const noexcept {
    const usize mainCount = graph_->nodes.Size();
    return index < mainCount ? graph_->nodes[index] : copies_.nodes[index - mainCount];
}

Result<void> SoundGraphCompilation::ReportIn(SoundGraphDiagnosticCode code,
                                             nodegraph::GraphDiagnosticSeverity severity,
                                             uint32 scope, Guid node, Name type, Name pin,
                                             StringView message) noexcept {
    if (scope == NoCompileNode) {
        return ReportAt(code, severity, node, pin, message);
    }

    // 바깥에서 안으로 "(Patch <이름>) "를 붙이고 위치는 주 그래프의 가장 바깥 호출 노드다.
    uint32 chain[MaxSoundPatchDepth + 1] = {};
    uint32 count = 0;
    for (uint32 at = scope; at != NoCompileNode && count <= MaxSoundPatchDepth;
         at = calls_[at].parent) {
        chain[count++] = at;
    }

    StringBuilder<DiagnosticTextBytes> text(allocator_);
    Result<void> built = Result<void>::Success();
    for (uint32 at = count; at-- > 0 && built;) {
        const PatchDocument* document = calls_[chain[at]].document;
        built =
            text.TryAppendFormat("(Patch {}) ", document != nullptr && document->source != nullptr
                                                    ? document->source->name
                                                    : StringView("?"));
    }

    auto lease = input_.names.Acquire(type);
    StringView typeText = lease ? lease.Value().View() : StringView();
    if (typeText.StartsWith(SoundTypePrefix, StringComparison::CaseSensitive)) {
        typeText = typeText.SliceBytes(SoundTypePrefix.ByteCount(),
                                       typeText.ByteCount() - SoundTypePrefix.ByteCount());
    }

    if (!built) {
        return built;
    }

    if (auto appended = text.TryAppendFormat("(Node {}) {}", typeText, message); !appended) {
        return appended;
    }

    const Guid location = calls_[chain[count - 1]].id;
    for (const CopyDiagnostic& reported : copyDiagnostics_) {
        if (reported.node == location && reported.code == static_cast<uint32>(code) &&
            reported.message.View() == text.View()) {
            return Result<void>::Success();
        }
    }

    CopyDiagnostic entry(allocator_);
    entry.node = location;
    entry.code = static_cast<uint32>(code);
    if (auto assigned = entry.message.TryAssign(text.View()); !assigned) {
        return assigned;
    }

    if (auto pushed = copyDiagnostics_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    return ReportAt(code, severity, location, Name(), text.View());
}

// 주 그래프의 Patch 노드를 노드 id 순으로 펼친다(깊이 우선 — 사본은 그 호출 노드 뒤에 붙는다).
Result<void> SoundGraphCompilation::ExpandPatches() noexcept {
    Array<uint32> order(allocator_);
    if (!order.TryResize(graph_->nodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < order.Size(); ++index) {
        order[index] = index;
    }

    algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
        return GuidLess(graph_->nodes[left].id, graph_->nodes[right].id);
    });

    // Patch 검사는 자기 에셋을 경로에 미리 넣는다(A → B → A를 B 안 호출 노드에서 바로 잡는다).
    Array<Guid> path(allocator_);
    if (patchMode_ && input_.asset != Guid{} && !path.TryPushBack(input_.asset)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 index : order) {
        const nodegraph::GraphNode& node = graph_->nodes[index];
        const SoundDocumentNodeType* type = input_.catalog.Find(node.type);
        if (type != nullptr && type->role == SoundDocumentRole::Patch &&
            node.typeSchemaVersion == SoundDocumentNodeVersion) {
            if (auto expanded = ExpandCall(index, NoCompileNode, path); !expanded) {
                return expanded;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ExpandCall(uint32 index, uint32 parent,
                                               Array<Guid>& path) noexcept {
    PatchCall call;
    call.node = index;
    call.id = NodeAt(index).id;
    call.type = NodeAt(index).type;
    call.parent = parent;
    call.depth = parent == NoCompileNode ? 1 : calls_[parent].depth + 1;
    if (!calls_.TryPushBack(call)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 self = static_cast<uint32>(calls_.Size() - 1);
    const auto report = [&](SoundGraphDiagnosticCode code, StringView message) noexcept {
        return ReportIn(code, nodegraph::GraphDiagnosticSeverity::Error, parent, call.id, call.type,
                        Name(), message);
    };

    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, NodeAt(index).properties.bytes.View(),
                                            GeneratedType<SoundPatchProperties>::Schema());
    auto patch =
        reader ? reader.Value().ReadGuid("patch", Guid{}) : Result<Guid>::Failure(reader.Error());
    if (!patch) {
        return patch.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : report(SoundGraphDiagnosticCode::InvalidProperties,
                            "The patch node properties cannot be read");
    }

    const SoundGraphPatchSource* source = patch.Value() != Guid{} && input_.patches != nullptr
                                              ? input_.patches->Find(patch.Value())
                                              : nullptr;
    if (source == nullptr || source->document == nullptr) {
        return report(SoundGraphDiagnosticCode::MissingPatch,
                      "The patch asset is missing or is not a sound graph patch");
    }

    calls_[self].asset = patch.Value();
    for (const Guid& outer : path) {
        if (outer == patch.Value()) {
            return report(SoundGraphDiagnosticCode::RecursivePatch,
                          "The patch calls itself through this node");
        }
    }

    if (call.depth > MaxSoundPatchDepth) {
        return report(SoundGraphDiagnosticCode::PatchTooDeep, "The patches are nested too deeply");
    }

    auto loaded = LoadPatch(index, parent, *source);
    if (!loaded || loaded.Value() == nullptr) {
        return loaded ? Result<void>::Success() : Result<void>::Failure(loaded.Error());
    }

    const PatchDocument& document = *loaded.Value();
    const nodegraph::Graph& graph = document.View();
    const usize mainCount = graph_->nodes.Size();
    if (mainCount + copies_.nodes.Size() + graph.nodes.Size() > MaxExpandedSoundGraphNodes) {
        return report(SoundGraphDiagnosticCode::PatchTooLarge,
                      "The expanded patches have too many nodes");
    }

    // 사본 노드·간선(id = DeriveGuid(호출 노드 id, 원래 노드 id))이다.
    const uint32 first = static_cast<uint32>(mainCount + copies_.nodes.Size());
    if (!copies_.nodes.TryReserve(copies_.nodes.Size() + graph.nodes.Size()) ||
        !copyScopes_.TryReserve(copyScopes_.Size() + graph.nodes.Size()) ||
        !copyOrigins_.TryReserve(copyOrigins_.Size() + graph.nodes.Size()) ||
        !copies_.edges.TryReserve(copies_.edges.Size() + graph.edges.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const nodegraph::GraphNode& node : graph.nodes) {
        nodegraph::GraphNode copy(allocator_);
        if (auto cloned = nodegraph::CloneGraphNode(node, copy); !cloned) {
            return cloned;
        }

        copy.id = DeriveGuid(PatchCopyIdDomain, call.id, node.id);
        (void)copies_.nodes.TryPushBack(Move(copy));
        (void)copyScopes_.TryPushBack(self);
        (void)copyOrigins_.TryPushBack(node.id);
    }

    for (const nodegraph::GraphEdge& edge : graph.edges) {
        nodegraph::GraphEdge copy = edge;
        copy.fromNode = DeriveGuid(PatchCopyIdDomain, call.id, edge.fromNode);
        copy.toNode = DeriveGuid(PatchCopyIdDomain, call.id, edge.toNode);
        (void)copies_.edges.TryPushBack(copy);
    }

    // 경계(실제 interface 키 → 사본 interface 노드 핀)다.
    calls_[self].firstBoundary = static_cast<uint32>(boundaries_.Size());
    for (const SoundPatchInterfacePin& pin : document.pins) {
        PatchBoundary boundary;
        boundary.key = pin.key;
        boundary.type = pin.type;
        boundary.output = pin.output;
        boundary.node = first + PositionOf(graph, pin.node);
        boundary.pin = pin.pin;
        if (!boundaries_.TryPushBack(boundary)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    calls_[self].boundaryCount =
        static_cast<uint32>(boundaries_.Size()) - calls_[self].firstBoundary;
    calls_[self].document = &document;
    if (auto reported = ReportPatchProblems(self, document.problems.View(), graph); !reported) {
        return reported;
    }

    // 안쪽 Patch 노드를 같은 규칙으로 펼친다(노드 위치 순 — 정규 문서는 id 순이다).
    if (!path.TryPushBack(patch.Value())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 position = 0; position < graph.nodes.Size(); ++position) {
        const SoundDocumentNodeType* type = input_.catalog.Find(graph.nodes[position].type);
        if (type != nullptr && type->role == SoundDocumentRole::Patch &&
            graph.nodes[position].typeSchemaVersion == SoundDocumentNodeVersion) {
            if (auto expanded = ExpandCall(first + position, self, path); !expanded) {
                return expanded;
            }
        }
    }

    (void)path.TryPopBack();
    return Result<void>::Success();
}

// Patch 문서를 검사·평탄화하고 interface를 모은다(에셋마다 한 번). 문서 오류면 이 호출에
// PatchDocumentInvalid를 내고 null이다(원래 진단은 처음 한 번 Patch 자산 위치에 낸다).
Result<const PatchDocument*>
SoundGraphCompilation::LoadPatch(uint32 index, uint32 parent,
                                 const SoundGraphPatchSource& source) noexcept {
    using Loaded = Result<const PatchDocument*>;
    const PatchDocument* document = nullptr;
    for (const UniquePtr<PatchDocument>& loaded : patchDocuments_) {
        document = loaded->source->asset == source.asset ? loaded.Get() : document;
    }

    if (document == nullptr) {
        auto made = UniquePtr<PatchDocument>::TryMake(allocator_, allocator_);
        if (!made) {
            return Loaded::Failure(made.Error());
        }

        PatchDocument& entry = *made.Value();
        entry.source = &source;
        const nodegraph::GraphDocument& patch = *source.document;
        bool valid = patch.domain == input_.catalog.Domain();
        if (valid) {
            nodegraph::GraphViolationList violations(allocator_);
            auto checked = nodegraph::ValidateGraphDocument(patch, nullptr, input_.registry,
                                                            allocator_, violations);
            if (!checked) {
                if (checked.Error() != ErrorCode::InvalidArgument) {
                    return Loaded::Failure(checked.Error());
                }

                ++errors_;
                valid = false;
                if (auto appended = nodegraph::AppendViolationDiagnostics(violations, source.asset,
                                                                          diagnostics_);
                    !appended) {
                    return Loaded::Failure(appended.Error());
                }
            }
        }

        for (const nodegraph::Graph& graph : patch.graphs) {
            entry.main = valid && graph.id == patch.mainGraph ? &graph : entry.main;
        }

        valid = valid && entry.main != nullptr;
        if (valid) {
            Array<nodegraph::FlattenedNodeOwner> owners(allocator_);
            nodegraph::FlattenProblem problem;
            auto flattened = nodegraph::FlattenCollapsedGraphs(patch, *entry.main, input_.names,
                                                               entry.flat, owners, problem);
            if (!flattened) {
                return Loaded::Failure(flattened.Error());
            }

            entry.flattened = flattened.Value();
            if (problem.kind != nodegraph::FlattenProblemKind::None) {
                valid = false;
                ++errors_;
                const SoundGraphDiagnosticCode code =
                    problem.kind == nodegraph::FlattenProblemKind::Disabled
                        ? SoundGraphDiagnosticCode::CollapsedDisabled
                    : problem.kind == nodegraph::FlattenProblemKind::MultipleEdges
                        ? SoundGraphDiagnosticCode::CollapsedMultipleEdges
                        : SoundGraphDiagnosticCode::CollapsedTooDeep;
                Guid graph = entry.main->id;
                for (const nodegraph::FlattenedNodeOwner& owner : owners) {
                    graph = owner.node == problem.node ? owner.graph : graph;
                }

                if (auto added = diagnostics_.Add(nodegraph::GraphDiagnosticSeverity::Error,
                                                  static_cast<uint32>(code), source.asset, graph,
                                                  problem.node, Name(),
                                                  "The collapsed node cannot be flattened");
                    !added) {
                    return Loaded::Failure(added.Error());
                }
            }
        }

        if (valid) {
            auto merged = MergeSharedInputs(entry.View(), entry.flattened, input_.catalog,
                                            allocator_, entry.flat);
            if (!merged) {
                return Loaded::Failure(merged.Error());
            }

            entry.flattened = merged.Value();

            if (auto appended = patch_interface::AppendNodes(
                    entry.View().nodes.View(), input_.catalog, input_.names, allocator_, entry.pins,
                    entry.problems);
                !appended) {
                return Loaded::Failure(appended.Error());
            }

            if (auto finished = patch_interface::Finish(entry.pins, entry.problems); !finished) {
                return Loaded::Failure(finished.Error());
            }
        }

        entry.valid = valid;
        document = &entry;
        if (auto pushed = patchDocuments_.TryPushBack(Move(made.Value())); !pushed) {
            return Loaded::Failure(pushed.Error());
        }
    }

    if (document->valid) {
        return Loaded::Success(document);
    }

    const nodegraph::GraphNode& node = NodeAt(index);
    auto reported = ReportIn(SoundGraphDiagnosticCode::PatchDocumentInvalid,
                             nodegraph::GraphDiagnosticSeverity::Error, parent, node.id, node.type,
                             Name(), "The patch document is invalid (open the patch to see why)");
    return reported ? Loaded::Success(nullptr) : Loaded::Failure(reported.Error());
}

// Patch interface 문제를 그 사본 노드(진단 위치 규칙)에 낸다.
Result<void>
SoundGraphCompilation::ReportPatchProblems(uint32 scope,
                                           Span<const SoundPatchInterfaceProblem> problems,
                                           const nodegraph::Graph& graph) noexcept {
    for (const SoundPatchInterfaceProblem& problem : problems) {
        const uint32 position = PositionOf(graph, problem.node);
        const Name type = position != NoCompileNode ? graph.nodes[position].type : Name();
        if (auto reported = ReportIn(problem.code, nodegraph::GraphDiagnosticSeverity::Error, scope,
                                     problem.node, type, Name(), ProblemMessage(problem.code));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

// Patch 모드 주 그래프의 interface 경계와 그 문제다(IndexNodes 뒤).
Result<void> SoundGraphCompilation::AddRootBoundaries() noexcept {
    Array<SoundPatchInterfacePin> pins(allocator_);
    Array<SoundPatchInterfaceProblem> problems(allocator_);
    if (auto appended = patch_interface::AppendNodes(graph_->nodes.View(), input_.catalog,
                                                     input_.names, allocator_, pins, problems);
        !appended) {
        return appended;
    }

    if (auto finished = patch_interface::Finish(pins, problems); !finished) {
        return finished;
    }

    rootFirst_ = static_cast<uint32>(boundaries_.Size());
    for (const SoundPatchInterfacePin& pin : pins) {
        PatchBoundary boundary;
        boundary.key = pin.key;
        boundary.type = pin.type;
        boundary.output = pin.output;
        boundary.node = IndexOf(pin.node);
        boundary.pin = pin.pin;
        if (!boundaries_.TryPushBack(boundary)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    rootCount_ = static_cast<uint32>(boundaries_.Size()) - rootFirst_;
    for (const SoundPatchInterfaceProblem& problem : problems) {
        if (auto reported =
                Report(problem.code, IndexOf(problem.node), Name(), ProblemMessage(problem.code));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

// Patch 입력 노드(사본 안 Sound.Input.*·입력 형식, Patch 모드의 주 그래프 입력)인가.
bool SoundGraphCompilation::IsPatchInput(uint32 index) const noexcept {
    const CompileNode& node = nodes_[index];
    if (node.document == nullptr) {
        return false;
    }

    return node.document->role == SoundDocumentRole::InputFormat ||
           (node.document->role == SoundDocumentRole::Input &&
            (node.scope != NoCompileNode || patchMode_));
}

uint32 SoundGraphCompilation::FindBoundary(uint32 scope, uint32 node, Name pin) const noexcept {
    const uint32 first = scope == NoCompileNode ? rootFirst_ : calls_[scope].firstBoundary;
    const uint32 count = scope == NoCompileNode ? rootCount_ : calls_[scope].boundaryCount;
    for (uint32 at = first; at < first + count; ++at) {
        if (!boundaries_[at].output && boundaries_[at].node == node && boundaries_[at].pin == pin) {
            return at;
        }
    }

    return NoCompileNode;
}

uint32 SoundGraphCompilation::FindCallBoundary(uint32 call, Name key, bool output) const noexcept {
    const PatchCall& entry = calls_[call];
    for (uint32 at = entry.firstBoundary; at < entry.firstBoundary + entry.boundaryCount; ++at) {
        if (boundaries_[at].output == output && boundaries_[at].key == key) {
            return at;
        }
    }

    return NoCompileNode;
}

// Patch 입력 노드 핀의 값 출처다(3.57.46절 경계 해석 — 한 번): 호출 노드의 같은 키 입력 간선의
// 출처(Patch 입력 타입으로 맞춤), 없으면 호출 노드의 그 키 기본값(실제 타입으로 읽지 못하면
// TypeMismatch), 그것도 없으면 Patch 입력 노드 기본값이다(Audio·입력 형식은 무음, Trigger는 없음).
Result<bool> SoundGraphCompilation::ResolvePatchInput(uint32 index, Name pin,
                                                      ValueSource& out) noexcept {
    const CompileNode& node = nodes_[index];
    const uint32 at = FindBoundary(node.scope, index, pin);
    if (at == NoCompileNode) {
        // interface에서 뺀 노드(이름 문제·입력 형식 둘 — 이미 진단)다. 사라진 핀의 간선은 문서
        // 검사(고아 핀)가 막는다.
        return Result<bool>::Success(false);
    }

    PatchBoundary& boundary = boundaries_[at];
    switch (boundary.resolve) {
    case VariableResolve::Resolved:
        out = boundary.source;
        return Result<bool>::Success(true);
    case VariableResolve::Failed:
        return Result<bool>::Success(false);
    case VariableResolve::Resolving:
        // ReportCycles가 먼저 찾는다. 놓친 고리에서 끝없이 돌지 않게 막는 방어다.
        boundary.resolve = VariableResolve::Failed;
        return Diagnosed(Report(SoundGraphDiagnosticCode::Cycle, calls_[node.scope].node, Name(),
                                BuildDiagnosticMessage(SoundGraphBuildCode::Cycle)));
    case VariableResolve::Pending:
        break;
    }

    boundary.resolve = VariableResolve::Resolving;
    ValueSource source;
    source.type = boundary.type;
    source.value = SoundValue::Of(boundary.type);
    bool ok = true;
    bool resolved = false;
    if (node.scope != NoCompileNode) {
        const uint32 call = calls_[node.scope].node;
        const nodegraph::GraphEdge* edge = FindIncoming(call, boundary.key);
        const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
        if (traced.node != NoCompileNode) {
            auto found = SourceOf(traced, source);
            if (!found) {
                return found;
            }

            ok = found.Value();
            if (ok && source.type != boundary.type) {
                auto converted = ConvertSource(call, boundary.key, source, boundary.type);
                if (!converted) {
                    return converted;
                }

                ok = converted.Value();
            }

            resolved = true;
        } else {
            for (const nodegraph::PinValueEntry& value : nodes_[call].node->inputDefaults) {
                resolved = resolved || value.pin == boundary.key;
            }

            if (resolved) {
                SoundValue value;
                auto read = ReadPinDefaultAs(
                    call, boundary.key, boundary.type, value,
                    SoundGraphDiagnosticCode::TypeMismatch,
                    "The patch node value does not match the patch input type (refresh the node)");
                if (!read) {
                    return read;
                }

                ok = read.Value();
                source.value = ok ? value : source.value;
            }
        }
    }

    if (!resolved && node.document->role == SoundDocumentRole::Input &&
        HasLiteralValue(boundary.type)) {
        auto reader =
            nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                                GeneratedType<SoundGraphInputProperties>::Schema());
        if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        SoundValue value;
        ValueRead read = ValueRead::Invalid;
        if (reader) {
            auto fields = ReadValueFields(reader.Value(), boundary.type, index, Name(), value);
            if (!fields) {
                return Result<bool>::Failure(fields.Error());
            }

            read = fields.Value();
        }

        if (read == ValueRead::Invalid) {
            if (auto reported = Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                                       "The patch input properties cannot be read");
                !reported) {
                return Result<bool>::Failure(reported.Error());
            }
        }

        ok = read == ValueRead::Read;
        source.value = ok ? value : source.value;
    }

    // 안쪽 순환 진단이 Failed로 바꿨을 수 있다.
    ok = ok && boundary.resolve == VariableResolve::Resolving;
    boundary.source = source;
    boundary.resolve = ok ? VariableResolve::Resolved : VariableResolve::Failed;
    out = source;
    return Result<bool>::Success(ok);
}

// 호출 노드 출력 키의 값 출처다(한 번): 사본 출력 노드(Out i)·값 출력(Value) 입력의 출처를 출력
// 타입으로 맞춘 것, 간선이 없으면 그 핀 기본값(없으면 타입 기본 — Audio 무음, Trigger 없음)이다.
Result<bool> SoundGraphCompilation::ResolveCallOutput(uint32 index, Name pin,
                                                      ValueSource& out) noexcept {
    const CompileNode& node = nodes_[index];
    if (node.call == NoCompileNode || calls_[node.call].document == nullptr) {
        return Result<bool>::Success(false);
    }

    const uint32 at = FindCallBoundary(node.call, pin, true);
    if (at == NoCompileNode) {
        return ReportCallPin(index, pin, true);
    }

    PatchBoundary& boundary = boundaries_[at];
    switch (boundary.resolve) {
    case VariableResolve::Resolved:
        out = boundary.source;
        return Result<bool>::Success(true);
    case VariableResolve::Failed:
        return Result<bool>::Success(false);
    case VariableResolve::Resolving:
        // ReportCycles가 먼저 찾는다. 놓친 고리에서 끝없이 돌지 않게 막는 방어다.
        boundary.resolve = VariableResolve::Failed;
        return Diagnosed(Report(SoundGraphDiagnosticCode::Cycle, index, Name(),
                                BuildDiagnosticMessage(SoundGraphBuildCode::Cycle)));
    case VariableResolve::Pending:
        break;
    }

    boundary.resolve = VariableResolve::Resolving;
    ValueSource source;
    source.type = boundary.type;
    source.value = SoundValue::Of(boundary.type);
    bool ok = true;
    const nodegraph::GraphEdge* edge = FindIncoming(boundary.node, boundary.pin);
    const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
    if (traced.node != NoCompileNode) {
        auto found = SourceOf(traced, source);
        if (!found) {
            return found;
        }

        ok = found.Value();
        if (ok && source.type != boundary.type) {
            auto converted = ConvertSource(boundary.node, boundary.pin, source, boundary.type);
            if (!converted) {
                return converted;
            }

            ok = converted.Value();
        }
    } else if (HasLiteralValue(boundary.type)) {
        SoundValue value;
        auto read = ReadPinDefault(boundary.node, boundary.pin, boundary.type, value);
        if (!read) {
            return read;
        }

        source.value = read.Value() ? value : source.value;
    }

    ok = ok && boundary.resolve == VariableResolve::Resolving;
    boundary.source = source;
    boundary.resolve = ok ? VariableResolve::Resolved : VariableResolve::Failed;
    out = source;
    return Result<bool>::Success(ok);
}

// 호출 노드의 키가 실제 interface에 없다: 노드의 고아 핀이면 RetainedPinConnected, 아니면
// PatchPinMissing이다(한 키에 진단 하나). 늘 false다.
Result<bool> SoundGraphCompilation::ReportCallPin(uint32 index, Name key, bool output) noexcept {
    for (const ReportedCallPin& reported : reportedPins_) {
        if (reported.node == index && reported.key == key && reported.output == output) {
            return Result<bool>::Success(false);
        }
    }

    if (!reportedPins_.TryPushBack(ReportedCallPin{index, key, output})) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    const nodegraph::PinDirection direction =
        output ? nodegraph::PinDirection::Output : nodegraph::PinDirection::Input;
    bool retained = false;
    for (const nodegraph::RetainedPin& pin : nodes_[index].node->retainedPins) {
        retained = retained || (pin.key == key && pin.direction == direction);
    }

    return retained ? Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, index, key,
                                       "An edge uses a pin the node no longer has"))
                    : Diagnosed(Report(SoundGraphDiagnosticCode::PatchPinMissing, index, key,
                                       "The patch has no pin with this name (refresh the node)"));
}

// 호출 노드 입력 간선·기본값의 키가 실제 interface에 있는지 본다(출력 키는 출처 해석이 본다).
Result<void> SoundGraphCompilation::CheckCallPins(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    if (node.call == NoCompileNode || calls_[node.call].document == nullptr) {
        return Result<void>::Success();
    }

    Array<Name> reported(allocator_);
    for (uint32 edge = 0; edge < node.edgeCount; ++edge) {
        const Name key = incoming_[node.firstEdge + edge]->toPin;
        if (FindCallBoundary(node.call, key, false) == NoCompileNode) {
            auto done = ReportCallPin(index, key, false);
            if (!done) {
                return Result<void>::Failure(done.Error());
            }

            if (!reported.TryPushBack(key)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    for (const nodegraph::PinValueEntry& value : node.node->inputDefaults) {
        bool done = FindCallBoundary(node.call, value.pin, false) != NoCompileNode;
        for (const Name key : reported) {
            done = done || key == value.pin;
        }

        if (!done) {
            if (auto missing = Report(SoundGraphDiagnosticCode::PatchPinMissing, index, value.pin,
                                      "The patch has no pin with this name (refresh the node)");
                !missing) {
                return missing;
            }
        }
    }

    return Result<void>::Success();
}

// 출처가 호출 노드 출력이면 그 키의 사본 출력 노드 입력 출처로 건너뛴다(가지치기 연결 — 중첩도
// 따라간다). 출력 노드 입력에 간선이 없으면(핀 기본값) 그 사본 출력 노드 자신이고, 키가 실제
// interface에 없거나 Patch가 없으면 호출 노드 자신이다(둘 다 호출 노드를 남겨 거짓 NodePruned가
// 없고 호출 노드 검사가 돈다).
PinSource SoundGraphCompilation::LinkSource(PinSource source) const noexcept {
    for (usize step = 0; step < nodes_.Size() && source.node != NoCompileNode; ++step) {
        const CompileNode& node = nodes_[source.node];
        if (node.call == NoCompileNode) {
            return source;
        }

        const uint32 at = calls_[node.call].document != nullptr
                              ? FindCallBoundary(node.call, source.pin, true)
                              : NoCompileNode;
        if (at == NoCompileNode) {
            return source;
        }

        const nodegraph::GraphEdge* edge = FindIncoming(boundaries_[at].node, boundaries_[at].pin);
        const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
        source = traced.node != NoCompileNode
                     ? traced
                     : PinSource{boundaries_[at].node, boundaries_[at].pin};
    }

    return source;
}

// 공유 칸 노드의 묶음 키다(3.57.46절 f9b1 — 0이면 노드마다 칸). 주 그래프 노드는 원래 노드가
// 저마다 달라 키가 없다. 사본의 Random Get은 속성 범위로 — SameNode = (원래 노드, 가장 안쪽 Patch
// 에셋), SameNodeInComposition = (원래 노드, 바깥→안 Patch 사슬), SameData는 키 없음 — 이고
// Shuffle은 SameNodeInComposition 키다.
Guid SoundGraphCompilation::SharedKeyOf(uint32 index) const noexcept {
    const CompileNode& node = nodes_[index];
    const usize mainCount = graph_->nodes.Size();
    if (node.scope == NoCompileNode || node.runtime == nullptr ||
        node.runtime->sharedBytes == nullptr || index < mainCount) {
        return Guid{};
    }

    const Guid origin = copyOrigins_[index - mainCount];
    const bool randomGet = node.document->properties == SoundDocumentProperties::ArrayRandom;
    if (randomGet && node.settings.ints[1] == static_cast<int32>(ArrayRandomLastBehavior)) {
        return Guid{};
    }

    if (randomGet && node.settings.ints[1] == ArrayRandomSameNode) {
        return DeriveGuid(SharedNodeKeyDomain, origin, calls_[node.scope].asset);
    }

    // 사슬은 바깥에서 안으로 접는다(깊이는 MaxSoundPatchDepth 이하 — 펼치기가 막았다).
    Guid assets[MaxSoundPatchDepth + 1] = {};
    uint32 count = 0;
    for (uint32 call = node.scope; call != NoCompileNode && count < MaxSoundPatchDepth + 1;
         call = calls_[call].parent) {
        assets[count++] = calls_[call].asset;
    }

    Guid chain{};
    while (count > 0) {
        chain = DeriveGuid(PatchChainDomain, chain, assets[--count]);
    }

    return DeriveGuid(SharedCompositionKeyDomain, origin, chain);
}

// 호출 노드 입력 키 k의 바깥 출처 → 키 k의 사본 입력 노드다(호출 노드는 연결 목록에 넣지 않는다).
Result<void> SoundGraphCompilation::LinkCallInputs(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    if (calls_[node.call].document == nullptr) {
        return Result<void>::Success();
    }

    for (uint32 edge = 0; edge < node.edgeCount; ++edge) {
        const nodegraph::GraphEdge& entry = *incoming_[node.firstEdge + edge];
        const uint32 at = FindCallBoundary(node.call, entry.toPin, false);
        const PinSource source = at != NoCompileNode ? LinkSource(Trace(entry)) : PinSource{};
        if (source.node != NoCompileNode &&
            !links_.TryPushBack(CompileLink{source.node, boundaries_[at].node})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// Patch 모드의 출력(출력 노드 Out i·값 출력): 빌더에 넣지 않고 출처만 해석해 타입을 맞춘다.
Result<void> SoundGraphCompilation::ConnectPatchOutputs() noexcept {
    for (uint32 at = rootFirst_; at < rootFirst_ + rootCount_; ++at) {
        const PatchBoundary boundary = boundaries_[at];
        if (!boundary.output || boundary.node == NoCompileNode || !nodes_[boundary.node].kept) {
            continue;
        }

        const nodegraph::GraphEdge* edge = FindIncoming(boundary.node, boundary.pin);
        const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
        if (traced.node == NoCompileNode) {
            continue;
        }

        ValueSource source;
        auto found = SourceOf(traced, source);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value() && source.type != boundary.type) {
            auto converted = ConvertSource(boundary.node, boundary.pin, source, boundary.type);
            if (!converted) {
                return Result<void>::Failure(converted.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph::compile

namespace rocks::soundgraph {

Result<void> CheckSoundGraphPatch(const SoundGraphCompileInput& input, Allocator& allocator,
                                  nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    compile::SoundGraphCompilation compilation(input, allocator, diagnostics, true);
    auto checked = compilation.Run();
    return checked ? Result<void>::Success() : Result<void>::Failure(checked.Error());
}

} // namespace rocks::soundgraph
