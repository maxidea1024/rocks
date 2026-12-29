#include "ExchangeRigGraphConversion.h"

#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphValidation.h>

#include "ExchangeContentGuid.h"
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

} // namespace exchange_rig_graph_conversion

Result<void> ExchangeRigGraphConversion::Run() noexcept {
    using namespace exchange_rig_graph_conversion;

    if (auto read = source_.Read(input_.graphs, context_); !read) {
        return read;
    }

    if (auto warned = WarnAboutFunctions(); !warned) {
        return warned;
    }

    bool hasNodes = false;
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        hasNodes = hasNodes || (graph.role == ExchangeRigGraphRole::Event && graph.nodeCount != 0);
    }

    if (!hasNodes) {
        return Result<void>::Success();
    }

    auto ready = order_.Build();
    ready = ready ? FindOffsets() : Move(ready);
    ready = ready && input_.documentNodes == nullptr ? ownNodes_.Update() : Move(ready);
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
    const uint32 disabledCount = CountReachedFailures();
    return WarnAboutFailures(disabledCount != 0 ? disabledCount : 1);
}

Result<void> ExchangeRigGraphConversion::WarnAboutFunctions() noexcept {
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        if (graph.role != ExchangeRigGraphRole::Function) {
            continue;
        }

        if (auto warned = context_.WarnItem(exchange_rig_graph_conversion::Row::Graphs, graph.path,
                                            "the function is not imported");
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::FindOffsets() noexcept {
    float next = 0.0f;
    bool isFirst = true;
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        Vec2 offset(0.0f, 0.0f);
        const Span<const ExchangeRigSourceNode> nodes = source_.NodesOf(graph);
        if (graph.role == ExchangeRigGraphRole::Event && !nodes.IsEmpty()) {
            float top = nodes[0].position.y;
            float bottom = top;
            for (const ExchangeRigSourceNode& node : nodes) {
                top = node.position.y < top ? node.position.y : top;
                bottom = node.position.y > bottom ? node.position.y : bottom;
            }

            // 첫 그래프는 UE의 자리 그대로다.
            offset.y = isFirst ? 0.0f : next - top;
            next = bottom + offset.y + exchange_rig_graph_conversion::GraphGap;
            isFirst = false;
        }

        if (auto added = offsets_.TryPushBack(offset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphConversion::WriteNodes(ExchangeRigAssembly& assembly) noexcept {
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        if (!IsEventNode(node) || failures_.Contains(node)) {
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
    const ExchangeRigAssemblyInput input{source_,   order_, input_.types, input_.variables, values_,
                                         failures_, table_, controls_,    offsets_.View()};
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
ExchangeRigGraphConversion::Compile(const ExchangeRigDraft& draft,
                                    nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    nodegraph::GraphDocument document(allocator_);
    document.domain = input_.document.domain;
    document.documentFormatVersion = input_.document.documentFormatVersion;
    document.mainGraph = input_.document.mainGraph;
    nodegraph::Graph graph(allocator_);
    graph.id = document.mainGraph;
    nodegraph::GraphLayout unused(allocator_);
    auto done = draft.Write(graph, unused);
    done = done ? document.graphs.TryPushBack(Move(graph)) : Move(done);
    done = done
               ? nodegraph::CanonicalizeGraphDocument(document, nullptr, context_.names, allocator_)
               : Move(done);
    if (!done) {
        return done;
    }

    const ControlRigCompileInput input{.document = document,
                                       .variables = input_.rigVariables.View(),
                                       .registry = nodes_.Registry(),
                                       .catalog = nodes_.Catalog(),
                                       .asset = document.mainGraph};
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
        const auto setter = name ? ExchangeRigVariables::AddNode(
                                       draft, ControlRigSetVariableNodeKey, name.Value(), made.type)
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
        ExchangeRigVariables::AddNode(draft, ControlRigGetVariableNodeKey, made.name, made.type);
    const auto source = getter ? draft.Port(getter.Value(), "Value")
                               : Result<ExchangeRigPort>::Failure(getter.Error());
    if (!source) {
        return Result<bool>::Failure(source.Error());
    }

    draft.SetEdgeSource(edge, source.Value());
    return Result<bool>::Success(true);
}

// --- 마무리 ---

uint32 ExchangeRigGraphConversion::CountReachedFailures() const noexcept {
    uint32 count = 0;
    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        count += order_.IsReached(item.node) ? 1 : 0;
    }

    return count;
}

Result<void> ExchangeRigGraphConversion::DisableEvents(ExchangeRigAssembly& assembly,
                                                       ExchangeRigDraft& draft,
                                                       ExchangeRigComments& comments) noexcept {
    for (uint32 node = 0; node < source_.Nodes().Size(); ++node) {
        if (!IsEventNode(node) || !IsExchangeRigEvent(source_.Nodes()[node])) {
            continue;
        }

        const uint32 edge = assembly.FindEventEdge(node);
        if (edge == ExchangeRigNone) {
            continue;
        }

        const uint32 target = draft.OwnerOf(draft.Edges()[edge].to.node);
        draft.RemoveEdge(edge);
        if (auto added = comments.AddDisabledEvent(node, source_.Nodes()[target].name); !added) {
            return added;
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

Result<void> ExchangeRigGraphConversion::Commit(ExchangeRigAssembly& assembly,
                                                ExchangeRigDraft& draft) noexcept {
    nodegraph::GraphLayout& layout = input_.layout.graphs[0];
    ExchangeRigComments comments(source_, context_.asset, offsets_.View(), layout, allocator_);
    auto done = Result<void>::Success();
    for (uint32 node = 0; node < source_.Nodes().Size() && done; ++node) {
        if (IsEventNode(node) && source_.Nodes()[node].kind == ExchangeRigNodeKind::Comment) {
            done = comments.AddSource(node);
        }
    }

    for (const ExchangeRigFailures::Item& item : failures_.Items()) {
        done = done ? comments.AddFailure(item) : Move(done);
    }

    const uint32 disabledCount = CountReachedFailures();
    if (disabledCount != 0) {
        done = done ? DisableEvents(assembly, draft, comments) : Move(done);
    }

    done = done ? draft.Write(input_.document.graphs[0], layout) : Move(done);
    done = done ? nodegraph::CanonicalizeGraphDocument(input_.document, &input_.layout,
                                                       context_.names, allocator_)
                : Move(done);
    done = done ? WarnAboutFailures(disabledCount) : Move(done);
    done = done ? WarnAboutValues(assembly.InexactNodes(),
                                  "a value on it cannot be kept as it is; the nearest or default "
                                  "value is used")
                : Move(done);
    done = done ? WarnAboutValues(assembly.OldNameNodes(), ExchangeRigOldNameReason) : Move(done);
    done = done ? WarnAboutValues(assembly.CopiedNodes(),
                                  "it changes a part of a value in place; Rocks changes a copy")
                : Move(done);
    done = done ? WarnAboutDifferences(assembly.Differences()) : Move(done);
    LogSkipped(assembly.SkippedNodes());
    return done;
}

} // namespace rocks::exchange_detail
