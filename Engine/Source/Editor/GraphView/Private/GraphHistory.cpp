#include <GraphView/GraphHistory.h>

#include <NodeGraph/GraphDocument.h>

// 지나온 그래프의 목록이다(Docs/Design/NodeGraph 11.4.20절 GD-V154).
namespace rocks::editor {

namespace {

bool IsGraphInDocument(const nodegraph::GraphDocument& document, Guid graph) noexcept {
    for (const nodegraph::Graph& candidate : document.graphs) {
        if (candidate.id == graph) {
            return true;
        }
    }

    return false;
}

} // namespace

GraphHistory::GraphHistory(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> GraphHistory::Open(Guid graph) noexcept {
    if (const GraphHistoryEntry* current = Current();
        current != nullptr && current->graph == graph) {
        return Result<void>::Success();
    }

    if (auto reserved = entries_.TryEnsureCapacity(entries_.Size() + 1); !reserved) {
        return reserved;
    }

    if (!entries_.IsEmpty() && current_ + 1 < entries_.Size()) {
        (void)entries_.TryRemoveAt(current_ + 1, entries_.Size() - current_ - 1);
    }

    if (entries_.Size() >= MaxGraphHistoryEntries) {
        (void)entries_.TryRemoveAt(0, 1);
    }

    (void)entries_.TryPushBack({.graph = graph, .view = {}});
    current_ = entries_.Size() - 1;
    return Result<void>::Success();
}

void GraphHistory::StoreView(Guid graph, const GraphViewTransform& view) noexcept {
    if (current_ < entries_.Size() && entries_[current_].graph == graph) {
        entries_[current_].view = view;
    }
}

Result<void> GraphHistory::ReplaceCurrent(Guid graph) noexcept {
    if (entries_.IsEmpty()) {
        return Open(graph);
    }

    entries_[current_] = {.graph = graph, .view = {}};
    return Result<void>::Success();
}

Optional<usize> GraphHistory::Next(const nodegraph::GraphDocument& document,
                                   GraphHistoryDirection direction, usize from,
                                   Guid graph) const noexcept {
    usize at = from;
    for (;;) {
        if (direction == GraphHistoryDirection::Back) {
            if (at == 0) {
                return {};
            }

            --at;
        } else {
            ++at;
            if (at >= entries_.Size()) {
                return {};
            }
        }

        if (!(entries_[at].graph == graph) && IsGraphInDocument(document, entries_[at].graph)) {
            return at;
        }
    }
}

Optional<usize> GraphHistory::Find(const nodegraph::GraphDocument& document,
                                   GraphHistoryDirection direction) const noexcept {
    const GraphHistoryEntry* current = Current();
    return current != nullptr ? Next(document, direction, current_, current->graph)
                              : Optional<usize>();
}

Result<void> GraphHistory::Collect(const nodegraph::GraphDocument& document,
                                   GraphHistoryDirection direction,
                                   Array<usize>& out) const noexcept {
    out.Clear();
    Optional<usize> at = Find(document, direction);
    while (at) {
        if (auto pushed = out.TryPushBack(*at); !pushed) {
            return pushed;
        }

        at = Next(document, direction, *at, entries_[*at].graph);
    }

    return Result<void>::Success();
}

bool GraphHistory::MoveTo(usize at) noexcept {
    if (at >= entries_.Size()) {
        return false;
    }

    current_ = at;
    return true;
}

void GraphHistory::Clear() noexcept {
    entries_.Clear();
    current_ = 0;
}

const GraphHistoryEntry* GraphHistory::Current() const noexcept {
    return current_ < entries_.Size() ? &entries_[current_] : nullptr;
}

Span<const GraphHistoryEntry> GraphHistory::Entries() const noexcept {
    return entries_.View();
}

} // namespace rocks::editor
