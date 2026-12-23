#include "GameplayStateTreeTestSupport.h"

#include "../Private/GameplayStateTreeSettings.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunction.generated.h>
#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunction.h>
#include <StateTree/Tasks/StateTreeDelayTask.generated.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>

// 컴포넌트가 돌리는 tree의 스키마 둘의 시험이다(Docs/Design/StateTree 12.3절, SR6a).
namespace rocks::test {

namespace state_tree_component_schema_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using rocks::test::config::ConfigFixture;
using Policy = StateTreeScheduledTickPolicy;

constexpr StringView DefaultTickVariable = "state_tree.component.default_scheduled_tick_allowed";

template <class T>
bool AllowsNode(ActorTree& tree) noexcept {
    auto type = tree.scene.registry.Types().Acquire(GeneratedType<T>::Id());
    CHECK(type);
    return type && tree.Schema().IsNodeTypeAllowed(type.Value());
}

template <class T>
bool AllowsExternal(ActorTree& tree) noexcept {
    auto type = tree.scene.registry.Types().Acquire(GeneratedType<T>::Id());
    CHECK(type);
    return type && tree.Schema().IsExternalItemAllowed(type.Value());
}

constexpr TypeId ActorSchema() noexcept {
    return GeneratedType<StateTreeComponentSchema>::Id();
}

constexpr TypeId AiSchema() noexcept {
    return GeneratedType<StateTreeAiComponentSchema>::Id();
}

} // namespace

// 표준 노드는 둘 다, AI 노드는 AI 스키마만 받는다. 노드가 아닌 것은 받지 않는다.
TEST(StateTreeComponentSchema_NodeTypes) {
    for (const TypeId schema : {ActorSchema(), AiSchema()}) {
        ActorTree tree(schema);
        REQUIRE(tree.ready);
        const bool ai = schema == AiSchema();
        CHECK(AllowsNode<StateTreeDelayTask>(tree));
        CHECK(AllowsNode<state_tree_fixture::TestCondition>(tree));
        CHECK(AllowsNode<state_tree_fixture::TestEvaluator>(tree));
        CHECK(AllowsNode<StateTreeConstantConsideration>(tree));
        CHECK(AllowsNode<StateTreeGetActorLocationPropertyFunction>(tree));
        CHECK(AllowsNode<TestWorldTask>(tree));
        CHECK(AllowsNode<TestAiTask>(tree) == ai);
        CHECK(AllowsNode<TestAiCondition>(tree) == ai);
        CHECK(!AllowsNode<StateTreeState>(tree));
        CHECK(!AllowsNode<Actor>(tree));
    }
}

TEST(StateTreeComponentSchema_ExternalTypes) {
    for (const TypeId schema : {ActorSchema(), AiSchema()}) {
        ActorTree tree(schema);
        REQUIRE(tree.ready);
        CHECK(AllowsExternal<Actor>(tree) && AllowsExternal<Pawn>(tree));
        CHECK(AllowsExternal<AiController>(tree));
        CHECK(AllowsExternal<Component>(tree) && AllowsExternal<SceneComponent>(tree));
        CHECK(!AllowsExternal<StateTree>(tree));
        CHECK(!AllowsExternal<state_tree_fixture::TestContextObject>(tree));
    }
}

// 비운 클래스는 스키마마다의 기본이고, 정한 클래스는 그대로다. id는 늘 같다.
TEST(StateTreeComponentSchema_ContextData) {
    ActorTree actor(ActorSchema());
    ActorTree ai(AiSchema());
    REQUIRE(actor.ready && ai.ready);
    REQUIRE(actor.Schema().ContextDataDescs().Size() == 1);
    REQUIRE(ai.Schema().ContextDataDescs().Size() == 2);
    const StateTreeExternalDataDesc plain = actor.Schema().ContextDataDescs()[0];
    CHECK(plain.type == TypeIdOf<Actor>() && plain.name == "Actor" && plain.id != Guid{});
    CHECK(plain.requirement == StateTreeExternalDataRequirement::Required);
    const StateTreeExternalDataDesc pawn = ai.Schema().ContextDataDescs()[0];
    const StateTreeExternalDataDesc controller = ai.Schema().ContextDataDescs()[1];
    CHECK(pawn.type == TypeIdOf<Pawn>() && pawn.name == "Actor" && pawn.id == plain.id);
    CHECK(controller.type == TypeIdOf<AiController>() && controller.name == "AiController");
    CHECK(controller.id != Guid{} && controller.id != plain.id);
    CHECK(controller.requirement == StateTreeExternalDataRequirement::Required);

    actor.Schema().contextActorClass = ClassRef<Actor>(TypeIdOf<Pawn>());
    CHECK(actor.Schema().ContextDataDescs()[0].type == TypeIdOf<Pawn>());
    ai.Schema().contextActorClass = ClassRef<Actor>(TypeIdOf<Actor>());
    CHECK(ai.Schema().ContextDataDescs()[0].type == TypeIdOf<Actor>());

    // 컴파일한 서술도 같다.
    const SharedPtr<const StateTreeTemplate> templ = ai.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->SchemaType() == AiSchema());
    REQUIRE(templ->ContextDataDescs().Size() == 2);
    CHECK(templ->ContextDataDescs()[templ->FindContextData("Actor").value].type ==
          TypeIdOf<Actor>());
    CHECK(templ->ContextDataDescs()[templ->FindContextData("AiController").value].type ==
          TypeIdOf<AiController>());
}

TEST(StateTreeComponentSchema_CompileAiNodes) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    for (const TypeId schema : {ActorSchema(), AiSchema()}) {
        const bool ai = schema == AiSchema();
        ActorTree task(schema);
        REQUIRE(task.ready && task.AddTask<TestAiTask>("AT") != nullptr);
        CHECK((task.Build().Get() != nullptr) == ai);
        ActorTree condition(schema);
        REQUIRE(condition.ready);
        const ObjectHandle node = condition.scene.Node<TestAiCondition>(condition.tree, "AC");
        REQUIRE(condition.scene.AddEnterCondition(condition.root, node));
        CHECK((condition.Build().Get() != nullptr) == ai);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeNotAllowedTemplate) == 2);
    }
}

// Default는 컴파일할 때의 CVar 값이고, 설정 문맥이 없으면 그 기본값(재운다)이다.
TEST(StateTreeComponentSchema_ScheduledTick) {
    ActorTree tree(ActorSchema());
    REQUIRE(tree.ready);
    const auto compiled = [&](Policy policy) noexcept {
        tree.Schema().scheduledTickPolicy = policy;
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        CHECK(templ.Get() != nullptr);
        const bool allowed = templ.Get() != nullptr && templ->IsScheduledTickAllowed();
        CHECK(allowed == tree.Schema().IsScheduledTickAllowed());
        return allowed;
    };
    CHECK(compiled(Policy::Default) && compiled(Policy::Allowed) && !compiled(Policy::Denied));

    ConfigFixture fixture;
    REQUIRE(RegisterGameplayStateTreeSettings(fixture.Context()));
    REQUIRE(RegisterGameplayStateTreeSettings(fixture.Context()));
    CHECK(compiled(Policy::Default));
    REQUIRE(fixture.Context().AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                            DefaultTickVariable, "false"));
    REQUIRE(fixture.Context().Sync());
    CHECK(!compiled(Policy::Default) && compiled(Policy::Allowed) && !compiled(Policy::Denied));
}

} // namespace state_tree_component_schema_tests_file

} // namespace rocks::test
