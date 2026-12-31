#include "AnimationDocumentPrint.h"
#include "AnimationNamedNodeScene.h"

#include <AnimationGraphTools/AnimationStateAlias.h>
#include <Core/Text/StringBuilder.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 별칭이 가리키는 상태를 모으는 것의 시험이다(Docs/Design/AnimationGraph 25.2절).
namespace animation_state_alias_tests {

using namespace animation_graph_tools_test;

struct AliasScene {
    explicit AliasScene(ToolsEnv& environment) noexcept : env(environment), document(environment) {
        fork = document.AddJunction(document.machine.graph, "Fork").node;
    }

    Result<void> Collect(Guid alias, Guid graph, Array<Guid>& out) noexcept {
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        return CollectAliasedAnimationStates(view, env.documentNodes.Catalog(), graph,
                                             document.Node(alias), out);
    }

    // 별칭을 더한 뒤의 문서에서 alias가 가리키는 것이 expected인지다.
    bool Gives(Guid alias, Span<const Guid> expected) noexcept {
        Array<Guid> states(env.Memory());
        if (!Collect(alias, document.machine.graph, states) || states.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(states[index] == expected[index])) {
                return false;
            }
        }

        return true;
    }

    ToolsEnv& env;
    TwoStateDocument document;
    Guid fork;
};

TEST(AnimationStateAlias_GivesItsStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AliasScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid idle = document.idle.node;
    const Guid run = document.run.node;
    const MachineDocument::Owner other = document.AddMachine("Other");
    const Guid away = document.AddState(other.graph, "Away").node;

    // 적힌 차례대로다. 되풀이한 것, 없는 것, 상태가 아닌 것, 다른 상태 기계의 것은 뺀다.
    const Guid named[] = {run, idle, run, Guid{1, 1}, document.go.node, away, scene.fork};
    const Guid alias = document.AddAlias(machine, named);
    const Guid expected[] = {run, idle, scene.fork};
    CHECK(scene.Gives(alias, expected));
    CHECK(scene.Gives(document.AddAlias(machine, {}), {}));

    // 모두 가리키면 적힌 것을 보지 않는다. 별칭은 들지 않는다.
    const Guid all[] = {idle, run, scene.fork};
    CHECK(scene.Gives(document.AddAlias(machine, {&run, 1}, true), all));
}

TEST(AnimationStateAlias_AppendsToTheList) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AliasScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid alias = scene.document.AddAlias(scene.document.machine.graph, {&idle, 1});
    Array<Guid> states(env.Memory());
    REQUIRE(states.TryPushBack(idle));
    REQUIRE(scene.Collect(alias, scene.document.machine.graph, states));
    CHECK(states.Size() == 2 && states[1] == idle);
}

TEST(AnimationStateAlias_Errors) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AliasScene scene(env);
    const Guid machine = scene.document.machine.graph;
    const Guid alias = scene.document.AddAlias(machine, {}, true);
    Array<Guid> states(env.Memory());
    CHECK(scene.Collect(scene.document.idle.node, machine, states).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.Collect(alias, Guid{1, 1}, states).Error() == ErrorCode::InvalidArgument);

    Array<uint8> broken(env.Memory());
    REQUIRE(broken.TryResize(3));
    CHECK(!scene.Collect(scene.document.AddTo(machine, AnimationStateAliasNodeKey, broken), machine,
                         states));
    CHECK(states.IsEmpty());

    test::NFailAllocator failing(env.Memory());
    Array<Guid> none(failing);
    failing.FailOnAttempt(1);
    CHECK(scene.Collect(alias, machine, none).Error() == ErrorCode::OutOfMemory);
}

// 이름순이다. 분기점은 적힌 것만 있다. 모두 가리키는 별칭도 적힌 것을 보인다.
TEST(AnimationStateAlias_ListsChoices) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AliasScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid attack = document.AddState(machine, "Attack").node;
    const Guid fork = scene.fork;
    const Guid named[] = {fork, document.run.node, Guid{1, 1}, document.go.node};
    const Guid alias = document.AddAlias(machine, named, true);
    const Guid empty = document.AddAlias(machine, {});
    const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());

    Array<AnimationAliasChoice> choices(env.Memory());
    REQUIRE(CollectAnimationAliasChoices(view, env.documentNodes.Catalog(), machine,
                                         document.Node(alias), choices));
    REQUIRE(choices.Size() == 4);
    CHECK(choices[0].state == attack && choices[0].name.View() == "Attack" && !choices[0].isChosen);
    CHECK(choices[1].state == fork && choices[1].name.View() == "Fork" && choices[1].isChosen);
    CHECK(choices[2].state == document.idle.node && !choices[2].isChosen);
    CHECK(choices[3].state == document.run.node && choices[3].isChosen);

    // 앞에 있던 것은 그대로 두고 끝에 더한다.
    REQUIRE(CollectAnimationAliasChoices(view, env.documentNodes.Catalog(), machine,
                                         document.Node(empty), choices));
    REQUIRE(choices.Size() == 7);
    CHECK(choices[0].state == attack && choices[4].state == attack);
    CHECK(!choices[4].isChosen && !choices[5].isChosen && !choices[6].isChosen);

    CHECK(CollectAnimationAliasChoices(view, env.documentNodes.Catalog(), machine,
                                       document.Node(attack), choices)
              .Error() == ErrorCode::InvalidArgument);
}

// 다른 속성은 그대로 두고, 없어진 상태의 id는 쓸 때 함께 지운다.
TEST(AnimationStateAlias_ChangesItsStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AliasScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid idle = document.idle.node;
    const Guid run = document.run.node;
    const Guid gone{1, 1};
    const Guid named[] = {gone, run};
    const Guid alias = document.AddAlias(machine, named, true);
    EditScene edit(document);
    REQUIRE(edit.ready);

    const auto stored = [&](Span<const Guid> expected, bool allStates) noexcept {
        const nodegraph::GraphNode& node = document.Node(alias);
        auto reader = OpenAnimationNodeProperties(*env.documentNodes.Catalog().Find(node.type),
                                                  node.properties.bytes.View(), env.Memory());
        Array<Guid> states(env.Memory());
        if (!reader || !reader.Value().ReadGuidArray("states", states) ||
            states.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(states[index] == expected[index])) {
                return false;
            }
        }

        const auto all = reader.Value().ReadBool("allStates", false);
        return all && all.Value() == allStates;
    };
    const auto change = [&](Span<const Guid> states, bool isChosen,
                            nodegraph::GraphCommandList& out) noexcept {
        const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
        return BuildAnimationAliasStates(view, env.documentNodes.Catalog(), machine, alias, states,
                                         isChosen, env.Memory(), out);
    };

    // 이미 그런 것과 없는 상태만 주면 할 일이 없다. 없어진 id도 그대로 둔다.
    nodegraph::GraphCommandList none(env.Memory());
    const Guid same[] = {run, gone, document.go.node};
    CHECK(change(same, true, none) && change({&idle, 1}, false, none) && none.Size() == 0);
    CHECK(stored(named, true));

    nodegraph::GraphCommandList add(env.Memory());
    const Guid more[] = {idle, scene.fork, idle};
    REQUIRE(change(more, true, add) && add.Size() == 1 && RunsBothWays(edit, add));
    const Guid added[] = {run, idle, scene.fork};
    CHECK(stored(added, true));

    nodegraph::GraphCommandList remove(env.Memory());
    REQUIRE(change({&run, 1}, false, remove) && RunsBothWays(edit, remove));
    const Guid left[] = {idle, scene.fork};
    CHECK(stored(left, true));

    nodegraph::GraphCommandList wrong(env.Memory());
    const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
    CHECK(BuildAnimationAliasStates(view, env.documentNodes.Catalog(), machine, idle, {&run, 1},
                                    true, env.Memory(), wrong)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(BuildAnimationAliasStates(view, env.documentNodes.Catalog(), machine, gone, {&run, 1},
                                    true, env.Memory(), wrong)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(wrong.Size() == 0);
}

} // namespace animation_state_alias_tests
