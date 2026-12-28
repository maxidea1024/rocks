#include "NodeGraphNameTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 노드의 이름을 읽고 고치는 공용 함수의 시험이다(Docs/Design/NodeGraph 11.4.21절 GD-V160).
namespace node_graph_name_tests_file {

using namespace rocks;
using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

struct NameBench {
    NameBench() noexcept : names(env), document(env, &AddNamedNodes) {
        ready = names.ready && document.ready;
    }

    GraphReadView View() noexcept {
        return GraphReadView(document.sample.document, env.registry);
    }

    const GraphNode& Node(Guid id) noexcept {
        const GraphReadView view = View();
        return *view.FindNode(*view.FindGraph(SampleMain), id);
    }

    StringView NameOf(Guid id) noexcept {
        return ReadNameRecord(env.allocator, Node(id).properties.bytes.View());
    }

    Result<NodeNameCheck> Build(Guid node, StringView name, GraphCommandList& out) noexcept {
        return BuildGraphNodeRename(View(), SampleMain, node, name, env.allocator, out);
    }

    // 문제가 issue이고 명령이 없는지다.
    bool Refuses(StringView name, NodeNameIssue issue) noexcept {
        GraphCommandList list(env.allocator);
        const auto check = Build(NamedAlpha, name, list);
        return check && check.Value().issue == issue && !check.Value().IsValid() &&
               list.Size() == 0;
    }

    TestEnv env;
    NameEnv names;
    MutatorEnv document;
    bool ready = false;
};

TEST(NodeGraph_ReadNodeName) {
    NameBench bench;
    REQUIRE(bench.ready);
    String name(bench.env.allocator);
    auto read = ReadGraphNodeName(bench.View(), bench.Node(NamedAlpha), bench.env.allocator, name);
    REQUIRE(read);
    CHECK(read.Value() && name.View() == "Alpha");

    // 고칠 이름이 없는 종류와 등록하지 않은 종류다. 앞의 값은 지운다.
    const GraphNode unknown = MakeNode(bench.env, SampleAdd, bench.env.Intern("Test.Unregistered"));
    for (const GraphNode* node : {&bench.Node(NameUserOfAlpha), &bench.Node(SampleAdd), &unknown}) {
        REQUIRE(name.TryAssign("stale"));
        read = ReadGraphNodeName(bench.View(), *node, bench.env.allocator, name);
        REQUIRE(read);
        CHECK(!read.Value() && name.IsEmpty());
    }

    // 도메인이 재정의하지 않으면 이름이 없다.
    bench.env.schema.extension = nullptr;
    read = ReadGraphNodeName(bench.View(), bench.Node(NamedAlpha), bench.env.allocator, name);
    REQUIRE(read);
    CHECK(!read.Value());
}

// 이름과 그 이름을 적은 노드를 실행 취소 하나로 고친다.
TEST(NodeGraph_BuildNodeRename) {
    NameBench bench;
    REQUIRE(bench.ready);
    GraphCommandList list(bench.env.allocator);
    auto check = bench.Build(NamedAlpha, "  Gamma\t", list);
    REQUIRE(check);
    CHECK(check.Value().IsValid() && list.Size() == 2);
    auto patch = bench.document.Run(list);
    REQUIRE(patch);
    CHECK(bench.NameOf(NamedAlpha) == "Gamma" && bench.NameOf(NameUserOfAlpha) == "Gamma");
    CHECK(bench.NameOf(NamedBeta) == "Beta");
    REQUIRE(bench.document.mutator.Undo(TestSource, patch.Value()));
    CHECK(bench.NameOf(NamedAlpha) == "Alpha" && bench.NameOf(NameUserOfAlpha) == "alpha");

    // 같은 이름은 도메인에 묻지 않는다. 대소문자만 바꾸는 것은 고치기다.
    const uint32 builds = bench.names.schema.renameBuilds;
    for (const StringView same : {StringView("Alpha"), StringView(" Alpha ")}) {
        GraphCommandList none(bench.env.allocator);
        check = bench.Build(NamedAlpha, same, none);
        REQUIRE(check);
        CHECK(check.Value().IsValid() && none.Size() == 0);
    }

    CHECK(bench.names.schema.renameBuilds == builds);
    GraphCommandList cased(bench.env.allocator);
    check = bench.Build(NamedAlpha, "ALPHA", cased);
    REQUIRE(check);
    CHECK(check.Value().IsValid() && cased.Size() == 2);
}

TEST(NodeGraph_BuildNodeRenameIssues) {
    NameBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Refuses("", NodeNameIssue::Empty));
    CHECK(bench.Refuses(" \t", NodeNameIssue::Empty));
    CHECK(bench.Refuses("beta", NodeNameIssue::Taken));
    CHECK(bench.Refuses("Reserved", NodeNameIssue::Reserved));
    CHECK(bench.Refuses("A/B", NodeNameIssue::InvalidCharacter));
    CHECK(bench.Refuses("12345678901234567", NodeNameIssue::TooLong));

    GraphCommandList list(bench.env.allocator);
    CHECK(bench.Build(NameUserOfAlpha, "Gamma", list).Error() == ErrorCode::Unsupported);
    CHECK(bench.Build(Id(9999), "Gamma", list).Error() == ErrorCode::NotFound);
    CHECK(
        BuildGraphNodeRename(bench.View(), Id(9999), NamedAlpha, "Gamma", bench.env.allocator, list)
            .Error() == ErrorCode::NotFound);
    CHECK(list.Size() == 0);
}

} // namespace node_graph_name_tests_file
