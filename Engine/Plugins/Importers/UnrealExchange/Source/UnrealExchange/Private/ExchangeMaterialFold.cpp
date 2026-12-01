#include "ExchangeMaterialFold.h"

#include <Core/Algorithms.h>
#include <NodeGraph/GraphNameOrder.h>

// 하위 그래프 접기다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b4a 2·4·7).

namespace rocks::exchange_material_graph {

namespace {

// 문서 그래프 번호다(0 = 주 그래프, Composite k = k + 1).
constexpr usize MainGraphIndex = 0;
// 아직 그래프를 정하지 못한 임포터 노드다.
constexpr usize UnresolvedGraph = NoIndex;

struct IdSlot {
    Guid id;
    usize slot = NoIndex;
};

bool IdLess(const Guid& left, const Guid& right) noexcept {
    return nodegraph::CompareGuid(left, right) < 0;
}

usize SubgraphIndex(usize composite) noexcept {
    return composite + 1;
}

usize ParentIndex(const FoldPlan& plan, usize composite) noexcept {
    const usize parent = plan.composites[composite].parent;
    return parent == NoIndex ? MainGraphIndex : SubgraphIndex(parent);
}

// 간선 끝 하나다(바뀐 노드·핀과 그 그래프).
struct FoldEnd {
    usize graph = UnresolvedGraph;
    Guid node;
    Name pin;
};

struct Folder {
    const FoldPlan& plan;
    const nodegraph::NodeTypeRegistry& registry;
    nodegraph::GraphDocument& document;
    nodegraph::GraphDocumentLayout& layout;
    Allocator& allocator;
    usize& corruptSource;
    Array<IdSlot> ids;
    // 평탄 노드마다 들어갈 그래프다(핀 reroute는 쓰지 않는다).
    Array<usize> graphOf;

    usize SlotOf(Guid id) const noexcept {
        const usize at =
            algo::LowerBound(ids.View(), id, [](const IdSlot& item, const Guid& key) noexcept {
                return IdLess(item.id, key);
            });
        return at < ids.Size() && ids[at].id == id ? ids[at].slot : NoIndex;
    }

    // 간선의 내는 끝이다.
    FoldEnd FromEnd(usize slot, Name pin) const noexcept {
        const FoldSlot& item = plan.slots[slot];
        const nodegraph::Graph& main = document.graphs[MainGraphIndex];
        FoldEnd end;
        switch (item.kind) {
        case FoldSlotKind::InputPin:
            end.graph = SubgraphIndex(item.composite);
            end.node = plan.composites[item.composite].inputNode;
            end.pin = item.key;
            return end;
        case FoldSlotKind::OutputPin:
            end.graph = ParentIndex(plan, item.composite);
            end.node = plan.composites[item.composite].node;
            end.pin = item.key;
            return end;
        case FoldSlotKind::Node:
        case FoldSlotKind::Helper:
            break;
        }

        end.graph = graphOf[slot];
        end.node = main.nodes[slot].id;
        end.pin = pin;
        return end;
    }

    // 간선의 받는 끝이다.
    FoldEnd ToEnd(usize slot, Name pin) const noexcept {
        const FoldSlot& item = plan.slots[slot];
        const nodegraph::Graph& main = document.graphs[MainGraphIndex];
        FoldEnd end;
        switch (item.kind) {
        case FoldSlotKind::InputPin:
            end.graph = ParentIndex(plan, item.composite);
            end.node = plan.composites[item.composite].node;
            end.pin = item.key;
            return end;
        case FoldSlotKind::OutputPin:
            end.graph = SubgraphIndex(item.composite);
            end.node = plan.composites[item.composite].outputNode;
            end.pin = item.key;
            return end;
        case FoldSlotKind::Node:
        case FoldSlotKind::Helper:
            break;
        }

        end.graph = graphOf[slot];
        end.node = main.nodes[slot].id;
        end.pin = pin;
        return end;
    }

    Result<void> Mismatch() noexcept {
        corruptSource = NoIndex;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 평탄 노드 id 색인과 노드마다의 그래프(임포터 노드는 받는 끝을 따라간다)다.
    Result<void> AssignGraphs() noexcept {
        const nodegraph::Graph& main = document.graphs[MainGraphIndex];
        for (usize slot = 0; slot < main.nodes.Size(); ++slot) {
            IdSlot item;
            item.id = main.nodes[slot].id;
            item.slot = slot;
            if (auto pushed = ids.TryPushBack(item); !pushed) {
                return pushed;
            }

            const FoldSlot& kind = plan.slots[slot];
            const usize graph = kind.kind != FoldSlotKind::Node ? UnresolvedGraph
                                : kind.composite == NoIndex     ? MainGraphIndex
                                                                : SubgraphIndex(kind.composite);
            if (auto pushed = graphOf.TryPushBack(graph); !pushed) {
                return pushed;
            }
        }

        algo::Sort(ids.View(), [](const IdSlot& left, const IdSlot& right) noexcept {
            return IdLess(left.id, right.id);
        });

        // 임포터 노드: 출력이 이어진 받는 끝의 그래프다(사슬은 정할 수 있는 것부터 반복 — 한 번에
        // 하나 이상 정해지므로 노드 수만큼이면 끝난다).
        bool changed = true;
        while (changed) {
            changed = false;
            for (const nodegraph::GraphEdge& edge : main.edges) {
                const usize from = SlotOf(edge.fromNode);
                const usize to = SlotOf(edge.toNode);
                if (from == NoIndex || to == NoIndex) {
                    return Mismatch();
                }

                if (plan.slots[from].kind != FoldSlotKind::Helper ||
                    graphOf[from] != UnresolvedGraph) {
                    continue;
                }

                const FoldEnd end = ToEnd(to, edge.toPin);
                if (end.graph != UnresolvedGraph) {
                    graphOf[from] = end.graph;
                    changed = true;
                }
            }
        }

        // 출력이 없는 임포터 노드(Material.Output)는 주 그래프다.
        for (usize slot = 0; slot < graphOf.Size(); ++slot) {
            if (plan.slots[slot].kind == FoldSlotKind::Helper && graphOf[slot] == UnresolvedGraph) {
                graphOf[slot] = MainGraphIndex;
            }
        }

        return Result<void>::Success();
    }

    Result<usize> AddNode(usize graph, Guid id, Name type, Vec2 position) noexcept {
        nodegraph::GraphNode node(allocator);
        node.id = id;
        node.type = type;
        node.typeSchemaVersion = nodegraph::BoundarySchemaVersion;
        if (auto pushed = document.graphs[graph].nodes.TryPushBack(Move(node)); !pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        nodegraph::NodeLayout placed(allocator);
        placed.node = id;
        placed.position = position;
        Array<nodegraph::NodeLayout>& nodes = layout.graphs[graph].nodes;
        if (auto pushed = nodes.TryPushBack(Move(placed)); !pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        return Result<usize>::Success(nodes.Size() - 1);
    }

    // 하위 그래프와 그 layout을 만든다(번호 = Composite 번호 + 1).
    Result<void> AddGraphs() noexcept {
        for (const FoldComposite& composite : plan.composites) {
            nodegraph::Graph graph(allocator);
            graph.id = composite.graph;
            graph.role = nodegraph::GraphRole::Collapsed;
            graph.ownerNode = composite.node;
            if (auto copied = graph.inputs.TryAppend(composite.inputs.View()); !copied) {
                return copied;
            }

            if (auto copied = graph.outputs.TryAppend(composite.outputs.View()); !copied) {
                return copied;
            }

            if (auto pushed = document.graphs.TryPushBack(Move(graph)); !pushed) {
                return pushed;
            }

            nodegraph::GraphLayout placed(allocator);
            placed.graph = composite.graph;
            if (auto assigned = placed.title.TryAssign(composite.title); !assigned) {
                return assigned;
            }

            if (auto pushed = layout.graphs.TryPushBack(Move(placed)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 평탄 노드를 그래프마다 옮긴다(핀 reroute는 뺀다).
    Result<void> MoveNodes() noexcept {
        nodegraph::Graph& main = document.graphs[MainGraphIndex];
        nodegraph::GraphLayout& mainLayout = layout.graphs[MainGraphIndex];
        Array<nodegraph::GraphNode> mainNodes(allocator);
        Array<nodegraph::NodeLayout> mainPlaced(allocator);
        for (usize slot = 0; slot < main.nodes.Size(); ++slot) {
            const FoldSlotKind kind = plan.slots[slot].kind;
            if (kind == FoldSlotKind::InputPin || kind == FoldSlotKind::OutputPin) {
                continue;
            }

            const usize graph = graphOf[slot];
            Array<nodegraph::GraphNode>& nodes =
                graph == MainGraphIndex ? mainNodes : document.graphs[graph].nodes;
            Array<nodegraph::NodeLayout>& placed =
                graph == MainGraphIndex ? mainPlaced : layout.graphs[graph].nodes;
            if (auto pushed = nodes.TryPushBack(Move(main.nodes[slot])); !pushed) {
                return pushed;
            }

            if (auto pushed = placed.TryPushBack(Move(mainLayout.nodes[slot])); !pushed) {
                return pushed;
            }
        }

        main.nodes = Move(mainNodes);
        mainLayout.nodes = Move(mainPlaced);

        // Graph.Collapsed는 부모 그래프, 경계 노드는 하위 그래프다.
        for (usize index = 0; index < plan.composites.Size(); ++index) {
            const FoldComposite& composite = plan.composites[index];
            const usize sub = SubgraphIndex(index);
            const usize parent = ParentIndex(plan, index);
            auto added =
                AddNode(parent, composite.node, registry.CollapsedType(), composite.position);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            // Composite 노드의 layout 부가 값이다(UX4b1b4a 7).
            nodegraph::NodeLayout& placed = layout.graphs[parent].nodes[added.Value()];
            placed.collapsed = composite.collapsed;
            placed.bubbleVisible = composite.bubbleVisible;
            if (auto assigned = placed.bubble.TryAssign(composite.bubble); !assigned) {
                return assigned;
            }

            if (auto boundary = AddNode(sub, composite.inputNode, registry.GraphInputType(),
                                        composite.inputPosition);
                !boundary) {
                return Result<void>::Failure(boundary.Error());
            }

            if (auto boundary = AddNode(sub, composite.outputNode, registry.GraphOutputType(),
                                        composite.outputPosition);
                !boundary) {
                return Result<void>::Failure(boundary.Error());
            }
        }

        // 주석.
        Array<nodegraph::CommentBox>& comments = mainLayout.comments;
        Array<nodegraph::CommentBox> kept(allocator);
        for (usize index = 0; index < comments.Size(); ++index) {
            usize graph = MainGraphIndex;
            for (const FoldComment& comment : plan.comments) {
                graph = comment.id == comments[index].id ? SubgraphIndex(comment.composite) : graph;
            }

            Array<nodegraph::CommentBox>& target =
                graph == MainGraphIndex ? kept : layout.graphs[graph].comments;
            if (auto pushed = target.TryPushBack(Move(comments[index])); !pushed) {
                return pushed;
            }
        }

        comments = Move(kept);
        return Result<void>::Success();
    }

    // 바뀐 간선의 두 끝이 같은 그래프인가(문서를 바꾸기 전에 모두 따진다 — UX4b1b4a 4).
    Result<void> CheckEdges() noexcept {
        for (const nodegraph::GraphEdge& edge : document.graphs[MainGraphIndex].edges) {
            const usize from = SlotOf(edge.fromNode);
            const usize to = SlotOf(edge.toNode);
            if (from == NoIndex || to == NoIndex) {
                return Mismatch();
            }

            if (FromEnd(from, edge.fromPin).graph != ToEnd(to, edge.toPin).graph) {
                // 받는 노드(임포터 노드면 내는 노드)의 내보낸 번호다.
                corruptSource = plan.slots[to].source != NoIndex ? plan.slots[to].source
                                                                 : plan.slots[from].source;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    // 간선 끝을 바꿔 그래프마다 넣는다(노드를 옮기기 전 — 평탄 노드 색인을 쓴다).
    Result<void> MoveEdges() noexcept {
        Array<nodegraph::GraphEdge> mainEdges(allocator);
        for (const nodegraph::GraphEdge& edge : document.graphs[MainGraphIndex].edges) {
            const usize from = SlotOf(edge.fromNode);
            const usize to = SlotOf(edge.toNode);
            if (from == NoIndex || to == NoIndex) {
                return Mismatch();
            }

            const FoldEnd out = FromEnd(from, edge.fromPin);
            const FoldEnd in = ToEnd(to, edge.toPin);
            if (out.graph != in.graph) {
                return Mismatch();
            }

            nodegraph::GraphEdge moved = edge;
            moved.fromNode = out.node;
            moved.fromPin = out.pin;
            moved.toNode = in.node;
            moved.toPin = in.pin;
            Array<nodegraph::GraphEdge>& target =
                out.graph == MainGraphIndex ? mainEdges : document.graphs[out.graph].edges;
            if (auto pushed = target.TryPushBack(moved); !pushed) {
                return pushed;
            }
        }

        document.graphs[MainGraphIndex].edges = Move(mainEdges);
        return Result<void>::Success();
    }
};

} // namespace

Result<void> FoldMaterialSubgraphs(const FoldPlan& plan,
                                   const nodegraph::NodeTypeRegistry& registry,
                                   nodegraph::GraphDocument& document,
                                   nodegraph::GraphDocumentLayout& layout, Allocator& allocator,
                                   usize& corruptSource) noexcept {
    corruptSource = NoIndex;
    if (plan.composites.IsEmpty()) {
        return Result<void>::Success();
    }

    if (document.graphs.Size() != 1 || layout.graphs.Size() != 1 ||
        plan.slots.Size() != document.graphs[MainGraphIndex].nodes.Size() ||
        layout.graphs[MainGraphIndex].nodes.Size() != plan.slots.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 노드와 layout은 같은 번호다(번역기 AddNode 계약).
    for (usize slot = 0; slot < plan.slots.Size(); ++slot) {
        if (!(layout.graphs[MainGraphIndex].nodes[slot].node ==
              document.graphs[MainGraphIndex].nodes[slot].id)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Folder folder{plan,
                  registry,
                  document,
                  layout,
                  allocator,
                  corruptSource,
                  Array<IdSlot>(allocator),
                  Array<usize>(allocator)};
    if (auto assigned = folder.AssignGraphs(); !assigned) {
        return assigned;
    }

    if (auto checked = folder.CheckEdges(); !checked) {
        return checked;
    }

    if (auto added = folder.AddGraphs(); !added) {
        return added;
    }

    if (auto moved = folder.MoveEdges(); !moved) {
        return moved;
    }

    return folder.MoveNodes();
}

} // namespace rocks::exchange_material_graph
