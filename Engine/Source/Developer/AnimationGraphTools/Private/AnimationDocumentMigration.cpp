#include "AnimationDocumentMigration.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMigration.h>

namespace rocks {
namespace animation_document_migration {

// 문서의 모양만 담은 배치를 만든다. 노드를 옮기는 함수가 문서와 짝이 맞는 배치를 받기 때문이다.
// 저장된 배치는 컴파일과 상관없으므로 읽지 않는다. 거기에 흠이 있어도 문서는 옮길 수 있다.
Result<void> MakePlainLayout(const nodegraph::GraphDocument& document,
                             nodegraph::GraphDocumentLayout& out) noexcept {
    Allocator& allocator = out.graphs.GetAllocator();
    for (const nodegraph::Graph& graph : document.graphs) {
        nodegraph::GraphLayout placed(allocator);
        placed.graph = graph.id;
        for (const nodegraph::GraphNode& node : graph.nodes) {
            nodegraph::NodeLayout entry(allocator);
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

bool NeedsMigration(const nodegraph::GraphDocument& document,
                    const AnimationGraphCatalog& catalog) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            if (type != nullptr && node.typeSchemaVersion < type->version) {
                return true;
            }
        }
    }

    return false;
}

} // namespace animation_document_migration

Result<const nodegraph::GraphDocument*>
MigrateAnimationDocument(const nodegraph::GraphDocument& document,
                         const AnimationDocumentNodeRegistry& nodes,
                         nodegraph::GraphDocument& out) noexcept {
    using namespace animation_document_migration;
    using Migrated = Result<const nodegraph::GraphDocument*>;
    if (!NeedsMigration(document, nodes.Catalog())) {
        return Migrated::Success(&document);
    }

    if (auto cloned = nodegraph::CloneGraphDocument(document, out); !cloned) {
        return Migrated::Failure(cloned.Error());
    }

    Allocator& allocator = out.graphs.GetAllocator();
    nodegraph::GraphDocumentLayout layout(allocator);
    if (auto made = MakePlainLayout(out, layout); !made) {
        return Migrated::Failure(made.Error());
    }

    // 옮기지 못한 노드는 옛 버전 그대로 남고, 결과가 쓰면 컴파일이 진단한다. 문서의 불변식을
    // 어겼으면 원래 문서를 컴파일해 위반을 알린다.
    nodegraph::GraphMigrationReport report(allocator);
    auto moved = nodegraph::MigrateGraphDocument(out, layout, nodes.Registry(), report);
    if (!moved && moved.Error() != ErrorCode::InvalidArgument) {
        return Migrated::Failure(moved.Error());
    }

    return Migrated::Success(moved ? &out : &document);
}

} // namespace rocks
