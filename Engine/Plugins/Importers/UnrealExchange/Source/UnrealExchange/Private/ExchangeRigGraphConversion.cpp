#include "ExchangeRigGraphConversion.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphValidation.h>

#include "ExchangeRigFolding.h"
#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigRules.h"

namespace rocks::exchange_detail {

namespace exchange_rig_graph_conversion {

using Row = ExchangeControlRigRow;

// 다시 만드는 횟수의 한도다. 만들 때마다 옮기지 못한 노드가 적어도 하나 는다.
constexpr uint32 MaxAttempts = 32;
// 숨은 변수를 넣고 다시 컴파일하는 횟수의 한도다.
constexpr uint32 MaxChecks = 32;

// 그래프 사이의 간격이다.
constexpr float GraphGap = 400.0f;

constexpr StringView CompileReason = "Rocks cannot compile the nodes that were made for it";

bool IsExecutionPort(const ExchangeRigDraft& draft, uint32 node, StringView pin,
                     ExchangeRigPort& out, ErrorCode& error) noexcept {
    const auto port = draft.Port(node, pin);
    const auto type =
        port ? draft.PinType(port.Value()) : Result<nodegraph::PinTypeId>::Failure(port.Error());
    if (!type) {
        error = type.Error();
        return false;
    }

    out = port.Value();
    return type.Value() == RigExecutionPinType;
}

// 보고에서 세는 노드인지다. 접은 노드는 편 것이면 Boundary이므로 세지 않는다. 남은 접은 노드는
// 안쪽 그래프가 없어 옮기지 못한 것이라 센다.
bool IsCounted(const ExchangeRigSourceNode& node) noexcept {
    // 펴면서 만든 노드는 UE에 없다.
    if (!node.json.IsValid()) {
        return false;
    }

    switch (node.kind) {
    case ExchangeRigNodeKind::FunctionEntry:
    case ExchangeRigNodeKind::FunctionReturn:
    case ExchangeRigNodeKind::Reroute:
    case ExchangeRigNodeKind::Comment:
        return false;
    case ExchangeRigNodeKind::Boundary:
        // 함수의 인자를 읽는 변수 노드도 Boundary가 되었다.
        return node.argument != ExchangeRigNone;
    default:
        return true;
    }
}

} // namespace exchange_rig_graph_conversion

Result<void> ExchangeRigGraphConversion::Run() noexcept {
    using namespace exchange_rig_graph_conversion;

    if (auto read = source_.Read(input_.graphs, context_); !read) {
        return read;
    }

    bool hasNodes = false;
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        hasNodes =
            hasNodes || (graph.role != ExchangeRigGraphRole::Collapse && graph.nodeCount != 0);
    }

    if (!hasNodes) {
        return Result<void>::Success();
    }

    auto ready = input_.variableReader.ReadFunctions(source_);
    ready = ready ? order_.Build() : Move(ready);
    ready = ready ? FindOffsets() : Move(ready);
    ready = ready && input_.documentNodes == nullptr ? ownNodes_.Update() : Move(ready);
    ready = ready ? functions_.Read(context_) : Move(ready);
    ready = ready ? AddExchangeRigTables(table_) : Move(ready);
    if (!ready) {
        return ready;
    }

    for (uint32 attempt = 0; attempt < MaxAttempts; ++attempt) {
        const auto built = TryBuild();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        if (built.Value()) {
            return Result<void>::Success();
        }
    }

    // 여기까지 오는 것은 이 임포터의 결함이다. 빈 그래프가 쿠킹을 막지 않는다.
    if (auto cleared = input_.variables.BeginAttempt(); !cleared) {
        return cleared;
    }

    Log::Error(LogUnrealExchangeControlRig,
               "Unreal Control Rig {Asset}: its graphs cannot be converted; the rig has no nodes",
               context_.asset);
    // 닿는 노드의 실패가 없어도 그래프가 비었음을 알린다.
    const uint32 failedCount = CountReachedFailures();
    const uint32 disabledCount = failedCount != 0 ? failedCount : 1;
    auto done = WarnAboutFailures(disabledCount);
    return done ? Report(disabledCount, true) : Move(done);
}

Vec2 ExchangeRigGraphConversion::TopLeftOf(const ExchangeRigSourceGraph& graph) const noexcept {
    const Span<const ExchangeRigSourceNode> nodes = source_.NodesOf(graph);
    Vec2 corner = nodes.IsEmpty() ? Vec2(0.0f, 0.0f) : nodes[0].position;
    for (const ExchangeRigSourceNode& node : nodes) {
        corner.x = node.position.x < corner.x ? node.position.x : corner.x;
        corner.y = node.position.y < corner.y ? node.position.y : corner.y;
    }

    return corner;
}

Result<void> ExchangeRigGraphConversion::FindOffsets() noexcept {
    const Span<const ExchangeRigSourceGraph> graphs = source_.Graphs();
    if (auto sized = offsets_.TryResize(graphs.Size()); !sized) {
        return sized;
    }

    float next = 0.0f;
    bool isFirst = true;
    for (uint32 index = 0; index < graphs.Size(); ++index) {
        const Span<const ExchangeRigSourceNode> nodes = source_.NodesOf(graphs[index]);
        if (graphs[index].role != ExchangeRigGraphRole::Event || nodes.IsEmpty()) {
            continue;
        }

        const float top = TopLeftOf(graphs[index]).y;
        float bottom = top;
        for (const ExchangeRigSourceNode& node : nodes) {
            bottom = node.position.y > bottom ? node.position.y : bottom;
        }

        // 첫 그래프는 UE의 자리 그대로다.
        offsets_[index].y = isFirst ? 0.0f : next - top;
        next = bottom + offsets_[index].y + exchange_rig_graph_conversion::GraphGap;
        isFirst = false;
    }

    // 바깥 그래프의 자리를 정한 뒤 안쪽을 정한다.
    Array<bool> isPlaced(allocator_);
    for (const ExchangeRigSourceGraph& graph : graphs) {
        const bool isOuter =
            graph.role != ExchangeRigGraphRole::Collapse || graph.root == ExchangeRigNone;
        if (auto added = isPlaced.TryPushBack(isOuter); !added) {
            return added;
        }
    }

    Array<uint32> waiting(allocator_);
    for (uint32 index = 0; index < graphs.Size(); ++index) {
        for (uint32 graph = index; !isPlaced[graph];
             graph = source_.Nodes()[graphs[graph].owner].graph) {
            if (auto added = waiting.TryPushBack(graph); !added) {
                return added;
            }

            isPlaced[graph] = true;
        }

        for (; !waiting.IsEmpty(); (void)waiting.TryPopBack()) {
            const uint32 graph = waiting[waiting.Size() - 1];
            const ExchangeRigSourceNode& owner = source_.Nodes()[graphs[graph].owner];
            offsets_[graph] = owner.position + offsets_[owner.graph] - TopLeftOf(graphs[graph]);
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::WriteNodes(ExchangeRigAssembly& assembly) noexcept {
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        // 함수는 시작과 끝이 없으면 문서가 깨지므로 언제나 쓴다.
        const ExchangeRigNodeKind kind = source_.Nodes()[node].kind;
        const bool isBoundary = kind == ExchangeRigNodeKind::FunctionEntry ||
                                kind == ExchangeRigNodeKind::FunctionReturn;
        if (source_.RootOf(node) == ExchangeRigNone || (failures_.Contains(node) && !isBoundary)) {
            continue;
        }

        assembly.Begin(node);
        if (auto written = WriteExchangeRigNode(assembly); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<bool> ExchangeRigGraphConversion::TryBuild() noexcept {
    const usize failureCount = failures_.Items().Size();
    ExchangeRigDraft draft(nodes_.Catalog(), context_.asset, allocator_);
    const ExchangeRigAssemblyInput input{source_,    order_,         input_.types, input_.variables,
                                         values_,    failures_,      table_,       controls_,
                                         functions_, offsets_.View()};
    ExchangeRigAssembly assembly(input, draft, allocator_);
    const auto hasChanged = [&]() noexcept { return failures_.Items().Size() != failureCount; };

    auto done = input_.variables.BeginAttempt();
    done = done ? assembly.Prepare() : Move(done);
    done = done ? WriteNodes(assembly) : Move(done);
    if (done && !hasChanged()) {
        done = assembly.Finish();
    }

    if (done && !hasChanged()) {
        done = Check(assembly, draft);
    }

    if (done && !hasChanged()) {
        done = Commit(assembly, draft);
    }

    return done ? Result<bool>::Success(!hasChanged()) : Result<bool>::Failure(done.Error());
}

// --- 컴파일로 확인하기 ---

Result<void>
ExchangeRigGraphConversion::WriteDocument(ExchangeRigDraft& draft,
                                          nodegraph::GraphDocument& document,
                                          nodegraph::GraphDocumentLayout& layout) noexcept {
    // 숨은 변수가 함수의 지역 변수로 늘었을 수 있다.
    if (auto updated = functions_.UpdateInputs(draft); !updated) {
        return updated;
    }

    document.domain = input_.document.domain;
    document.documentFormatVersion = input_.document.documentFormatVersion;
    document.mainGraph = input_.document.mainGraph;
    document.graphs.Clear();
    layout.graphs.Clear();
    const auto add = [&](uint32 function) noexcept -> Result<void> {
        nodegraph::Graph graph(document.graphs.GetAllocator());
        nodegraph::GraphLayout placed(layout.graphs.GetAllocator());
        graph.id = document.mainGraph;
        auto done = Result<void>::Success();
        if (function != ExchangeRigNone) {
            graph.id = functions_.IdOf(function);
            graph.role = nodegraph::GraphRole::DomainDefined;
            graph.domainRole = ControlRigFunctionGraphRole;
            done = placed.title.TryAssign(functions_.NameOf(function));
        }

        placed.graph = graph.id;
        done = done ? draft.Write(function, graph, placed) : Move(done);
        done = done ? document.graphs.TryPushBack(Move(graph)) : Move(done);
        return done ? layout.graphs.TryPushBack(Move(placed)) : Move(done);
    };

    auto done = add(ExchangeRigNone);
    for (uint32 graph = 0; graph < source_.Graphs().Size(); ++graph) {
        if (source_.Graphs()[graph].role == ExchangeRigGraphRole::Function) {
            done = done ? add(graph) : Move(done);
        }
    }

    return done
               ? nodegraph::CanonicalizeGraphDocument(document, &layout, context_.names, allocator_)
               : Move(done);
}

Result<void>
ExchangeRigGraphConversion::Compile(ExchangeRigDraft& draft,
                                    nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    nodegraph::GraphDocument document(allocator_);
    nodegraph::GraphDocumentLayout unused(allocator_);
    auto written = WriteDocument(draft, document, unused);
    return written ? Compile(document, diagnostics) : Move(written);
}

Result<void>
ExchangeRigGraphConversion::Compile(const nodegraph::GraphDocument& document,
                                    nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    const ControlRigCompileInput input{.document = document,
                                       .variables = input_.variables.List(ExchangeRigNone).View(),
                                       .registry = nodes_.Registry(),
                                       .catalog = nodes_.Catalog(),
                                       .asset = document.mainGraph,
                                       .functions = input_.functions,
                                       .reportsUnusedErrors = true};
    Array<uint8> program(allocator_);
    const auto compiled = CompileControlRigGraph(input, allocator_, diagnostics, program);
    return compiled || compiled.Error() == ErrorCode::InvalidArgument
               ? Result<void>::Success()
               : Result<void>::Failure(compiled.Error());
}

Result<void> ExchangeRigGraphConversion::Check(ExchangeRigAssembly& assembly,
                                               ExchangeRigDraft& draft) noexcept {
    using Severity = nodegraph::GraphDiagnosticSeverity;

    const usize failureCount = failures_.Items().Size();
    Array<Latch> latches(allocator_);
    for (uint32 round = 0; round < exchange_rig_graph_conversion::MaxChecks; ++round) {
        nodegraph::GraphDiagnosticList diagnostics(allocator_);
        if (auto compiled = Compile(draft, diagnostics); !compiled) {
            return compiled;
        }

        bool isFixed = false;
        for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
            const auto code = static_cast<ControlRigDiagnosticCode>(item.code);
            const bool isTiming = code == ControlRigDiagnosticCode::ValueNotReady ||
                                  code == ControlRigDiagnosticCode::ValueMaybeMissing;
            if (isTiming) {
                const auto fixed = Fix(item, assembly, draft, latches);
                if (!fixed) {
                    return Result<void>::Failure(fixed.Error());
                }

                if (fixed.Value()) {
                    isFixed = true;
                    continue;
                }
            }

            if (item.severity == Severity::Error) {
                if (auto failed = FailNode(item, draft); !failed) {
                    return failed;
                }
            }
        }

        if (!isFixed || failures_.Items().Size() != failureCount) {
            return Result<void>::Success();
        }
    }

    // 끝나지 않는 것은 결함이다. 담은 출력을 낸 노드를 모두 옮기지 못한 것으로 본다.
    for (const Latch& latch : latches) {
        if (auto failed =
                failures_.Add(draft.OwnerOf(latch.port.node), ExchangeRigNodeProblem::CompileError,
                              exchange_rig_graph_conversion::CompileReason);
            !failed) {
            return failed;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::FailNode(const nodegraph::GraphDiagnostic& item,
                                                  const ExchangeRigDraft& draft) noexcept {
    const uint32 node = draft.Find(item.node);
    Log::Warning(LogUnrealExchangeControlRig,
                 "Unreal Control Rig {Asset}: {Item}: the converted nodes do not compile: {Reason}",
                 context_.asset,
                 node != ExchangeRigNone ? source_.Nodes()[draft.OwnerOf(node)].name
                                         : StringView("graphs"),
                 item.message.View());
    if (node != ExchangeRigNone) {
        return failures_.Add(draft.OwnerOf(node), ExchangeRigNodeProblem::CompileError,
                             exchange_rig_graph_conversion::CompileReason);
    }

    // 어느 노드의 것인지 모르면 하나씩 뺄 수 없다.
    for (uint32 made = 0; made < draft.NodeCount(); ++made) {
        if (auto failed = failures_.Add(draft.OwnerOf(made), ExchangeRigNodeProblem::CompileError,
                                        exchange_rig_graph_conversion::CompileReason);
            !failed) {
            return failed;
        }
    }

    return Result<void>::Success();
}

Result<bool> ExchangeRigGraphConversion::Fix(const nodegraph::GraphDiagnostic& item,
                                             ExchangeRigAssembly& assembly, ExchangeRigDraft& draft,
                                             Array<Latch>& latches) noexcept {
    const uint32 node = draft.Find(item.node);
    if (node == ExchangeRigNone) {
        return Result<bool>::Success(false);
    }

    // 핀 전체의 진단이 성분에 이은 연결의 것일 수 있다.
    const auto pin = context_.names.Acquire(item.pin);
    if (!pin) {
        return Result<bool>::Failure(pin.Error());
    }

    const StringView pinText = pin.Value().View();
    const Name getter = nodes_.Catalog().FindName(ControlRigGetVariableNodeKey);
    bool isFixed = false;
    // 고치면서 더하는 연결은 보지 않는다.
    const uint32 count = static_cast<uint32>(draft.Edges().Size());
    for (uint32 edge = 0; edge < count; ++edge) {
        const ExchangeRigDraftEdge& candidate = draft.Edges()[edge];
        if (candidate.to.node != node || draft.TypeOf(candidate.from.node) == getter) {
            continue;
        }

        const auto text = context_.names.Acquire(candidate.to.pin);
        if (!text) {
            return Result<bool>::Failure(text.Error());
        }

        const StringView target = text.Value().View();
        const bool isPart = target.ByteCount() > pinText.ByteCount() &&
                            target.StartsWith(pinText) &&
                            target.SliceBytes(pinText.ByteCount(), 1) == ".";
        if (candidate.to.pin != item.pin && !isPart) {
            continue;
        }

        auto fixed = ReadFromVariable(edge, assembly, draft, latches);
        if (!fixed) {
            return fixed;
        }

        isFixed = isFixed || fixed.Value();
    }

    return Result<bool>::Success(isFixed);
}

Result<bool> ExchangeRigGraphConversion::ReadFromVariable(uint32 edge,
                                                          ExchangeRigAssembly& assembly,
                                                          ExchangeRigDraft& draft,
                                                          Array<Latch>& latches) noexcept {
    using namespace exchange_rig_graph_conversion;

    const ExchangeRigPort from = draft.Edges()[edge].from;
    const uint32 reader = draft.Edges()[edge].to.node;
    const Latch* known = nullptr;
    for (const Latch& latch : latches) {
        known = latch.port.node == from.node && latch.port.pin == from.pin ? &latch : known;
    }

    Latch made;
    if (known != nullptr) {
        made = *known;
    } else {
        ErrorCode error = ErrorCode::None;
        ExchangeRigPort exit;
        if (!IsExecutionPort(draft, from.node, "Body", exit, error) && error == ErrorCode::None &&
            !IsExecutionPort(draft, from.node, "Then", exit, error) && error == ErrorCode::None) {
            return Result<bool>::Success(false);
        }

        made.port = from;
        made.type = assembly.Expressions().OutputType(from);
        if (error != ErrorCode::None || made.type == nodegraph::UnresolvedPinType) {
            return error != ErrorCode::None ? Result<bool>::Failure(error)
                                            : Result<bool>::Success(false);
        }

        draft.SetOwnerOf(from.node);
        const auto pin = context_.names.Acquire(from.pin);
        const auto name = pin ? input_.variables.AddHidden(draft, draft.Owner().name,
                                                           pin.Value().View(), made.type)
                              : Result<Name>::Failure(pin.Error());
        const auto setter = name ? input_.variables.AddNode(draft, ControlRigSetVariableNodeKey,
                                                            name.Value(), made.type)
                                 : Result<uint32>::Failure(name.Error());
        const auto target = setter ? draft.Port(setter.Value(), "Value")
                                   : Result<ExchangeRigPort>::Failure(setter.Error());
        if (!target) {
            return Result<bool>::Failure(target.Error());
        }

        made.name = name.Value();
        auto done = draft.Connect(from, target.Value());
        done = done ? assembly.InsertAfter(exit, setter.Value()) : Move(done);
        done = done ? latches.TryPushBack(made) : Move(done);
        if (!done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    draft.SetOwnerOf(reader);
    const auto getter =
        input_.variables.AddNode(draft, ControlRigGetVariableNodeKey, made.name, made.type);
    const auto source = getter ? draft.Port(getter.Value(), "Value")
                               : Result<ExchangeRigPort>::Failure(getter.Error());
    if (!source) {
        return Result<bool>::Failure(source.Error());
    }

    draft.SetEdgeSource(edge, source.Value());
    return Result<bool>::Success(true);
}

// --- 마무리 ---

uint32 ExchangeRigGraphConversion::CountReachedFailures() noexcept {
    functions_.FindBroken(failures_);
    uint32 count = 0;
    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        count += functions_.IsNeeded(item.node) ? 1 : 0;
    }

    return count;
}

Result<void> ExchangeRigGraphConversion::DisableEvents(ExchangeRigAssembly& assembly,
                                                       ExchangeRigDraft& draft,
                                                       Array<Cut>& cuts) noexcept {
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        const uint32 edge =
            source_.RootOf(node) != ExchangeRigNone && IsExchangeRigEvent(source_.Nodes()[node])
                ? assembly.FindEventEdge(node)
                : static_cast<uint32>(ExchangeRigNone);
        if (edge == ExchangeRigNone) {
            continue;
        }

        const uint32 target = draft.OwnerOf(draft.Edges()[edge].to.node);
        draft.RemoveEdge(edge);
        if (auto kept = cuts.TryPushBack(Cut{node, source_.Nodes()[target].name}); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::WarnAboutFailures(uint32 disabledCount) noexcept {
    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        const ExchangeRigSourceNode& node = source_.Nodes()[item.node];
        Log::Warning(LogUnrealExchangeControlRig,
                     "Unreal Control Rig {Asset}: {Graph}: the node {Node} ({Type}) is not "
                     "imported: {Reason}",
                     context_.asset, source_.Graphs()[node.graph].path, node.name, node.type,
                     item.reason);
        if (auto warned = context_.Warn(AssetDiagnosticCode::UntranslatedRigNode,
                                        static_cast<uint64>(item.problem), node.name);
            !warned) {
            return warned;
        }
    }

    if (disabledCount == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogUnrealExchangeControlRig,
                 "Unreal Control Rig {Asset}: {Count} nodes that its events need are not imported; "
                 "the rig does nothing until they are filled in",
                 context_.asset, disabledCount);
    return context_.Warn(AssetDiagnosticCode::RigDisabled, disabledCount, "graphs");
}

Result<void> ExchangeRigGraphConversion::Report(uint32 disabledCount, bool isEmpty) noexcept {
    ExchangeControlRigNodes& report = input_.report;
    report.isDisabled = disabledCount != 0;
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        if (source_.RootOf(node) == ExchangeRigNone ||
            !exchange_rig_graph_conversion::IsCounted(source_.Nodes()[node])) {
            continue;
        }

        ++report.count;
        report.convertedCount += isEmpty || failures_.Contains(node) ? 0 : 1;
    }

    usize droppedCount = 0;
    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        const StringView type = source_.Nodes()[item.node].type;
        // 함수나 이벤트를 부르는 노드와 변수 노드에는 타입이 없다. 부르거나 읽을 것이 없는 것이지
        // Rocks에 노드가 모자란 것이 아니다.
        if (type.IsEmpty() || report.missingTypes.Contains(type)) {
            continue;
        }

        if (report.missingTypes.Size() == ExchangeControlRigMaxMissingTypes) {
            ++droppedCount;
            continue;
        }

        if (auto added = report.missingTypes.TryPushBack(type); !added) {
            return added;
        }
    }

    if (droppedCount != 0) {
        Log::Info(
            LogUnrealExchangeControlRig,
            "Unreal Control Rig {Asset}: {Count} more nodes have types that are not listed in "
            "the tags of the asset",
            context_.asset, droppedCount);
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::WarnAboutValues(Span<const uint32> nodes,
                                                         StringView reason) noexcept {
    Array<uint32> sorted(allocator_);
    if (auto copied = sorted.TryAppend(nodes); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), [](uint32 left, uint32 right) noexcept { return left < right; });
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index != 0 && sorted[index] == sorted[index - 1]) {
            continue;
        }

        if (auto warned = context_.WarnItem(exchange_rig_graph_conversion::Row::Graphs,
                                            source_.Nodes()[sorted[index]].name, reason);
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void>
ExchangeRigGraphConversion::WarnAboutDifferences(Span<const ExchangeRigNote> notes) noexcept {
    for (usize index = 0; index < notes.Size(); ++index) {
        // 노드 하나의 것은 이어져 있다.
        bool isKnown = false;
        for (usize before = index; before-- > 0 && notes[before].node == notes[index].node;) {
            isKnown = isKnown || notes[before].reason == notes[index].reason;
        }

        if (isKnown) {
            continue;
        }

        if (auto warned =
                context_.WarnItem(exchange_rig_graph_conversion::Row::Graphs,
                                  source_.Nodes()[notes[index].node].name, notes[index].reason);
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

void ExchangeRigGraphConversion::LogSkipped(Span<const uint32> nodes) const noexcept {
    for (const uint32 index : nodes) {
        const ExchangeRigSourceNode& node = source_.Nodes()[index];
        Log::Info(LogUnrealExchangeControlRig,
                  "Unreal Control Rig {Asset}: {Graph}: the node {Node} ({Type}) does not change "
                  "the pose and is left out",
                  context_.asset, source_.Graphs()[node.graph].path, node.name, node.type);
    }
}

Result<void> ExchangeRigGraphConversion::FindPlaces(Array<Guid>& places) noexcept {
    places.Clear();
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        const bool isFunction = graph.root != ExchangeRigNone &&
                                source_.Graphs()[graph.root].role == ExchangeRigGraphRole::Function;
        if (auto added = places.TryPushBack(isFunction ? functions_.IdOf(graph.root)
                                                       : input_.document.mainGraph);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::Fold(ExchangeRigDraft& draft,
                                              Array<Guid>& places) noexcept {
    if (auto found = FindPlaces(places); !found) {
        return found;
    }

    ExchangeRigFolding folding({source_, draft, nodes_.Registry(), context_.asset, offsets_.View()},
                               allocator_);
    const auto folded = folding.Run(input_.document, input_.layout, places.View());
    if (!folded) {
        return Result<void>::Failure(folded.Error());
    }

    if (!folded.Value()) {
        return Result<void>::Success();
    }

    // 접은 것이 펼친 것과 달리 컴파일되지 않는 것은 결함이지만, 펼친 것은 돈다.
    nodegraph::GraphDiagnosticList before(allocator_);
    nodegraph::GraphDiagnosticList after(allocator_);
    auto done = Compile(draft, before);
    done = done ? nodegraph::CanonicalizeGraphDocument(input_.document, &input_.layout,
                                                       context_.names, allocator_)
                : Move(done);
    done = done ? Compile(input_.document, after) : Move(done);
    const auto countErrors = [](const nodegraph::GraphDiagnosticList& list) noexcept {
        usize count = 0;
        for (const nodegraph::GraphDiagnostic& item : list.items) {
            count += item.severity == nodegraph::GraphDiagnosticSeverity::Error ? 1 : 0;
        }

        return count;
    };
    if (!done || countErrors(after) <= countErrors(before)) {
        return done;
    }

    Log::Warning(LogUnrealExchangeControlRig,
                 "Unreal Control Rig {Asset}: its collapsed graphs stay expanded", context_.asset);
    done = FindPlaces(places);
    return done ? WriteDocument(draft, input_.document, input_.layout) : Move(done);
}

Result<void> ExchangeRigGraphConversion::AddComments(Span<const Guid> places,
                                                     Span<const Cut> cuts) noexcept {
    ExchangeRigComments comments(source_, context_.asset, offsets_.View(), input_.layout, places,
                                 allocator_);
    auto done = Result<void>::Success();
    for (uint32 node = 0; node < source_.Nodes().Size() && done; ++node) {
        if (source_.RootOf(node) != ExchangeRigNone &&
            source_.Nodes()[node].kind == ExchangeRigNodeKind::Comment) {
            done = comments.AddSource(node);
        }
    }

    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        done = done ? comments.AddFailure(item) : Move(done);
    }

    for (const Cut& cut : cuts) {
        done = done ? comments.AddDisabledEvent(cut.event, cut.target) : Move(done);
    }

    return done;
}

Result<void> ExchangeRigGraphConversion::Commit(ExchangeRigAssembly& assembly,
                                                ExchangeRigDraft& draft) noexcept {
    Array<Cut> cuts(allocator_);
    Array<Guid> places(allocator_);
    const uint32 disabledCount = CountReachedFailures();
    auto done = disabledCount != 0 ? DisableEvents(assembly, draft, cuts) : Result<void>::Success();
    functions_.FindPrivate(assembly.PrivateUses());
    done = done ? WriteDocument(draft, input_.document, input_.layout) : Move(done);
    done = done ? Fold(draft, places) : Move(done);
    done = done ? AddComments(places.View(), cuts.View()) : Move(done);
    done = done ? nodegraph::CanonicalizeGraphDocument(input_.document, &input_.layout,
                                                       context_.names, allocator_)
                : Move(done);
    done = done ? WarnAboutFailures(disabledCount) : Move(done);
    done = done ? Report(disabledCount, false) : Move(done);
    done = done ? WarnAboutValues(assembly.InexactNodes(),
                                  "a value on it cannot be kept as it is; the nearest or default "
                                  "value is used")
                : Move(done);
    done = done ? WarnAboutValues(assembly.OldNameNodes(), ExchangeRigOldNameReason) : Move(done);
    done = done ? WarnAboutValues(assembly.CopiedNodes(),
                                  "it changes a part of a value in place; Rocks changes a copy")
                : Move(done);
    done = done ? WarnAboutDifferences(assembly.Differences()) : Move(done);
    done = done ? functions_.WarnAboutPrivate(context_) : Move(done);
    LogSkipped(assembly.SkippedNodes());
    return done;
}

} // namespace rocks::exchange_detail
