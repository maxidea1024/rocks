#include "../../../Runtime/NodeGraph/Tests/NodeGraphMachineTestSupport.h"

#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <NodeGraph/GraphOwnership.h>
#include <TestSupport/Test.h>

// 새 그래프 문서 채우기의 시험이다(Docs/Design/NodeGraph 10.2절): 기본 노드가 갖는 하위 그래프.
using namespace rocks;
namespace new_graph_document_tests {

using namespace rocks::nodegraph_test;

// 기본 노드가 하위 그래프를 가지면 그 그래프와 기본 노드도 함께 만든다. 실패하면 문서가 빈다.
TEST(NewGraphDocument_OwnedGraphs) {
    TestEnv env;
    MachineEnv machine(env);
    REQUIRE(machine.ready);
    NodeTypeDescriptor owner;
    owner.type = env.Intern("Test.Owner");
    owner.ownedGraphs = StateOwnedGraphs;
    REQUIRE(env.Register(owner));
    machine.schema.defaultInMain = owner.type;

    GraphDocument document(env.allocator);
    GraphDocumentLayout layout(env.allocator);
    REQUIRE(editor::FillNewGraphDocument(env.registry, "Test",
                                         editor::NewGraphContent::DefaultNodes, document, layout));
    REQUIRE(document.graphs.Size() == 2);
    const Graph* main = GraphById(document, document.mainGraph);
    REQUIRE(main != nullptr && main->nodes.Size() == 1);
    const Graph* state = FindOwnedGraph(document, main->nodes[0].id, StateRole);
    REQUIRE(state != nullptr && state->nodes.Size() == 1);
    CHECK(state->nodes[0].type == machine.schema.output);
    GraphViolationList violations(env.allocator);
    CHECK(Validate(env, document, &layout, violations));

    machine.schema.defaultInMain = machine.schema.nested;
    GraphDocument refused(env.allocator);
    GraphDocumentLayout refusedLayout(env.allocator);
    auto filled = editor::FillNewGraphDocument(
        env.registry, "Test", editor::NewGraphContent::DefaultNodes, refused, refusedLayout);
    REQUIRE(!filled);
    CHECK(filled.Error() == ErrorCode::Unsupported);
    CHECK(refused.graphs.IsEmpty() && refusedLayout.graphs.IsEmpty());
}

} // namespace new_graph_document_tests
