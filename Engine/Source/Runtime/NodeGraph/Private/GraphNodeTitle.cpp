#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::nodegraph {

Result<void> KeepFirstGraphTitleLine(Allocator& allocator, GraphNodeTitle& title) noexcept {
    const StringView text = title.name.View();
    usize end = 0;
    while (end < text.ByteCount() && text.Data()[end] != '\n') {
        ++end;
    }

    if (end == text.ByteCount()) {
        return Result<void>::Success();
    }

    const usize next = end + 1;
    if (end > 0 && text.Data()[end - 1] == '\r') {
        --end;
    }

    String first(allocator);
    if (auto copied = first.TryAssign(text.SliceBytes(0, end)); !copied) {
        return copied;
    }

    String rest(allocator);
    if (auto copied = rest.TryAssign(text.SliceBytes(next, text.ByteCount() - next)); !copied) {
        return copied;
    }

    if (!title.details.IsEmpty()) {
        if (auto added = rest.TryAppend("\n"); !added) {
            return added;
        }

        if (auto added = rest.TryAppend(title.details.View()); !added) {
            return added;
        }
    }

    if (auto copied = title.name.TryAssign(first.View()); !copied) {
        return copied;
    }

    return title.details.TryAssign(rest.View());
}

Result<void> ReadGraphNodeTitle(const GraphReadView& view, const GraphNode& node,
                                Allocator& allocator, GraphNodeTitle& out) noexcept {
    out.Clear();
    const NodeTypeRegistry& registry = view.Registry();
    const Name domain = view.Document().domain;
    if (registry.FindNodeType(domain, node.type) != nullptr) {
        const GraphSchema* schema = registry.FindSchema(domain);
        if (schema != nullptr) {
            if (auto described = schema->DescribeNodeTitle(view, node, allocator, out);
                !described) {
                return described;
            }

            if (auto kept = KeepFirstGraphTitleLine(allocator, out); !kept) {
                return kept;
            }
        }

        if (!out.name.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    return ReadGraphNodeTypeName(view, node, out.name);
}

Result<void> ReadGraphNodeTypeName(const GraphReadView& view, const GraphNode& node,
                                   String& out) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    if (const RegisteredNodeType* registered =
            registry.FindNodeType(view.Document().domain, node.type)) {
        if (!registered->descriptor.menu.displayName.IsEmpty()) {
            return out.TryAssign(registered->descriptor.menu.displayName);
        }
    }

    auto type = registry.Names().Acquire(node.type);
    return type ? out.TryAssign(type.Value().View()) : Result<void>::Failure(type.Error());
}

} // namespace rocks::nodegraph
