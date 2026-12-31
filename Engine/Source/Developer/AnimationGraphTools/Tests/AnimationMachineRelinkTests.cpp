#include "AnimationGraphEditTestScene.h"
#include "AnimationMachineDocumentScene.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraphTools/GraphRelink.h>

// 상태 기계의 화살표를 옮기는 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V173).
namespace animation_machine_relink_tests {

using namespace animation_graph_tools_test;
using nodegraph::GraphRelinkIssue;

// Idle에서 Run으로 가는 전이가 둘이고, Run에서 Fall로 가는 전이가 하나다.
struct RelinkScene {
    explicit RelinkScene(ToolsEnv& environment) noexcept : env(environment), document(env) {
        const Guid machine = document.machine.graph;
        second = document.Go(machine, document.idle.node, document.run.node).node;
        fall = document.AddState(machine, "Fall").node;
        onward = document.Go(machine, document.run.node, fall).node;
        junction = document.AddJunction(machine, "Fork").node;
        alias = document.AddAlias(machine, {}, true);
        auto made = SharedPtr<EditScene>::TryMake(env.Memory(), document);
        if (made) {
            edit = made.Value();
            ready = edit->ready;
        }
    }

    nodegraph::GraphRelink Move(Span<const Guid> links, Guid node, bool movesTarget) noexcept {
        nodegraph::GraphRelink relink;
        relink.graph = document.machine.graph;
        relink.links = links;
        relink.movesTarget = movesTarget;
        relink.newEnd = nodegraph::PinRef{node, env.N(movesTarget ? "In" : "Out")};
        return relink;
    }

    // 입구의 화살표다.
    nodegraph::GraphRelink MoveEntry(Guid node, bool movesTarget) noexcept {
        nodegraph::GraphRelink relink = Move({}, node, movesTarget);
        relink.edge.fromNode = document.machine.result;
        relink.edge.fromPin = env.N("Out");
        relink.edge.toNode = document.idle.node;
        relink.edge.toPin = env.N("In");
        return relink;
    }

    nodegraph::GraphRelinkCheck Check(const nodegraph::GraphRelink& relink) noexcept {
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        auto check = nodegraph::CheckGraphRelink(view, relink, env.Memory());
        CHECK(check);
        return check ? check.Value() : nodegraph::GraphRelinkCheck{};
    }

    // 옮기고, 화살표마다 Connect 하나였는지 본다.
    Result<nodegraph::GraphPatch> Run(const nodegraph::GraphRelink& relink) noexcept {
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        nodegraph::GraphCommandList list(env.Memory());
        CHECK(nodegraph::AppendGraphRelink(view, relink, env.Memory(), list));
        CHECK(list.Size() == (relink.links.IsEmpty() ? 1 : relink.links.Size()));
        return edit->mutator.Execute(TestSource, edit->mutator.Revision(), list);
    }

    bool Links(Guid from, Guid to) noexcept {
        for (const nodegraph::GraphEdge& edge : document.Find(document.machine.graph).edges) {
            if (edge.fromNode == from && edge.toNode == to) {
                return true;
            }
        }

        return false;
    }

    ToolsEnv& env;
    TwoStateDocument document;
    SharedPtr<EditScene> edit;
    Guid second;
    Guid fall;
    Guid onward;
    Guid junction;
    Guid alias;
    bool ready = false;
};

TEST(AnimationMachineRelink_MovesOneOrAll) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RelinkScene scene(env);
    REQUIRE(scene.ready);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid go = scene.document.go.node;

    // 하나만 옮기면 나머지는 남는다. 조건 그래프는 그대로다.
    auto one = scene.Run(scene.Move({&go, 1}, scene.fall, true));
    REQUIRE(one);
    CHECK(scene.Links(go, scene.fall) && !scene.Links(go, run) && scene.Links(scene.second, run));
    CHECK(scene.Links(idle, go));
    const nodegraph::Graph* condition = nodegraph::FindOwnedGraph(
        scene.document.document, go, static_cast<uint32>(AnimationGraphRole::Condition));
    CHECK(condition != nullptr && condition->id == scene.document.go.graph);
    REQUIRE(scene.edit->mutator.Undo(TestSource, one.Value()));
    CHECK(scene.Links(go, run) && !scene.Links(go, scene.fall));

    // 둘을 함께 옮긴다. 상태에는 여럿이 들어오고 여럿이 나간다.
    const Guid both[] = {go, scene.second};
    auto heads = scene.Run(scene.Move(both, scene.fall, true));
    REQUIRE(heads);
    CHECK(scene.Links(go, scene.fall) && scene.Links(scene.second, scene.fall));
    CHECK(scene.Links(scene.onward, scene.fall));
    auto tails = scene.Run(scene.Move(both, scene.alias, false));
    REQUIRE(tails);
    CHECK(scene.Links(scene.alias, go) && scene.Links(scene.alias, scene.second));
    CHECK(!scene.Links(idle, go) && !scene.Links(idle, scene.second));
    REQUIRE(scene.edit->mutator.Undo(TestSource, tails.Value()));
    REQUIRE(scene.edit->mutator.Undo(TestSource, heads.Value()));
    CHECK(scene.Links(idle, go) && scene.Links(go, run) && scene.Links(scene.second, run));
}

TEST(AnimationMachineRelink_FollowsTheConnectionRules) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RelinkScene scene(env);
    REQUIRE(scene.ready);
    const Guid idle = scene.document.idle.node;
    const Guid go = scene.document.go.node;
    const Span<const Guid> link{&go, 1};
    CHECK(scene.Check(scene.Move(link, scene.junction, true)).Allowed());
    CHECK(scene.Check(scene.Move(link, scene.junction, false)).Allowed());

    // 도착을 출발로 옮기면 자기 자신으로 가는 전이가 된다. 별칭으로 만드는 것이다.
    const auto self = scene.Check(scene.Move(link, idle, true));
    CHECK(self.issue == GraphRelinkIssue::Denied && self.connection.sameNode);
    CHECK(Denies(self.connection, Code::StateToItself));
    // 별칭도 도착이 될 수 있다. 상태 하나를 가리키는지는 컴파일이 본다.
    CHECK(scene.Check(scene.Move(link, scene.alias, true)).Allowed());
    // 다른 전이의 핀에는 이을 수 없다.
    nodegraph::GraphRelink chained = scene.Move(link, scene.onward, true);
    chained.newEnd.pin = env.N("From");
    CHECK(scene.Check(chained).issue == GraphRelinkIssue::Denied);
}

// 입구의 화살표에는 전이가 없다. 머리는 옮길 수 있고, 꼬리를 상태로 옮기면 전이가 되므로 옮길 수
// 없다.
TEST(AnimationMachineRelink_Entry) {
    ToolsEnv env;
    REQUIRE(env.ready);
    RelinkScene scene(env);
    REQUIRE(scene.ready);
    const Guid entry = scene.document.machine.result;
    const Guid idle = scene.document.idle.node;
    CHECK(scene.Check(scene.MoveEntry(scene.document.run.node, false)).issue ==
          GraphRelinkIssue::Denied);
    CHECK(scene.Check(scene.MoveEntry(idle, true)).issue == GraphRelinkIssue::SameEnd);
    auto patch = scene.Run(scene.MoveEntry(scene.fall, true));
    REQUIRE(patch);
    CHECK(scene.Links(entry, scene.fall) && !scene.Links(entry, idle));
    REQUIRE(scene.edit->mutator.Undo(TestSource, patch.Value()));
    CHECK(scene.Links(entry, idle));
}

} // namespace animation_machine_relink_tests
