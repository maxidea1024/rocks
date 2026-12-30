#include "GameplayStateTreeTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Ai/CrowdAiController.generated.h>
#include <Gameplay/Ai/CrowdAiController.h>

// Actor에서 도는 tree의 문맥 data와 외부 data의 시험이다(Docs/Design/StateTree 12.4절, SR6a).
namespace rocks::test {

namespace state_tree_actor_context_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using Requirement = StateTreeExternalDataRequirement;

constexpr const char* NoContextActorError =
    "State Tree ({Asset}) can't find a context actor of class {Class} for actor {Owner}";
constexpr const char* MissingContextError =
    "State Tree ({Asset}) is missing context data for actor {Owner} and will not update";
constexpr const char* MissingExternalError =
    "State Tree ({Asset}) can't find the required {Class} of actor {Owner}";

constexpr TypeId ActorSchema() noexcept {
    return GeneratedType<StateTreeComponentSchema>::Id();
}

constexpr TypeId AiSchema() noexcept {
    return GeneratedType<StateTreeAiComponentSchema>::Id();
}

// 문맥 Actor의 클래스가 actorClass인 tree의 template이다(비면 스키마 기본).
SharedPtr<const StateTreeTemplate> ContextTemplate(ActorTree& tree, TypeId actorClass) noexcept {
    CHECK(tree.ready);
    if (!tree.ready) {
        return {};
    }

    tree.Schema().contextActorClass = ClassRef<Actor>(actorClass);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    CHECK(templ.Get() != nullptr);
    return templ;
}

// 상태에 들어갈 때 본 외부 객체를 적는다.
class ExternalSeen final : public TestDataCallback {
public:
    void Enter(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
               const StateTreeExternalDataHandle&) noexcept override {
        entered = true;
        object = context.ExternalObject(first);
    }

    ObjectHandle object;
    bool entered = false;
};

// 외부 data 하나를 바라는 tree다.
struct ExternalTree : ActorTree {
    ExternalTree(TypeId type, Requirement requirement) noexcept : ActorTree(ActorSchema()) {
        TestExternalDataTask* const task = AddTask<TestExternalDataTask>("XT");
        if (!ready || task == nullptr) {
            return;
        }

        task->firstType = type;
        task->firstRequirement = requirement;
        task->callback = &seen;
        templ = Build();
    }

    ExternalSeen seen;
    SharedPtr<const StateTreeTemplate> templ;
};

struct ActorsUnderTest {
    explicit ActorsUnderTest(GameWorld& game) noexcept
        : actor(game.SpawnAt(Vec3d(1.0, 2.0, 3.0))), pawn(game.Spawn<Pawn>()),
          controller(game.SpawnController(pawn)), idle(game.SpawnController({})) {
        ready = !actor.IsNull() && !pawn.IsNull() && !controller.IsNull() && !idle.IsNull();
    }

    ObjectHandle actor;
    ObjectHandle pawn;
    // pawn을 조종한다.
    ObjectHandle controller;
    // 아무것도 조종하지 않는다.
    ObjectHandle idle;
    bool ready = false;
};

} // namespace

TEST(StateTreeActorContext_ContextActor) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    GameWorld game;
    REQUIRE(game.Start());
    const ActorsUnderTest actors(game);
    REQUIRE(actors.ready);
    ActorTree anyTree(ActorSchema());
    ActorTree pawnTree(ActorSchema());
    const SharedPtr<const StateTreeTemplate> any = ContextTemplate(anyTree, TypeId{});
    const SharedPtr<const StateTreeTemplate> pawn = ContextTemplate(pawnTree, TypeIdOf<Pawn>());

    struct Case {
        SharedPtr<const StateTreeTemplate> templ;
        ObjectHandle owner;
        ObjectHandle ai;
        ObjectHandle expected;
    };

    const Case cases[] = {
        {any, actors.actor, {}, actors.actor},
        {any, actors.pawn, {}, actors.pawn},
        // AI Controller도 Actor이므로 그것이 먼저다(UE와 같다).
        {any, actors.controller, actors.controller, actors.controller},
        {any, actors.pawn, actors.controller, actors.controller},
        {pawn, actors.pawn, {}, actors.pawn},
        {pawn, actors.pawn, actors.controller, actors.pawn},
        {pawn, actors.controller, actors.controller, actors.pawn},
        {pawn, actors.actor, {}, {}},
        {pawn, actors.idle, actors.idle, {}},
        // 조종하지 않는 Controller를 AI로 두면 주인이 Pawn이어도 없다.
        {pawn, actors.pawn, actors.idle, {}},
    };

    uint32 missing = 0;
    for (const Case& item : cases) {
        ActorRun run(item.templ, game, item.owner, item.ai);
        CHECK(run.Apply() == !item.expected.IsNull());
        CHECK(run.Context("Actor") == item.expected);
        missing += item.expected.IsNull() ? 1 : 0;
        CHECK(logs.Count(LogLevel::Error, NoContextActorError) == missing);
        CHECK(logs.Count(LogLevel::Error, MissingContextError) == missing);
        // logErrors가 거짓이면 조용하다.
        CHECK(run.Apply(false) == !item.expected.IsNull());
        CHECK(logs.Count(LogLevel::Error, NoContextActorError) == missing);
        CHECK(logs.Count(LogLevel::Error, MissingContextError) == missing);
    }

    CHECK(logs.CountContaining(LogLevel::Error, "context actor of class rocks::Pawn ") == missing);
}

TEST(StateTreeActorContext_AiController) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    GameWorld game;
    REQUIRE(game.Start());
    const ActorsUnderTest actors(game);
    REQUIRE(actors.ready);
    ActorTree tree(AiSchema());
    const SharedPtr<const StateTreeTemplate> templ = ContextTemplate(tree, TypeId{});
    {
        ActorRun run(templ, game, actors.controller, actors.controller);
        CHECK(run.Start() == StateTreeRunStatus::Running);
        CHECK(run.Context("Actor") == actors.pawn);
        CHECK(run.Context("AiController") == actors.controller);
        // 다시 채워도 같다(갱신마다 부른다).
        CHECK(run.Apply() && run.run.context.Tick(0.1f) == StateTreeRunStatus::Running);
        CHECK(run.Context("AiController") == actors.controller);
    }

    CHECK(logs.Count(LogLevel::Error, MissingContextError) == 0);
    // Pawn은 있어도 AI Controller가 없으면 돌지 않는다.
    ActorRun alone(templ, game, actors.pawn, {});
    CHECK(alone.Start() == StateTreeRunStatus::Failed);
    CHECK(alone.Context("Actor") == actors.pawn && alone.Context("AiController").IsNull());
    CHECK(logs.Count(LogLevel::Error, NoContextActorError) == 0);
    CHECK(logs.Count(LogLevel::Error, MissingContextError) == 1);

    // 파괴를 기다리는 Pawn은 없는 것이다.
    REQUIRE(game.Current().DestroyActor(actors.pawn));
    ActorRun late(templ, game, actors.pawn, {});
    CHECK(!late.Apply() && late.Context("Actor").IsNull());
}

// 스키마가 정한 AI Controller 클래스만 받는다.
TEST(StateTreeActorContext_AiControllerClass) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    GameWorld game;
    REQUIRE(game.Start());
    ActorTree tree(AiSchema());
    REQUIRE(tree.ready);
    tree.AiSchema().aiControllerClass = ClassRef<AiController>(TypeIdOf<CrowdAiController>());
    CHECK(tree.Schema().ContextDataDescs()[1].type == TypeIdOf<CrowdAiController>());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);

    const ObjectHandle plain = game.SpawnController(game.Spawn<Pawn>());
    ActorRun wrong(templ, game, plain, plain);
    CHECK(wrong.Start() == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, MissingContextError) == 1);

    const ObjectHandle crowd = game.SpawnController<CrowdAiController>(game.Spawn<Pawn>());
    ActorRun right(templ, game, crowd, crowd);
    CHECK(right.Start() == StateTreeRunStatus::Running);
    CHECK(right.Context("AiController") == crowd);
}

TEST(StateTreeActorContext_ExternalData) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    GameWorld game;
    REQUIRE(game.Start());
    const ActorsUnderTest actors(game);
    REQUIRE(actors.ready);
    const ObjectHandle scene = game.RootOf(actors.actor);
    const ObjectHandle path = game.Current().FindComponent(
        actors.controller, GeneratedType<PathFollowingComponent>::Id());
    REQUIRE(!scene.IsNull() && !path.IsNull());

    struct Case {
        TypeId type;
        ObjectHandle owner;
        ObjectHandle expected;
    };

    const Case cases[] = {
        {TypeIdOf<SceneComponent>(), actors.actor, scene},
        {TypeIdOf<Component>(), actors.actor, scene},
        {GeneratedType<PathFollowingComponent>::Id(), actors.controller, path},
        {GeneratedType<PathFollowingComponent>::Id(), actors.pawn, {}},
        {TypeIdOf<Actor>(), actors.actor, actors.actor},
        {TypeIdOf<Actor>(), actors.pawn, actors.pawn},
        {TypeIdOf<Actor>(), actors.controller, actors.pawn},
        {TypeIdOf<Actor>(), actors.idle, {}},
        {TypeIdOf<Pawn>(), actors.pawn, actors.pawn},
        {TypeIdOf<Pawn>(), actors.controller, actors.pawn},
        {TypeIdOf<Pawn>(), actors.actor, {}},
        {TypeIdOf<AiController>(), actors.controller, actors.controller},
        {TypeIdOf<AiController>(), actors.idle, actors.idle},
        {TypeIdOf<AiController>(), actors.pawn, {}},
    };

    uint32 errors = 0;
    for (const Case& item : cases) {
        for (const Requirement requirement : {Requirement::Required, Requirement::Optional}) {
            ExternalTree tree(item.type, requirement);
            REQUIRE(tree.templ.Get() != nullptr);
            const bool fails = item.expected.IsNull() && requirement == Requirement::Required;
            errors += fails ? 1 : 0;
            ActorRun run(tree.templ, game, item.owner, {});
            CHECK(run.Start() ==
                  (fails ? StateTreeRunStatus::Failed : StateTreeRunStatus::Running));
            CHECK(tree.seen.entered == !fails && tree.seen.object == item.expected);
            CHECK(logs.Count(LogLevel::Error, MissingExternalError) == errors);
        }
    }
}

// 이름으로 문맥 객체를 바꾸거나 지운다.
TEST(StateTreeActorContext_SetObject) {
    GameWorld game;
    REQUIRE(game.Start());
    const ActorsUnderTest actors(game);
    REQUIRE(actors.ready);
    ActorTree tree(TypeIdOf<StateTreeAiComponentSchema>());
    REQUIRE(tree.ready && !tree.Task(tree.root, "T").IsNull());
    ActorRun run(tree.Build(), game, actors.pawn, actors.controller);
    REQUIRE(run.Apply());
    StateTreeExecutionContext& context = run.run.context;
    const StringView name = StateTreeAiComponentSchema::AiControllerName;
    CHECK(run.Context(name) == actors.controller && context.AreContextDataViewsValid());
    CHECK(run.actor.SetObject(context, name, {}));
    CHECK(run.Context(name).IsNull() && !context.AreContextDataViewsValid());
    CHECK(run.actor.SetObject(context, name, actors.idle) && run.Context(name) == actors.idle);
    CHECK(context.AreContextDataViewsValid());
    CHECK(!run.actor.SetObject(context, "Nothing", actors.idle));
    CHECK(run.Context(name) == actors.idle);
}

} // namespace state_tree_actor_context_tests_file

} // namespace rocks::test
