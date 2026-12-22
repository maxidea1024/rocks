#include "StateTreeComponentTestSupport.h"

#include <Ai/Tasks/AiTask.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>

// StateTreeComponent가 gameplay task owner로 답하는 것의 시험이다(Docs/Design/StateTree 12.6절,
// SR6b).
namespace rocks::test {

namespace state_tree_component_gameplay_task_tests_file {

namespace {

using namespace gameplay_state_tree_test;

constexpr const char* NoControllerError = "AI task ({Task}) has no AI controller";

} // namespace

TEST(StateTreeComponentGameplayTask_Owner) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    BrainScene<StateTreeAiComponent> scene(GeneratedType<StateTreeAiComponentSchema>::Id());
    REQUIRE(scene.game.Start());
    World& world = scene.game.Current();
    const ObjectHandle pawn = scene.game.Spawn<Pawn>();
    const ObjectHandle controller = scene.game.SpawnController(pawn);
    REQUIRE(scene.Open(controller));
    auto tasks = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.TasksComponent(); });
    REQUIRE(tasks && !tasks.Value().IsNull());

    auto made = AiTask::NewAiTask<AiTask>(world, controller, scene.brain, {}, Name());
    REQUIRE(made);
    const SharedPtr<AiTask> aiTask = made.Value();
    CHECK(aiTask->AsAiTask() == aiTask.Get());
    CHECK(aiTask->Owner() == scene.brain && aiTask->Priority() == AiTaskPriority::AutonomousAi);
    CHECK(aiTask->TasksComponent() == tasks.Value());
    CHECK(logs.Count(LogLevel::Error, NoControllerError) == 0);

    // AI task가 아닌 task는 그것이 붙은 component가 답한다.
    const ObjectHandle other = scene.game.Spawn<Actor>();
    auto otherTasks = world.AddComponent<GameplayTasksComponent>(other);
    REQUIRE(otherTasks);
    auto claimed = GameplayTaskClaimResource::ClaimResource(
        world, otherTasks.Value(), AiResourceMovement, AiTaskPriority::Low, Name());
    REQUIRE(claimed);
    const GameplayTask& plain = *claimed.Value();
    CHECK(plain.AsAiTask() == nullptr);
    scene.Do([&](StateTreeAiComponent& value) noexcept {
        CHECK(value.GameplayTasksComponentFor(*aiTask) == tasks.Value());
        CHECK(value.GameplayTaskOwnerActor(aiTask.Get()) == controller);
        CHECK(value.GameplayTaskAvatarActor(aiTask.Get()) == pawn);
        CHECK(value.GameplayTaskOwnerActor(nullptr) == controller);
        CHECK(value.GameplayTaskAvatarActor(nullptr) == pawn);
        CHECK(value.GameplayTasksComponentFor(plain) == otherTasks.Value());
        CHECK(value.GameplayTaskOwnerActor(&plain) == other);
        CHECK(value.GameplayTaskAvatarActor(&plain) == other);
        CHECK(value.GameplayTaskDefaultPriority() == AiTaskPriority::AutonomousAi);
    });

    // controller 없이 만든 AI task다.
    auto lost = GameplayTask::Create<AiTask>();
    REQUIRE(lost);
    CHECK(lost.Value()->InitAiTask(world, {}, scene.brain));
    CHECK(lost.Value()->TasksComponent().IsNull());
    CHECK(logs.Count(LogLevel::Error, NoControllerError) == 1);
    aiTask->ExternalCancel();
    claimed.Value()->ExternalCancel();
}

} // namespace state_tree_component_gameplay_task_tests_file

} // namespace rocks::test
