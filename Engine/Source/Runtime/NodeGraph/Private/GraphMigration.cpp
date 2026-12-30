#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMigration.h>

namespace rocks::nodegraph {
namespace graph_migration {

// 문서의 모양만 담은 배치를 만든다. 노드를 옮기는 함수가 문서와 짝이 맞는 배치를 받기 때문이다.
Result<void> MakePlainLayout(const GraphDocument& document, GraphDocumentLayout& out) noexcept {
    Allocator& allocator = out.graphs.GetAllocator();
    for (const Graph& graph : document.graphs) {
        GraphLayout placed(allocator);
        placed.graph = graph.id;
        for (const GraphNode& node : graph.nodes) {
            NodeLayout entry(allocator);
            entry.node = node.id;
            if (auto pushed = placed.nodes.TryPushBack(Move(entry)); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.graphs.TryPushBack(Move(placed)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool HasOldNodes(const GraphDocument& document, const NodeTypeRegistry& registry) noexcept {
    for (const Graph& graph : document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            const RegisteredNodeType* type = registry.FindNodeType(document.domain, node.type);
            if (type != nullptr && node.typeSchemaVersion < type->descriptor.schemaVersion) {
                return true;
            }
        }
    }

    return false;
}

} // namespace graph_migration

Result<const GraphDocument*> MigratedGraphDocument(const GraphDocument& document,
                                                   const NodeTypeRegistry& registry,
                                                   GraphDocument& out) noexcept {
    using namespace graph_migration;
    using Migrated = Result<const GraphDocument*>;
    if (!HasOldNodes(document, registry)) {
        return Migrated::Success(&document);
    }

    if (auto cloned = CloneGraphDocument(document, out); !cloned) {
        return Migrated::Failure(cloned.Error());
    }

    Allocator& allocator = out.graphs.GetAllocator();
    GraphDocumentLayout layout(allocator);
    if (auto made = MakePlainLayout(out, layout); !made) {
        return Migrated::Failure(made.Error());
    }

    GraphMigrationReport report(allocator);
    auto moved = MigrateGraphDocument(out, layout, registry, report);
    if (!moved && moved.Error() != ErrorCode::InvalidArgument) {
        return Migrated::Failure(moved.Error());
    }

    return Migrated::Success(moved ? &out : &document);
}

} // namespace rocks::nodegraph
