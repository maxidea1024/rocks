#include "GameplayInteractionTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/Conditions/InteractionCondition.generated.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidCondition.generated.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidCondition.h>
#include <GameplayInteractions/StateTreeInteractionRuntime.h>
#include <GameplayInteractions/Tasks/InteractionTask.generated.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.generated.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTask.h>
#include <PropertyBinding/PropertyBindingSegment.generated.h>
#include <PropertyBinding/PropertyBindingSegment.h>
#include <SmartObjects/SmartObjectParameterBinding.generated.h>
#include <SmartObjects/SmartObjectParameterBinding.h>
#include <StateTree/StateTreeReference.generated.h>

// StateTree를 돌리는 행동의 정의와 상호작용 스키마의 시험이다(Docs/Design/SmartObject 6.1절).
namespace rocks::test {

namespace interaction_definition_tests_file {

namespace {

using namespace interaction_test;

constexpr const char* NoTreeError =
    "Smart object ({Definition}) has an interaction without a State Tree";
constexpr const char* BuildError =
    "Smart object ({Definition}) can't build the State Tree of its interaction: {Error}";
constexpr const char* SchemaError =
    "Smart object ({Definition}) can't run State Tree ({StateTree}) because its schema is not an "
    "interaction schema";
constexpr int32 DefaultValue = 1;
constexpr int32 GivenValue = 20;

// 정의에 자리 하나를 더하고 실행 사본을 만든 결과의 오류다. 성공이면 None이다.
ErrorCode BuildErrorOf(InteractionScene& scene) noexcept {
    scene.definition.AddSlot();
    const auto built = scene.definition.Build(scene.tags.dictionary);
    return built ? ErrorCode::None : built.Error();
}

} // namespace

TEST(InteractionDefinition_HoldsTheTree) {
    InteractionScene scene;
    REQUIRE(scene.ready);
    scene.definition.AddSlot();
    scene.definition.AddInteraction(scene.tree.tree);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const auto built = scene.definition.Build(scene.tags.dictionary);
    REQUIRE(built);
    const auto* const behavior = static_cast<const StateTreeInteractionRuntime*>(
        built.Value()->FindBehavior(0, TypeIdOf<StateTreeInteractionBehavior>()));
    REQUIRE(behavior != nullptr);
    CHECK(behavior->Tree()->SchemaType() == TypeIdOf<InteractionStateTreeSchema>());
    CHECK(behavior->Templates().Size() == 1 && behavior->Templates()[0] == behavior->Tree());
    CHECK(behavior->Parameters().IsEmpty());
    static_cast<void>(logs.logs.Pump());
    CHECK(logs.capture.count == 0);
}

// 돌릴 수 없는 tree면 정의의 실행 사본을 만들지 않는다.
TEST(InteractionDefinition_RefusesATreeItCantRun) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    {
        InteractionScene scene;
        REQUIRE(scene.ready);
        scene.definition.AddInteraction({});
        CHECK(BuildErrorOf(scene) == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, NoTreeError) == 1);
    }

    {
        InteractionScene scene;
        REQUIRE(scene.ready &&
                scene.tree.Use(TypeIdOf<StateTreeAiComponentSchema>(), "ComponentSchema"));
        scene.definition.AddInteraction(scene.tree.tree);
        CHECK(BuildErrorOf(scene) == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, SchemaError) == 1);
    }

    {
        // 전환의 대상이 없는 tree다.
        InteractionScene scene;
        REQUIRE(scene.ready);
        auto* const transition = scene.tree.Get<StateTreeTransition>(
            scene.tree.Goto(scene.tree.root, StateTreeTransitionTrigger::OnTick, scene.tree.root));
        REQUIRE(transition != nullptr);
        transition->state.id = scene.tree.scene.NextId();
        scene.definition.AddInteraction(scene.tree.tree);
        CHECK(BuildErrorOf(scene) != ErrorCode::None);
        CHECK(logs.Count(LogLevel::Error, BuildError) == 1);
    }
}

// 고른 매개변수만 tree의 기본값을 바꾼다.
TEST(InteractionDefinition_OverridesParameters) {
    using namespace state_tree_parameter_test;
    for (const bool overrides : {true, false}) {
        InteractionScene scene;
        REQUIRE(scene.ready);
        const Guid globals = AddGlobals(scene.tree, DefaultValue);
        REQUIRE(globals != Guid{} && FeedNode(scene.tree, globals, scene.probe->id));
        StateTreeInteractionBehavior& behavior = scene.definition.AddInteraction(scene.tree.tree);
        REQUIRE(MakeValueBag(scene.tree, GivenValue, behavior.stateTree.parameters));
        if (overrides) {
            REQUIRE(behavior.stateTree.parameterOverrides.TryPushBack(BagField(0)));
        }

        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()) && user.Start() == StateTreeRunStatus::Running);
        CHECK(scene.tree.log.Find("T", TestCall::EnterState).value ==
              (overrides ? GivenValue : DefaultValue));
        CHECK(user.Stop());
    }
}

// 정의의 매개변수가 행동이 돌리는 tree의 매개변수에 닿는다. tree는 정의 밖의 에셋이라 그대로다.
TEST(InteractionDefinition_ParameterReachesTheTree) {
    using namespace state_tree_parameter_test;
    InteractionScene scene;
    REQUIRE(scene.ready);
    InteractionTree& tree = scene.tree;
    const Guid globals = AddGlobals(tree, DefaultValue);
    REQUIRE(globals != Guid{} && FeedNode(tree, globals, scene.probe->id));
    StateTreeInteractionBehavior& behavior = scene.definition.AddInteraction(tree.tree);
    REQUIRE(MakeValueBag(tree, DefaultValue, behavior.stateTree.parameters));
    REQUIRE(behavior.stateTree.parameterOverrides.TryPushBack(BagField(0)));

    SmartObjectDefinition& data = scene.definition.Data();
    REQUIRE(MakeValueBag(tree, GivenValue, data.parameters));
    ObjectRegistry& registry = tree.scene.registry;
    const ObjectHandle asset = scene.definition.asset;
    REQUIRE(asset_test::WithBorrow<SmartObjectDefinition>(
        registry, asset, [&](SmartObjectDefinition& value) noexcept {
            auto index = registry.AddElement(tree.scene.access, asset, value.parameterBindings);
            if (!index) {
                return false;
            }

            SmartObjectParameterBinding& binding = value.parameterBindings[index.Value()];
            return binding.source.TryPushBack(BagValue()).IsOk() &&
                   binding.path
                       .TryPushBack(FieldSegment<StateTreeInteractionBehavior>(tree, "stateTree"))
                       .IsOk() &&
                   binding.path.TryPushBack(FieldSegment<StateTreeReference>(tree, "parameters"))
                       .IsOk() &&
                   binding.path.TryPushBack(BagValue()).IsOk() &&
                   registry
                       .SetElementReference(tree.scene.access, asset, value.parameterBindings,
                                            index.Value(), binding.target,
                                            value.defaultBehaviors[0])
                       .IsOk();
        }));
    scene.definition.AddSlot();
    const auto built = scene.definition.Build(scene.tags.dictionary);
    REQUIRE(built);
    const auto* const made = static_cast<const StateTreeInteractionRuntime*>(
        built.Value()->FindBehavior(0, TypeIdOf<StateTreeInteractionBehavior>()));
    REQUIRE(made != nullptr && made->Tree());
    CHECK(ValueOf(behavior.stateTree.parameters) == DefaultValue);

    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == StateTreeRunStatus::Running);
    CHECK(scene.tree.log.Find("T", TestCall::EnterState).value == GivenValue);
    CHECK(user.Stop());
}

// 상호작용 노드는 상호작용 스키마의 tree에만 놓을 수 있다.
TEST(InteractionDefinition_NodesNeedTheInteractionSchema) {
    // 컴파일은 첫 잘못에서 멈추므로 노드를 하나씩 놓는다.
    for (const bool isTask : {true, false}) {
        for (const bool allowed : {true, false}) {
            InteractionScene scene;
            REQUIRE(scene.ready);
            InteractionTree& tree = scene.tree;
            if (isTask) {
                auto& task = tree.Add<ModifySlotTagTask>(tree.root, "Modify");
                task.tag = scene.Tag("State.Waiting");
                REQUIRE(tree.BindOwnSlot<ModifySlotTagTaskInstanceData>(task.id, "targetSlot"));
            } else {
                const ObjectHandle condition =
                    tree.scene.Node<IsSlotHandleValidCondition>(tree.tree, "Valid");
                REQUIRE(tree.scene.AddEnterCondition(tree.root, condition) &&
                        tree.BindOwnSlot<IsSlotHandleValidConditionInstanceData>(
                            tree.Get<IsSlotHandleValidCondition>(condition)->id, "slot"));
            }

            REQUIRE(allowed || tree.Use(TypeIdOf<StateTreeAiComponentSchema>(), "ComponentSchema"));
            TreeLogs logs(LogLevel::Warning);
            LogInstallScope installed(logs.logs);
            CHECK((tree.Build().Get() != nullptr) == allowed);
            CHECK(logs.Count(LogLevel::Error, state_tree_test::OtherSchemaTemplate) ==
                  (allowed ? 0u : 1u));
        }
    }
}

} // namespace interaction_definition_tests_file

} // namespace rocks::test
