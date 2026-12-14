#include "NodeGraphToolsLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Text/NamePool.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphPassThrough.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraphTools/GraphReconnect.h>

// Delete and Reconnect 명령 목록 계산이다(Docs/Design/NodeGraph 11.4.8절 GD-V74).
namespace rocks::nodegraph {

namespace {

// 시험 실행 mutator의 출처 표지다(사본에만 쓴다 — 통지 구독자가 없다).
constexpr uint64 ReconnectDryRunSource = 1;

// 시험 실행 id 원천이다. RemoveNodes·Connect(requireMake)는 id를 뽑지 않는다 — 뽑히면 결함이라
// Unsupported로 실패시킨다.
class ReconnectNoIds final : public GraphIdSource {
public:
    Result<Guid> Next() noexcept override {
        return Result<Guid>::Failure(ErrorCode::Unsupported);
    }
};

// 쌍 하나다(위쪽 끝 출력 핀 → 아래쪽 끝 입력 핀).
struct ReconnectPair {
    PinRef from;
    PinRef to;
};

bool ReconnectSameEnd(const PinRef& left, const PinRef& right) noexcept {
    return left.node == right.node && left.pin == right.pin;
}

// 깊이 우선 전개의 한 칸이다(노드와 그 통과 핀 쪽 간선, 다음 볼 간선 번호).
struct ReconnectFrame {
    explicit ReconnectFrame(Allocator& allocator) noexcept : edges(allocator) {
    }

    Guid node;
    Array<GraphEdge> edges;
    usize next = 0;
};

// 다시 잇지 못한 사유 문구다(진단 메시지 끝 — 영어).
StringView ReconnectReasonText(GraphReconnectCode code) noexcept {
    switch (code) {
    case GraphReconnectCode::NotMake:
        return "the graph schema does not allow a plain connection between the two pins";
    case GraphReconnectCode::WouldCycle:
        return "the link would close a reroute cycle";
    case GraphReconnectCode::MissingPin:
        return "one end is not a current pin of a known node type";
    case GraphReconnectCode::GraphFull:
        return "the graph has reached its edge limit";
    }

    return "unknown reason";
}

// 시험 실행 Connect 실패 사유를 진단 코드로 바꾼다(11.4.8절 GD-V74 표). EdgeExists는 건너뜀
// (skip), 표에 없는 사유는 오류다.
enum class ReconnectOutcome : uint8 {
    Diagnose,
    Skip,
    Fail
};

ReconnectOutcome ReconnectClassify(GraphCommandReason reason, GraphReconnectCode& code) noexcept {
    switch (reason) {
    case GraphCommandReason::EdgeExists:
        return ReconnectOutcome::Skip;
    case GraphCommandReason::ConnectDenied:
    case GraphCommandReason::EdgeLimit:
        code = GraphReconnectCode::NotMake;
        return ReconnectOutcome::Diagnose;
    case GraphCommandReason::RerouteCycle:
        code = GraphReconnectCode::WouldCycle;
        return ReconnectOutcome::Diagnose;
    case GraphCommandReason::PinMissing:
    case GraphCommandReason::RetainedPin:
    case GraphCommandReason::NodeMissing:
    case GraphCommandReason::PinDirection:
    // 끝 노드가 자리 노드(등록되지 않은 종류·버전)라 핀을 모른다.
    case GraphCommandReason::TypeUnknown:
    case GraphCommandReason::TypeVersion:
        code = GraphReconnectCode::MissingPin;
        return ReconnectOutcome::Diagnose;
    case GraphCommandReason::GraphFull:
        code = GraphReconnectCode::GraphFull;
        return ReconnectOutcome::Diagnose;
    default:
        return ReconnectOutcome::Fail;
    }
}

class ReconnectBuilder {
public:
    ReconnectBuilder(const GraphDocument& document, const GraphDocumentLayout& layout,
                     const NodeTypeRegistry& registry, Guid graph, Span<const Guid> nodes,
                     Allocator& allocator, GraphReconnectResult& out) noexcept
        : document_(document), layout_(layout), registry_(registry), graphId_(graph), nodes_(nodes),
          allocator_(allocator), out_(out), view_(document, registry),
          schema_(registry.FindSchema(document.domain)), set_(allocator), passThrough_(allocator),
          pairs_(allocator) {
    }

    Result<void> Run() noexcept {
        out_.commands.Clear();
        out_.diagnostics.items.Clear();
        graph_ = view_.FindGraph(graphId_);
        if (graph_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        for (const Guid& id : nodes_) {
            if (view_.FindNode(*graph_, id) == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            // 중복 id는 시험 실행의 RemoveNodes가 거부한다(여기서는 집합에 한 번).
            if (auto added = set_.Add(Guid(id)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (auto found = FindPassThrough(); !found) {
            return found;
        }

        if (auto paired = CollectPairs(); !paired) {
            return paired;
        }

        if (auto removed = out_.commands.RemoveNodes(graphId_, nodes_); !removed) {
            return removed;
        }

        // 쌍이 없어도 시험 실행한다(RemoveNodes 검증 — 지울 수 없는 노드·중복 id는 여기서 오류).
        return DryRun();
    }

private:
    bool InSet(Guid id) const noexcept {
        return set_.Contains(id);
    }

    // S의 노드마다 통과 핀을 찾는다(없는 노드는 표에 넣지 않는다).
    Result<void> FindPassThrough() noexcept {
        for (const GraphNode& node : graph_->nodes) {
            if (!InSet(node.id)) {
                continue;
            }

            PassThroughPair pins;
            auto found = schema_ != nullptr
                             ? schema_->FindPassThroughPins(view_, *graph_, node, allocator_, pins)
                             : DefaultPassThroughPins(view_, *graph_, node, allocator_, pins);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            if (!found.Value()) {
                continue;
            }

            // None 핀은 CollectEdgesFrom에서 "모든 출력 핀"이라 비통과 간선까지 잇게 된다 — hook
            // 계약 위반이다.
            if (!pins.input.IsValid() || pins.input.IsNone() || !pins.output.IsValid() ||
                pins.output.IsNone()) {
                Log::Warning(LogNodeGraphTools,
                             "A graph schema gave graph node {Node} a pass-through pair without "
                             "both pin keys",
                             node.id);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto inserted = passThrough_.Insert(Guid(node.id), PassThroughPair(pins));
                !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    // start의 통과 핀 쪽 간선을 frame에 담는다(upstream이면 통과 입력으로 들어오는 간선 — 정규
    // 순서, 아니면 통과 출력에서 나가는 간선 — 출력 간선 순서).
    Result<void> FillFrame(ReconnectFrame& frame, const PassThroughPair& pins,
                           bool upstream) noexcept {
        if (!upstream) {
            return view_.CollectEdgesFrom(*graph_, frame.node, pins.output, frame.edges);
        }

        for (const GraphEdge& edge : view_.EdgesInto(*graph_, frame.node)) {
            if (!(edge.toPin == pins.input)) {
                continue;
            }

            if (auto pushed = frame.edges.TryPushBack(GraphEdge(edge)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // start에서 한 방향으로 깊이 우선 전개해 S 밖 끝을 처음 나온 순서로 ends에 담는다. 들른 노드
    // 표는 이 전개마다 새로다(순환 사슬·자기 고리에서 끝난다).
    Result<void> CollectEnds(Guid start, bool upstream, Array<PinRef>& ends) noexcept {
        ends.Clear();
        HashSet<Guid> visited(allocator_);
        Array<ReconnectFrame> stack(allocator_);
        const auto enter = [&](Guid node) noexcept -> Result<void> {
            const PassThroughPair* pins = passThrough_.Find(node);
            if (auto marked = visited.Add(Guid(node)); !marked) {
                return Result<void>::Failure(marked.Error());
            }

            ReconnectFrame frame(allocator_);
            frame.node = node;
            if (auto filled = FillFrame(frame, *pins, upstream); !filled) {
                return filled;
            }

            return stack.TryPushBack(Move(frame));
        };

        if (auto entered = enter(start); !entered) {
            return entered;
        }

        while (!stack.IsEmpty()) {
            ReconnectFrame& top = stack[stack.Size() - 1];
            if (top.next == top.edges.Size()) {
                (void)stack.TryRemoveAt(stack.Size() - 1); // 줄이기는 실패하지 않는다.
                continue;
            }

            const GraphEdge edge = top.edges[top.next++];
            const PinRef end =
                upstream ? PinRef{edge.fromNode, edge.fromPin} : PinRef{edge.toNode, edge.toPin};
            if (!InSet(end.node)) {
                bool seen = false;
                for (const PinRef& existing : ends) {
                    seen = seen || ReconnectSameEnd(existing, end);
                }

                if (!seen) {
                    if (auto pushed = ends.TryPushBack(PinRef(end)); !pushed) {
                        return pushed;
                    }
                }

                continue;
            }

            // S 안 노드는 통과 핀 노드이고 간선이 그 통과 핀(위쪽이면 출력, 아래쪽이면 입력)에 닿을
            // 때만 이어 간다. 그 밖(비통과 핀·통과 핀 없는 노드·다시 들름)은 그 가지의 끝이 없다.
            const PassThroughPair* pins = passThrough_.Find(end.node);
            const bool through =
                pins != nullptr && (upstream ? end.pin == pins->output : end.pin == pins->input);
            if (!through || visited.Contains(end.node)) {
                continue;
            }

            if (auto entered = enter(end.node); !entered) {
                return entered;
            }
        }

        return Result<void>::Success();
    }

    // S의 통과 핀 노드를 그래프 순서로 보며 위쪽 끝 × 아래쪽 끝 쌍을 모은다(같은 쌍은 한 번).
    Result<void> CollectPairs() noexcept {
        Array<PinRef> ups(allocator_);
        Array<PinRef> downs(allocator_);
        for (const GraphNode& node : graph_->nodes) {
            if (!InSet(node.id) || passThrough_.Find(node.id) == nullptr) {
                continue;
            }

            if (auto collected = CollectEnds(node.id, true, ups); !collected) {
                return collected;
            }

            if (auto collected = CollectEnds(node.id, false, downs); !collected) {
                return collected;
            }

            for (const PinRef& from : ups) {
                for (const PinRef& to : downs) {
                    bool seen = false;
                    for (const ReconnectPair& pair : pairs_) {
                        seen = seen ||
                               (ReconnectSameEnd(pair.from, from) && ReconnectSameEnd(pair.to, to));
                    }

                    if (seen) {
                        continue;
                    }

                    if (auto pushed = pairs_.TryPushBack(ReconnectPair{from, to}); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    // 문서 사본에 RemoveNodes와 쌍마다 Connect 하나를 실행해 이어진 것만 명령 목록에 넣는다.
    Result<void> DryRun() noexcept {
        GraphDocument document(allocator_);
        GraphDocumentLayout layout(allocator_);
        if (auto cloned = CloneGraphDocument(document_, document); !cloned) {
            return cloned;
        }

        if (auto cloned = CloneGraphDocumentLayout(layout_, layout); !cloned) {
            return cloned;
        }

        ReconnectNoIds ids;
        GraphMutator mutator(document, layout, registry_, ids);
        if (auto initialized = mutator.Initialize(); !initialized) {
            return initialized;
        }

        GraphCommandFailure failure;
        if (auto removed =
                mutator.Execute(ReconnectDryRunSource, mutator.Revision(), out_.commands, &failure);
            !removed) {
            // 지울 수 없는 노드·중복 id(호출자 계약 위반) 또는 할당 실패다.
            Log::Warning(LogNodeGraphTools,
                         "Delete and Reconnect could not remove {Count} graph nodes ({Error}, "
                         "reason {Reason})",
                         static_cast<uint64>(nodes_.Size()), ErrorCodeName(removed.Error()),
                         GraphCommandReasonName(failure.reason));
            return Result<void>::Failure(removed.Error());
        }

        for (const ReconnectPair& pair : pairs_) {
            GraphEdge edge;
            edge.fromNode = pair.from.node;
            edge.fromPin = pair.from.pin;
            edge.toNode = pair.to.node;
            edge.toPin = pair.to.pin;
            GraphCommandList one(allocator_);
            if (auto added = one.Connect(graphId_, edge, true); !added) {
                return added;
            }

            failure = GraphCommandFailure{};
            auto connected =
                mutator.Execute(ReconnectDryRunSource, mutator.Revision(), one, &failure);
            if (connected) {
                if (auto added = out_.commands.Connect(graphId_, edge, true); !added) {
                    return added;
                }

                continue;
            }

            if (connected.Error() != ErrorCode::InvalidArgument) {
                return Result<void>::Failure(connected.Error());
            }

            GraphReconnectCode code = GraphReconnectCode::NotMake;
            const ReconnectOutcome outcome = ReconnectClassify(failure.reason, code);
            if (outcome == ReconnectOutcome::Skip) {
                continue;
            }

            if (outcome == ReconnectOutcome::Fail) {
                Log::Warning(LogNodeGraphTools,
                             "Delete and Reconnect met an unclassified link failure {Reason} into "
                             "graph node {Node}",
                             GraphCommandReasonName(failure.reason), pair.to.node);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto noted = Diagnose(pair, code); !noted) {
                return noted;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Diagnose(const ReconnectPair& pair, GraphReconnectCode code) noexcept {
        auto pin = registry_.Names().Acquire(pair.from.pin);
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        StringBuilder<> message(allocator_);
        if (auto formatted = message.TryAppendFormat(
                "The link from pin {} of graph node {} was not reconnected: {}", pin.Value().View(),
                pair.from.node, ReconnectReasonText(code));
            !formatted) {
            return formatted;
        }

        return out_.diagnostics.Add(GraphDiagnosticSeverity::Info, static_cast<uint32>(code),
                                    Guid(), graphId_, pair.to.node, pair.to.pin, message.View());
    }

    const GraphDocument& document_;
    const GraphDocumentLayout& layout_;
    const NodeTypeRegistry& registry_;
    Guid graphId_;
    Span<const Guid> nodes_;
    Allocator& allocator_;
    GraphReconnectResult& out_;
    GraphReadView view_;
    const GraphSchema* schema_;
    const Graph* graph_ = nullptr;
    HashSet<Guid> set_;
    HashMap<Guid, PassThroughPair> passThrough_;
    Array<ReconnectPair> pairs_;
};

} // namespace

Result<void> BuildDeleteAndReconnectCommands(const GraphDocument& document,
                                             const GraphDocumentLayout& layout,
                                             const NodeTypeRegistry& registry, Guid graph,
                                             Span<const Guid> nodes, Allocator& allocator,
                                             GraphReconnectResult& out) noexcept {
    ReconnectBuilder builder(document, layout, registry, graph, nodes, allocator, out);
    return builder.Run();
}

} // namespace rocks::nodegraph
