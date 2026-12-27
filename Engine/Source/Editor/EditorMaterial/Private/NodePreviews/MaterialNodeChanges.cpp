#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeChanges.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

namespace {

void HashNodeWords(ContentHasher& hasher, Span<const uint64> words) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                                    words.Size() * sizeof(uint64)));
}

ContentHash HashNodeContent(const nodegraph::GraphNode& node) noexcept {
    ContentHasher hasher;
    const uint64 head[] = {Hash<Name>()(node.type), static_cast<uint64>(node.enableState),
                           node.properties.bytes.Size()};
    HashNodeWords(hasher, head);
    hasher.Update(node.properties.bytes.View());
    for (const nodegraph::PinValueEntry& value : node.inputDefaults) {
        const uint64 pin[] = {Hash<Name>()(value.pin), value.value.bytes.Size()};
        HashNodeWords(hasher, pin);
        hasher.Update(value.value.bytes.View());
    }

    return hasher.Finish();
}

uint64 HashNodeLink(const nodegraph::GraphEdge& edge) noexcept {
    return HashCombine(HashCombine(Hash<Guid>()(edge.fromNode), Hash<Name>()(edge.fromPin)),
                       Hash<Name>()(edge.toPin));
}

// 바뀐 노드를 겹치지 않게 모은다.
class StaleNodes final {
public:
    StaleNodes(Allocator& allocator, Array<Guid>& nodes) noexcept
        : known_(allocator), nodes_(nodes) {
    }

    Result<void> Add(Guid node) noexcept {
        if (known_.Contains(node)) {
            return Result<void>::Success();
        }

        Guid key = node;
        if (auto kept = known_.Add(Move(key)); !kept) {
            return Result<void>::Failure(kept.Error());
        }

        return nodes_.TryPushBack(node);
    }

private:
    HashSet<Guid> known_;
    Array<Guid>& nodes_;
};

} // namespace

Result<bool> MaterialNodeChanges::Note(const nodegraph::GraphDocument& document,
                                       Array<Guid>& stale) noexcept {
    Marks next(stale.GetAllocator());
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (auto added = next.InsertOrAssign(node.id, Mark{.content = HashNodeContent(node)});
                !added) {
                seen_.Clear();
                return Result<bool>::Failure(added.Error());
            }
        }

        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (Mark* mark = next.Find(edge.toNode)) {
                mark->links += HashNodeLink(edge);
            }
        }
    }

    auto changed = Compare(document, next, stale);
    if (!changed) {
        seen_.Clear();
        return changed;
    }

    seen_ = Move(next);
    return changed;
}

Result<bool> MaterialNodeChanges::Compare(const nodegraph::GraphDocument& document,
                                          const Marks& next, Array<Guid>& stale) const noexcept {
    StaleNodes found(stale.GetAllocator(), stale);
    for (const nodegraph::Graph& graph : document.graphs) {
        // 속성이 바뀐 노드가 앞에 모이고, 그 뒤로 이어진 노드가 붙는다.
        const usize first = stale.Size();
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const Mark* before = seen_.Find(node.id);
            if (before != nullptr && !(before->content == next.Find(node.id)->content)) {
                if (auto added = found.Add(node.id); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        for (usize index = first; index < stale.Size(); ++index) {
            const Guid source = stale[index];
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                if (!(edge.fromNode == source)) {
                    continue;
                }

                if (auto added = found.Add(edge.toNode); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            const Mark* before = seen_.Find(node.id);
            if (before != nullptr && before->links == next.Find(node.id)->links) {
                continue;
            }

            if (auto added = found.Add(node.id); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    // 이은 것이 없는 노드를 지우면 다른 노드의 표지는 그대로다.
    return Result<bool>::Success(!stale.IsEmpty() || next.Count() != seen_.Count());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
