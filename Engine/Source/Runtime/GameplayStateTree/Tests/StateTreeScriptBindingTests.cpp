#include "StateTreeScriptTestSupport.h"

// Sparks 클래스인 문맥 Actor의 필드를 읽는 binding 시험이다(Docs/Design/StateTree 13.2절, SR7a).
namespace rocks::test {

namespace state_tree_script_binding_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using state_tree_fixture::TestTaskInstanceData;

constexpr StringView ProgramText = R"(class Hero : Actor {
    var Health: int32 = 30;
}
)";

constexpr StringView ChangedText = R"(class Hero : Actor {
    var Health: string = "fine";
}
)";

constexpr StringView Names[] = {"Hero", "Hero.Health"};
constexpr ScriptProgram Program{ProgramText, Names};

} // namespace

// 실행 중에 바뀐 값을 읽는다. 다시 적용한 스크립트에서 필드의 형식이 바뀌면 복사를 건너뛰고
// Warning을 남긴다.
TEST(StateTreeObjectBinding_ReadsScriptFields) {
    Logs logs;
    ActorTree tree(GeneratedType<StateTreeComponentSchema>::Id());
    REQUIRE(tree.ready);
    RegisteredScripts registered(tree, Program);
    REQUIRE(registered.ready);
    tree.Schema().contextActorClass = ClassRef<Actor>(Program.ClassId("Hero"));
    const ObjectHandle probe = tree.Task(tree.root, "Reader");
    REQUIRE(!probe.IsNull());
    const Guid reader = tree.Get<ProbeTask>(probe)->id;
    REQUIRE(state_tree_parameter_test::Link(
        tree, tree.Schema().ContextDataDescs()[0].id,
        state_tree_binding_test::Segment(Program.IdOf("Hero.Health")), reader,
        state_tree_parameter_test::ProbeField(tree, "value")));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);

    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    auto hero = scene.world->SpawnActor(Program.ClassId("Hero"));
    REQUIRE(hero);
    scene.owner = hero.Value();
    ScriptRun run(templ, scene);
    StateTreeActorContext actor(run.access, {});
    REQUIRE(actor.Apply(run.exec.context, true));
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(run.DataOf<TestTaskInstanceData>(reader)->value == 30);
    REQUIRE(scene.SetInt(hero.Value(), "Hero.Health", 40));
    run.Ticks(1);
    // 읽은 뒤 ProbeTask의 Tick이 1을 더한다.
    CHECK(run.DataOf<TestTaskInstanceData>(reader)->value == 41);
    CHECK(logs.Warnings() == 0);

    REQUIRE(scene.Reapply(ChangedText));
    CHECK(logs.Warnings() == 0);
    run.Ticks(1);
    CHECK(run.DataOf<TestTaskInstanceData>(reader)->value == 42);
    CHECK(logs.Warnings() != 0 && logs.Errors() == 0);
}

} // namespace state_tree_script_binding_tests_file

} // namespace rocks::test
