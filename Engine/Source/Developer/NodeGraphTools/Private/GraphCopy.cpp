#include <Core/Algorithms.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraphTools/GraphPaste.h>

// 복사다(Docs/Design/NodeGraph 9.4절 "복사", 하위 그래프는 10.2절).
namespace rocks::nodegraph {
namespace {

const Graph* CopyFindGraph(const GraphDocument& document, Guid id) noexcept {
    for (const Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

const GraphLayout* CopyFindGraphLayout(const GraphDocumentLayout* layout, Guid id) noexcept {
    if (layout == nullptr) {
        return nullptr;
    }

    for (const GraphLayout& graph : layout->graphs) {
        if (graph.graph == id) {
            return &graph;
        }
    }

    return nullptr;
}

// 정렬된 id 배열에서 찾는다.
bool CopyContains(const Array<Guid>& sorted, Guid id) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 compared = CompareGuid(sorted[middle], id);
        if (compared == 0) {
            return true;
        }

        if (compared < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return false;
}

// 정렬된 배열에 id를 넣는다. 이미 있으면 거짓이다.
Result<bool> CopyInsertSorted(Array<Guid>& sorted, Guid id) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 compared = CompareGuid(sorted[middle], id);
        if (compared == 0) {
            return Result<bool>::Success(false);
        }

        if (compared < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (auto inserted = sorted.TryInsert(id, low); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    return Result<bool>::Success(true);
}

// 노드의 배치를 복사한다. 배치가 없으면 기본 배치다. 정규 순서(노드 id 순)면 바로 찾고, 아니면
// 처음부터 찾는다.
Result<void> CopyNodeLayout(const GraphLayout* graph, Guid node, NodeLayout& out) noexcept {
    out.node = node;
    if (graph == nullptr) {
        return Result<void>::Success();
    }

    const Span<const NodeLayout> layouts = graph->nodes.View();
    const usize at =
        algo::LowerBound(layouts, node, [](const NodeLayout& layout, const Guid& value) noexcept {
            return CompareGuid(layout.node, value) < 0;
        });
    if (at < layouts.Size() && layouts[at].node == node) {
        return CloneNodeLayout(layouts[at], out);
    }

    for (const NodeLayout& layout : layouts) {
        if (layout.node == node) {
            return CloneNodeLayout(layout, out);
        }
    }

    return Result<void>::Success();
}

// 하위 그래프 하나를 조각 형식으로 옮긴다.
Result<void> CopyOwnedGraph(const Graph& source, const GraphLayout* layout,
                            GraphFragmentGraph& out) noexcept {
    out.id = source.id;
    out.role = source.role;
    out.domainRole = source.domainRole;
    out.ownerNode = source.ownerNode;
    if (auto copied = out.inputs.TryAppend(source.inputs.View()); !copied) {
        return copied;
    }

    if (auto copied = out.outputs.TryAppend(source.outputs.View()); !copied) {
        return copied;
    }

    for (const GraphNode& node : source.nodes) {
        auto entry = out.nodes.TryEmplaceBack(out.nodes.GetAllocator());
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        if (auto cloned = CloneGraphNode(node, entry.Value()->node); !cloned) {
            return cloned;
        }

        if (auto cloned = CopyNodeLayout(layout, node.id, entry.Value()->layout); !cloned) {
            return cloned;
        }
    }

    if (auto copied = out.edges.TryAppend(source.edges.View()); !copied) {
        return copied;
    }

    if (layout == nullptr) {
        return Result<void>::Success();
    }

    if (auto copied = out.title.TryAssign(layout->title.View()); !copied) {
        return copied;
    }

    for (const CommentBox& comment : layout->comments) {
        auto entry = out.comments.TryEmplaceBack(out.comments.GetAllocator());
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        if (auto cloned = CloneCommentBox(comment, *entry.Value()); !cloned) {
            return cloned;
        }
    }

    return out.bookmarks.TryAppend(layout->bookmarks.View());
}

// selected(id 순) 노드가 가진 하위 그래프와 그 아래 그래프를 문서 순서(GraphId 순)로 담는다.
Result<void> CopyOwnedGraphs(const GraphDocument& document, const GraphDocumentLayout* layout,
                             Span<const Guid> selected, GraphFragment& out) noexcept {
    // 주인이 있는 그래프를 주인 id 순으로 둔다.
    struct Owned {
        Guid owner;
        usize graph = 0;
    };

    Allocator& allocator = out.nodes.GetAllocator();
    Array<Owned> owned(allocator);
    for (usize index = 0; index < document.graphs.Size(); ++index) {
        const Guid owner = document.graphs[index].ownerNode;
        if (owner.high == 0 && owner.low == 0) {
            continue;
        }

        if (auto added = owned.TryPushBack(Owned{owner, index}); !added) {
            return added;
        }
    }

    algo::Sort(owned.View(), [](const Owned& left, const Owned& right) noexcept {
        const int32 compared = CompareGuid(left.owner, right.owner);
        return compared != 0 ? compared < 0 : left.graph < right.graph;
    });

    // 담을 그래프다. 그 안의 노드가 가진 그래프를 이어서 더한다. 문서가 잘못되어 주인이 순환해도
    // 그래프는 한 번만 담는다.
    Array<usize> included(allocator);
    Array<bool> seen(allocator);
    if (auto resized = seen.TryResize(document.graphs.Size()); !resized) {
        return resized;
    }

    const auto include = [&owned, &included, &seen](const Guid& node) noexcept -> Result<void> {
        usize at = algo::LowerBound(owned.View(), node,
                                    [](const Owned& entry, const Guid& value) noexcept {
                                        return CompareGuid(entry.owner, value) < 0;
                                    });
        for (; at < owned.Size() && owned[at].owner == node; ++at) {
            const usize graph = owned[at].graph;
            if (seen[graph]) {
                continue;
            }

            seen[graph] = true;
            if (auto added = included.TryPushBack(graph); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    for (const Guid& node : selected) {
        if (auto added = include(node); !added) {
            return added;
        }
    }

    for (usize next = 0; next < included.Size(); ++next) {
        for (const GraphNode& node : document.graphs[included[next]].nodes) {
            if (auto added = include(node.id); !added) {
                return added;
            }
        }
    }

    for (usize index = 0; index < seen.Size(); ++index) {
        if (!seen[index]) {
            continue;
        }

        auto entry = out.graphs.TryEmplaceBack(allocator);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const Graph& graph = document.graphs[index];
        if (auto copied =
                CopyOwnedGraph(graph, CopyFindGraphLayout(layout, graph.id), *entry.Value());
            !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CopyGraphFragment(const GraphDocument& document, const GraphDocumentLayout* layout,
                               const NodeTypeRegistry& registry, Guid graph, Span<const Guid> nodes,
                               Span<const Guid> comments, Guid sourceAsset,
                               GraphFragment& out) noexcept {
    out.nodes.Clear();
    out.edges.Clear();
    out.externalEdges.Clear();
    out.comments.Clear();
    out.graphs.Clear();
    const Graph* source = CopyFindGraph(document, graph);
    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    out.domain = document.domain;
    out.sourceAsset = sourceAsset;
    out.sourceGraph = graph;
    const GraphLayout* graphLayout = CopyFindGraphLayout(layout, graph);
    Allocator& allocator = out.nodes.GetAllocator();

    // 고른 id를 NodeId 순으로 모은다(고른 순서와 무관하게 같은 조각 — 새 id 배정이 재현된다).
    Array<Guid> requested(allocator);
    for (const Guid id : nodes) {
        auto inserted = CopyInsertSorted(requested, id);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (!inserted.Value()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<Guid> selected(allocator);
    for (const Guid id : requested) {
        const GraphNode* found = nullptr;
        for (const GraphNode& node : source->nodes) {
            if (node.id == id) {
                found = &node;
                break;
            }
        }

        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 복제할 수 없는 종류는 빼고, 그 노드와의 간선은 바깥 간선이 된다.
        if (const RegisteredNodeType* type = registry.FindNodeType(document.domain, found->type);
            type != nullptr &&
            !HasCapability(type->descriptor.capabilities, NodeCapabilities::CanDuplicate)) {
            continue;
        }

        auto entry = out.nodes.TryEmplaceBack(allocator);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        if (auto cloned = CloneGraphNode(*found, entry.Value()->node); !cloned) {
            return cloned;
        }

        if (auto cloned = CopyNodeLayout(graphLayout, id, entry.Value()->layout); !cloned) {
            return cloned;
        }

        if (auto added = selected.TryPushBack(id); !added) {
            return added;
        }
    }

    for (const GraphEdge& edge : source->edges) {
        const bool from = CopyContains(selected, edge.fromNode);
        const bool to = CopyContains(selected, edge.toNode);
        if (from && to) {
            if (auto added = out.edges.TryPushBack(edge); !added) {
                return added;
            }
        } else if (from || to) {
            if (auto added = out.externalEdges.TryPushBack(edge); !added) {
                return added;
            }
        }
    }

    Array<Guid> commentIds(allocator);
    for (const Guid id : comments) {
        auto inserted = CopyInsertSorted(commentIds, id);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (!inserted.Value()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const Guid id : commentIds) {
        const CommentBox* found = nullptr;
        if (graphLayout != nullptr) {
            for (const CommentBox& comment : graphLayout->comments) {
                if (comment.id == id) {
                    found = &comment;
                    break;
                }
            }
        }

        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        CommentBox comment(allocator);
        if (auto cloned = CloneCommentBox(*found, comment); !cloned) {
            return cloned;
        }

        if (auto added = out.comments.TryPushBack(Move(comment)); !added) {
            return added;
        }
    }

    return CopyOwnedGraphs(document, layout, selected.View(), out);
}

} // namespace rocks::nodegraph
