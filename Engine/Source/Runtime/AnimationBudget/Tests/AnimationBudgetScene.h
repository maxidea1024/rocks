#pragma once

#include "../../WorldIntegration/Tests/PoseUpdateRig.h"
#include "../Private/AnimationBudgetClock.h"
#include "../Private/AnimationBudgetSettings.h"

#include <AnimationBudget/AnimationBudgetModule.h>
#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.generated.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.h>
#include <Core/Math/MatrixFactory.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 애니메이션 예산을 World에 잇는 시험이 함께 쓰는 준비 코드다(Docs/Design/AnimationBudget 5.1절).
// 메시마다 움직이는 클립을 재생한다. 비용은 시험이 정한 시계로 재므로 결과가 늘 같다.
namespace rocks::test::animation_budget_fixture {

using namespace pose_update_fixture;

// 클립의 길이(1초)를 나누지 않는 값이다. 오래 그대로인 pose가 지금 pose와 우연히 같아지지 않는다.
inline constexpr double FrameSeconds = 0.07;
// 화면에서 벗어나고 1초가 넘게 지나는 프레임 수다.
inline constexpr int FramesUntilUnseen = 16;
inline constexpr float FreshTolerance = 1.0e-2f;
inline constexpr uint64 NanosecondsPerMillisecond = 1000000;
// +X를 보는 시점의 화면에 들어오는 자리와, 여유 거리로도 닿지 않는 자리다.
inline constexpr Vec3d InView(500.0, 0.0, 0.0);
inline constexpr Vec3d OutOfView(500.0, 5000.0, 0.0);

inline uint64 budgetClockNow = 0;
// 메시의 Tick 하나가 쓴 것으로 재는 시간이다.
inline uint64 budgetClockStep = 0;

// eye에서 +X를 보는, 폭과 높이가 200cm인 직교 시점이다.
inline PlayerSceneView ViewAlongX(const Vec3d& eye) noexcept {
    constexpr double HalfSize = 100.0;
    Mat4d view = Mat4d::Identity();
    for (double& value : view.m) {
        value = 0.0;
    }

    view.At(0, 2) = 1.0;
    view.At(1, 0) = 1.0;
    view.At(2, 1) = 1.0;
    view.At(3, 0) = -eye.y;
    view.At(3, 1) = -eye.z;
    view.At(3, 2) = -eye.x;
    view.At(3, 3) = 1.0;
    PlayerSceneView result;
    const auto projection = TryMakeOrthographic(HalfSize, HalfSize, 1.0, 10000.0);
    CHECK(projection);
    result.viewProjection = view * projection.Value();
    result.origin = eye;
    result.rectSize = Vec2(100.0f, 100.0f);
    return result;
}

struct BudgetScene : StepRig<SlotRig> {
    explicit BudgetScene(bool isDedicatedServer = false) noexcept {
        budgetClockNow = 0;
        budgetClockStep = NanosecondsPerMillisecond;
        detail::SetAnimationBudgetClockForTesting(
            []() noexcept { return budgetClockNow += budgetClockStep; });
        ready = ready && RegisterGameplayTypes(fixture.modules) &&
                RegisterAnimationBudgetTypes(fixture.modules) &&
                RegisterAnimationBudgetSettings(*settings.context) && settings.context->Sync() &&
                StartWorld(
                    [&](WorldDesc& desc) noexcept { desc.isDedicatedServer = isDedicatedServer; });
    }

    ~BudgetScene() {
        // 이름 pool이 World보다 먼저 사라지지 않게 한다.
        if (fixture.world) {
            CHECK(fixture.world->Shutdown());
        }

        fixture.world.Reset();
        detail::SetAnimationBudgetClockForTesting(nullptr);
    }

    BudgetScene(const BudgetScene&) = delete;
    BudgetScene& operator=(const BudgetScene&) = delete;

    // World를 예산이 있는 새것으로 바꾼다. edit은 만들기 전에 desc를 고친다.
    template <class Edit>
    bool StartWorld(Edit&& edit) noexcept {
        fixture.world.Reset();
        const WorldSubsystemType subsystems[] = {GameplayWorldSubsystem::Type(),
                                                 AnimationBudgetSubsystem::Type(),
                                                 DebugTextSubsystem::Type()};
        WorldDesc desc;
        desc.name = "AnimationBudget";
        desc.context = {0x42554447455431ull, 1};
        desc.timeStep = {1.0 / 60.0, 2.0, 8};
        desc.objects.names = &assets.names;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        edit(desc);
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.worldAllocator,
                                              fixture.types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return false;
        }

        fixture.world = Move(made.Value());
        return true;
    }

    World& Current() noexcept {
        return *fixture.world;
    }

    AnimationBudgetSubsystem& Budget() noexcept {
        return *Current().GetSubsystem<AnimationBudgetSubsystem>();
    }

    // 예산이 크게 모자라 모두 드물게 계산하고 보간하지 않는 설정이다. 첫 비용도 재는 값과 같다.
    static AnimationBudgetParameters Tight() noexcept {
        AnimationBudgetParameters parameters;
        parameters.budgetMs = 1.0f;
        parameters.maxInterpolatedComponents = 0;
        parameters.initialWorkUnitMs = 1.0f;
        return parameters;
    }

    void Enable(const AnimationBudgetParameters& parameters = Tight()) noexcept {
        Budget().SetParameters(parameters);
        Budget().SetEnabled(true);
    }

    // --- 메시 ---

    // 움직이는 클립을 재생하는 메시를 만든다. edit은 시작하기 전에 컴포넌트를 고친다. 만든 뒤로
    // Rig의 함수는 이 메시를 쓴다.
    template <class Edit>
    ObjectHandle Add(const Vec3d& location, Edit&& edit) noexcept {
        auto actor = Current().SpawnActor<mesh_fixture::EmptyActor>(SpawnParams{});
        return actor ? AddTo(actor.Value(), location, edit) : ObjectHandle{};
    }

    ObjectHandle Add(const Vec3d& location = InView) noexcept {
        return Add(location, [](BudgetedSkeletalMeshComponent&) noexcept {});
    }

    template <class Edit>
    ObjectHandle AddTo(ObjectHandle actor, const Vec3d& location, Edit&& edit) noexcept {
        auto added = Current().AddComponentDeferred<BudgetedSkeletalMeshComponent>(actor);
        if (!added) {
            return {};
        }

        component = added.Value();
        const bool isPlaced = Mesh(component, [&](BudgetedSkeletalMeshComponent& mesh) noexcept {
            CHECK(mesh.SetRelativeLocation(location));
            edit(mesh);
        });
        return isPlaced && Current().FinishAddingComponent(component) && SetMesh(HeroAsset) &&
                       ApplyCrowdMesh() && PlayMoving()
                   ? component
                   : ObjectHandle{};
    }

    template <class Call>
    bool Mesh(ObjectHandle mesh, Call&& call) noexcept {
        return Current()
            .With<BudgetedSkeletalMeshComponent>(
                mesh, [&](BudgetedSkeletalMeshComponent& value) noexcept { call(value); })
            .IsOk();
    }

    ObjectHandle OwnerOf(ObjectHandle mesh) noexcept {
        ObjectHandle owner;
        (void)Mesh(
            mesh, [&](BudgetedSkeletalMeshComponent& value) noexcept { owner = value.GetOwner(); });
        return owner;
    }

    // 지금 시간의 pose가 보이는지다.
    bool IsFresh(ObjectHandle mesh) noexcept {
        component = mesh;
        return Near(ArmX(), 10.0f + 30.0f * ClipTime(), FreshTolerance);
    }

    float ArmOf(ObjectHandle mesh) noexcept {
        component = mesh;
        return ArmX();
    }

    // 무리가 함께 쓰는 메시다. World가 처리기를 부르는 동안에는 다른 registry의 에셋을 읽을 수
    // 없으므로 처음 한 번만 읽는다.
    bool ApplyCrowdMesh() noexcept {
        if (!crowdMesh) {
            crowdMesh = assets.ReadWithLods(fixture.allocator, 1, 0, SkeletonAsset);
        }

        return crowdMesh && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(HeroAsset, crowdMesh).IsOk();
               });
    }

    // --- 진행 ---

    void Run(int frames = 1) noexcept {
        for (int index = 0; index < frames; ++index) {
            CHECK(Current().Tick(FrameSeconds));
        }
    }

    // frames 동안 pose가 새로 보인 프레임의 수다.
    int CountFresh(ObjectHandle mesh, int frames) noexcept {
        int fresh = 0;
        for (int index = 0; index < frames; ++index) {
            Run();
            fresh += IsFresh(mesh) ? 1 : 0;
        }

        return fresh;
    }

    // --- 플레이어 ---

    ObjectHandle AddPlayer() noexcept {
        auto spawned = Current().SpawnActor<PlayerController>();
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // eye에서 +X를 보게 한다.
    bool Look(ObjectHandle player, const Vec3d& eye) noexcept {
        const PlayerSceneView view = ViewAlongX(eye);
        return Current()
            .With<PlayerController>(
                player, [&](PlayerController& value) noexcept { value.SetSceneView(&view); })
            .IsOk();
    }

    SharedPtr<const SkinnedMeshShared> crowdMesh;
};

} // namespace rocks::test::animation_budget_fixture
