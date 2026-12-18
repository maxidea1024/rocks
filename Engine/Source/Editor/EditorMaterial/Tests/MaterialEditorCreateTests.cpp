#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorCreate.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 새 머티리얼 그래프 시험이다(Docs/Design/MaterialEditor 5.8절 ME1d 세부 4·7 — MED13): 빈 문서에
// 도메인 Material의 Main 그래프 하나와 결과 노드 하나(자리 (0, 0))를 두고 그 문서가 불변식을
// 지킨다. 빈 문서가 아니면 InvalidArgument이고 손대지 않는다. 머티리얼 schema가 없는 등록부면
// NotReady다.
namespace material_editor_create_tests_file {

using namespace rocks;
using editor::FillNewMaterialGraph;

struct CreateBench {
    // catalog가 생성 때 이름을 intern하므로 pool을 먼저 초기화한다(멤버 선언 순서).
    CreateBench() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          catalog(allocator, names) {
    }

    bool Ready() noexcept {
        return namesReady && catalog.Initialize();
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    MaterialCookCatalog catalog;
};

TEST(MaterialEditor_NewMaterialGraph) {
    CreateBench bench;
    REQUIRE(bench.Ready());
    const nodegraph::NodeTypeRegistry& registry = bench.catalog.Registry();

    nodegraph::GraphDocument document(bench.allocator);
    nodegraph::GraphDocumentLayout layout(bench.allocator);
    REQUIRE(FillNewMaterialGraph(registry, document, layout));
    auto domain = bench.names.TryIntern(material::MaterialDomainName);
    auto output = bench.names.TryIntern("Material.Output");
    REQUIRE(domain && output);
    CHECK(document.domain == domain.Value());
    CHECK(document.mainGraph != Guid{});
    REQUIRE(document.graphs.Size() == 1);
    const nodegraph::Graph& graph = document.graphs[0];
    CHECK(graph.id == document.mainGraph);
    CHECK(graph.role == nodegraph::GraphRole::Main);
    REQUIRE(graph.nodes.Size() == 1);
    CHECK(graph.nodes[0].type == output.Value());
    CHECK(graph.nodes[0].id != Guid{});
    CHECK(graph.edges.IsEmpty());
    REQUIRE(layout.graphs.Size() == 1);
    CHECK(layout.graphs[0].graph == document.mainGraph);
    REQUIRE(layout.graphs[0].nodes.Size() == 1);
    CHECK(layout.graphs[0].nodes[0].node == graph.nodes[0].id);
    CHECK(layout.graphs[0].nodes[0].position.x == 0.0f);
    CHECK(layout.graphs[0].nodes[0].position.y == 0.0f);

    // 만든 문서는 불변식을 지킨다(편집기 그래프 세션이 같은 검사로 연다).
    {
        nodegraph::SeededGraphIdSource ids(1, Guid{1, 1});
        nodegraph::GraphMutator mutator(document, layout, registry, ids);
        CHECK(mutator.Initialize());
    }

    // 빈 문서가 아니면 덮어쓰지 않는다.
    const Guid mainGraph = document.mainGraph;
    const Guid resultNode = document.graphs[0].nodes[0].id;
    CHECK(FillNewMaterialGraph(registry, document, layout).Error() == ErrorCode::InvalidArgument);
    CHECK(document.mainGraph == mainGraph);
    REQUIRE(document.graphs.Size() == 1);
    REQUIRE(document.graphs[0].nodes.Size() == 1);
    CHECK(document.graphs[0].nodes[0].id == resultNode);
    CHECK(layout.graphs.Size() == 1);

    // 배치만 남은 문서도 빈 문서가 아니다.
    nodegraph::GraphDocument bare(bench.allocator);
    nodegraph::GraphDocumentLayout stale(bench.allocator);
    nodegraph::GraphLayout stray(bench.allocator);
    stray.graph = Guid{1, 2};
    REQUIRE(stale.graphs.TryPushBack(Move(stray)));
    CHECK(FillNewMaterialGraph(registry, bare, stale).Error() == ErrorCode::InvalidArgument);
    CHECK(bare.graphs.IsEmpty() && bare.mainGraph == Guid{});
    CHECK(stale.graphs.Size() == 1);

    // 머티리얼 schema가 없는 등록부면 NotReady이고 문서는 비어 있다.
    nodegraph::NodeTypeRegistry empty(bench.allocator, bench.names);
    REQUIRE(empty.Initialize());
    nodegraph::GraphDocument unbuilt(bench.allocator);
    nodegraph::GraphDocumentLayout unplaced(bench.allocator);
    CHECK(FillNewMaterialGraph(empty, unbuilt, unplaced).Error() == ErrorCode::NotReady);
    CHECK(unbuilt.graphs.IsEmpty() && unbuilt.mainGraph == Guid{} && unplaced.graphs.IsEmpty());

    // 두 번 만들면 주 그래프 id가 다르다(무작위 발급기 — 편집기).
    nodegraph::GraphDocument second(bench.allocator);
    nodegraph::GraphDocumentLayout secondLayout(bench.allocator);
    REQUIRE(FillNewMaterialGraph(registry, second, secondLayout));
    CHECK(second.mainGraph != document.mainGraph);
}

} // namespace material_editor_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
