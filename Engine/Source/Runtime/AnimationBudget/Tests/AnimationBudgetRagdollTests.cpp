// 래그돌을 예산이 어떻게 다루는지의 시험이다(Docs/Design/AnimationBudget 2.4절, 3.2절).
#include "../../WorldIntegration/Tests/RagdollTestSupport.h"
#include "AnimationBudgetScene.h"

namespace rocks::test {
namespace animation_budget_ragdoll_tests_file {

using animation_budget_fixture::budgetClockNow;
using animation_budget_fixture::BudgetScene;
using ragdoll_test_support::Ragdoll;

constexpr usize CrowdSize = 6;
constexpr float TimeTolerance = 1.0e-3f;

// 물리 장면과 예산이 있는 World다. 시계를 두 번 읽을 때마다 1ms가 지난 것으로 잰다.
struct RagdollScene : Ragdoll {
    RagdollScene() noexcept {
        budgetClockNow = 0;
        detail::SetAnimationBudgetClockForTesting([]() noexcept {
            return budgetClockNow += animation_budget_fixture::NanosecondsPerMillisecond;
        });
        ready = ready && RegisterGameplayTypes(fixture.modules) &&
                RegisterAnimationBudgetTypes(fixture.modules) &&
                RegisterAnimationBudgetSettings(*settings.context) && settings.context->Sync() &&
                StartWorld();
        for (ObjectHandle& mesh : meshes) {
            mesh = ready ? AddBudgeted() : ObjectHandle{};
            ready = ready && !mesh.IsNull();
        }
    }

    ~RagdollScene() {
        if (fixture.world) {
            CHECK(fixture.world->Shutdown());
        }

        fixture.world.Reset();
        detail::SetAnimationBudgetClockForTesting(nullptr);
    }

    RagdollScene(const RagdollScene&) = delete;
    RagdollScene& operator=(const RagdollScene&) = delete;

    AnimationBudgetSubsystem& Budget() noexcept {
        return *fixture.world->GetSubsystem<AnimationBudgetSubsystem>();
    }

    ObjectHandle meshes[CrowdSize];

private:
    bool StartWorld() noexcept {
        fixture.world.Reset();
        const WorldSubsystemType types[] = {PhysicsWorldSubsystem::Type(),
                                            GameplayWorldSubsystem::Type(),
                                            AnimationBudgetSubsystem::Type()};
        WorldDesc desc;
        desc.name = "AnimationBudgetRagdoll";
        desc.context = {0x424452474431ull, 1};
        desc.timeStep = {ragdoll_test_support::FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(types);
        auto made =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return false;
        }

        fixture.world = Move(made.Value());
        return fixture.world->GetPhysicsScene() != nullptr;
    }

    ObjectHandle AddBudgeted() noexcept {
        auto actor = fixture.world->SpawnActor<ragdoll_test_support::EmptyActor>(SpawnParams{});
        auto added = actor
                         ? fixture.world->AddComponent<BudgetedSkeletalMeshComponent>(actor.Value())
                         : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!added || !ApplyMesh(added.Value(), MakePhysics())) {
            return {};
        }

        // 시험 에셋의 팔은 처음부터 물리로 움직인다. 모두 애니메이션을 따르게 하고 시작한다.
        return With(added.Value(),
                    [](SkeletalMeshComponent& component) noexcept {
                        component.SetAllBodiesSimulatePhysics(false);
                        return true;
                    })
                   ? added.Value()
                   : ObjectHandle{};
    }
};

// 물리로 움직이는 메시는 예산이 모자라도 매 프레임 계산한다. 물리 뒤의 마무리도 비용에 든다.
// 물리를 끄면 다시 드물게 계산한다.
TEST(AnimationBudgetRagdoll_SimulatedMeshesAreNeverSkipped) {
    RagdollScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.With(scene.meshes[2], [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        return true;
    }));
    scene.Budget().SetParameters(BudgetScene::Tight());
    scene.Budget().SetEnabled(true);
    scene.Frames(200);
    for (int frame = 0; frame < 20; ++frame) {
        scene.Frames(1);
        const AnimationBudgetStats& stats = scene.Budget().Stats();
        CHECK(stats.planned == CrowdSize && stats.fullRate == 1 &&
              stats.skipping == CrowdSize - 1 && stats.evaluated >= 1);
        // 메시 여섯의 Tick과 래그돌 하나의 마무리다.
        CHECK(math::Abs(stats.spentMs - static_cast<float>(CrowdSize + 1)) < TimeTolerance);
        CHECK(math::Abs(stats.workUnitMs - static_cast<float>(CrowdSize + 1) / CrowdSize) < 0.05f);
    }

    REQUIRE(scene.With(scene.meshes[2], [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(false);
        return true;
    }));
    // 압박이 큰 동안에는 간격을 30프레임마다 바꾼다.
    scene.Frames(40);
    CHECK(scene.Budget().Stats().fullRate == 0 && scene.Budget().Stats().skipping == CrowdSize);
}

} // namespace animation_budget_ragdoll_tests_file
} // namespace rocks::test
