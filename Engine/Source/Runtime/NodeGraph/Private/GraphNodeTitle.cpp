#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::nodegraph {

Result<void> ReadGraphNodeTitle(const NodeTypeRegistry& registry, Name domain,
                                const GraphNode& node, Allocator& allocator, String& out) noexcept {
    out.Clear();
    if (const RegisteredNodeType* registered = registry.FindNodeType(domain, node.type)) {
        const GraphSchema* schema = registry.FindSchema(domain);
        if (schema != nullptr) {
            if (auto described = schema->DescribeNodeTitle(node, allocator, out); !described) {
                return described;
            }
        }

        if (!out.IsEmpty()) {
            return Result<void>::Success();
        }

        if (!registered->descriptor.menu.displayName.IsEmpty()) {
            return out.TryAssign(registered->descriptor.menu.displayName);
        }
    }

    auto type = registry.Names().Acquire(node.type);
    return type ? out.TryAssign(type.Value().View()) : Result<void>::Failure(type.Error());
}

} // namespace rocks::nodegraph
