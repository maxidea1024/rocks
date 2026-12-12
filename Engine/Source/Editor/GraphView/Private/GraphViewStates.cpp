#include <GraphView/GraphViewStates.h>

namespace rocks::editor {

namespace {

bool HasGraph(const nodegraph::GraphDocument& document, Guid graph) noexcept {
    for (const nodegraph::Graph& candidate : document.graphs) {
        if (candidate.id == graph) {
            return true;
        }
    }

    return false;
}

} // namespace

GraphViewStates::GraphViewStates(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> GraphViewStates::Store(Guid graph, const GraphViewTransform& view) noexcept {
    auto entry = FindOrAdd(graph);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    entry.Value()->view = view;
    entry.Value()->hasView = true;
    return Result<void>::Success();
}

Optional<GraphViewTransform> GraphViewStates::Find(Guid graph) const noexcept {
    const Entry* entry = FindEntry(graph);
    if (entry == nullptr || !entry->hasView) {
        return {};
    }

    return entry->view;
}

Result<void> GraphViewStates::SetParent(Guid graph, Guid parent) noexcept {
    auto entry = FindOrAdd(graph);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    entry.Value()->parent = parent;
    return Result<void>::Success();
}

Guid GraphViewStates::Resolve(const nodegraph::GraphDocument& document,
                              Guid current) const noexcept {
    // 부모 고리가 있어도 끝나게 표 크기만큼만 올라간다.
    Guid graph = current;
    for (usize step = 0; step <= entries_.Size(); ++step) {
        if (!(graph == Guid{}) && HasGraph(document, graph)) {
            return graph;
        }

        const Entry* entry = FindEntry(graph);
        if (entry == nullptr) {
            break;
        }

        graph = entry->parent;
    }

    return HasGraph(document, document.mainGraph) ? document.mainGraph : Guid{};
}

void GraphViewStates::Remove(Guid graph) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].graph == graph) {
            (void)entries_.TryRemoveAt(index, 1);
            return;
        }
    }
}

void GraphViewStates::Clear() noexcept {
    entries_.Clear();
}

GraphViewStates::Entry* GraphViewStates::FindEntry(Guid graph) noexcept {
    for (Entry& entry : entries_) {
        if (entry.graph == graph) {
            return &entry;
        }
    }

    return nullptr;
}

const GraphViewStates::Entry* GraphViewStates::FindEntry(Guid graph) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.graph == graph) {
            return &entry;
        }
    }

    return nullptr;
}

Result<GraphViewStates::Entry*> GraphViewStates::FindOrAdd(Guid graph) noexcept {
    if (Entry* entry = FindEntry(graph); entry != nullptr) {
        return Result<Entry*>::Success(entry);
    }

    Entry entry;
    entry.graph = graph;
    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return Result<Entry*>::Failure(pushed.Error());
    }

    return Result<Entry*>::Success(&entries_[entries_.Size() - 1]);
}

} // namespace rocks::editor
