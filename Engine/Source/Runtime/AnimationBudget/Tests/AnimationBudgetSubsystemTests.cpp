// AnimationBudgetSubsystem과 BudgetedSkeletalMeshComponent를 World에서 보는 시험이다
// (Docs/Design/AnimationBudget 3장, 5.1절).
#include "AnimationBudgetScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

namespace rocks::test {
namespace animation_budget_subsystem_tests_file {

using namespace animation_budget_fixture;

constexpr usize CrowdSize = 6;

// 클래스의 생성자만 고치는 Tick 설정을 시험이 바꾼다.
struct PrimaryTickAccess : Component {
    static TickSettings& Of(Component& component) noexcept {
        return (component.*(&PrimaryTickAccess::PrimaryTick))();
    }
};

struct CrowdScene : BudgetScene {
    CrowdScene() noexcept {
        for (ObjectHandle& mesh : meshes) {
            mesh = ready ? Add() : ObjectHandle{};
            ready = ready && !mesh.IsNull();
        }
    }

    uint32 CountFreshNow() noexcept {
        uint32 fresh = 0;
        for (const ObjectHandle mesh : meshes) {
            fresh += IsFresh(mesh) ? 1 : 0;
        }

        return fresh;
    }

    ObjectHandle meshes[CrowdSize];
};

// 켜기 전에는 보통의 스켈레탈 메시와 같다.
TEST(AnimationBudgetSubsystem_DoesNothingUntilEnabled) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    scene.Budget().SetParameters(BudgetScene::Tight());
    for (int frame = 0; frame < 12; ++frame) {
        scene.Run();
        CHECK(scene.CountFreshNow() == CrowdSize);
    }

    const AnimationBudgetStats& stats = scene.Budget().Stats();
    CHECK(!scene.Budget().IsEnabled() && stats.planned == 0 && stats.spentMs == 0.0f);
}

// 예산이 모자라면 일부만 계산하고, 시간은 모두 진행한다. 센 수는 실제로 계산한 수와 같다.
TEST(AnimationBudgetSubsystem_EvaluatesOnlyWhatTheBudgetAllows) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    scene.Enable();
    scene.Run();
    CHECK(scene.CountFreshNow() == CrowdSize);

    uint32 evaluated = 0;
    constexpr int Frames = 40;
    for (int frame = 0; frame < Frames; ++frame) {
        const float before = scene.ClipTime();
        scene.Run();
        const AnimationBudgetStats& stats = scene.Budget().Stats();
        CHECK(stats.planned == CrowdSize && stats.fullRate == 0 && stats.interpolated == 0 &&
              stats.skipping == CrowdSize);
        CHECK(stats.evaluated == scene.CountFreshNow());
        CHECK(Near(stats.spentMs, static_cast<float>(CrowdSize), 1.0e-3f));
        CHECK(Near(stats.workUnitMs, 1.0f, 1.0e-3f) && stats.pressure > 1.0f);
        evaluated += stats.evaluated;
        const float moved = scene.ClipTime() - before;
        CHECK(Near(moved < 0.0f ? moved + 1.0f : moved, static_cast<float>(FrameSeconds), 1.0e-4f));
    }

    CHECK(evaluated > 0 && evaluated < CrowdSize * Frames / 2);

    // 넉넉하면 모두 계산한다.
    AnimationBudgetParameters plenty = BudgetScene::Tight();
    plenty.budgetMs = 100.0f;
    scene.Budget().SetParameters(plenty);
    scene.Run(40);
    CHECK(scene.CountFreshNow() == CrowdSize && scene.Budget().Stats().fullRate == CrowdSize);
}

// 보간하면 매 프레임 조금씩 움직인다.
TEST(AnimationBudgetSubsystem_InterpolatesBetweenEvaluations) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    AnimationBudgetParameters parameters = BudgetScene::Tight();
    parameters.maxInterpolatedComponents = 100;
    scene.Enable(parameters);
    scene.Run(20);
    CHECK(scene.Budget().Stats().interpolated == CrowdSize);
    int moved = 0;
    int held = 0;
    float last = scene.ArmOf(scene.meshes[0]);
    for (int frame = 0; frame < 12; ++frame) {
        scene.Run();
        const float now = scene.ArmOf(scene.meshes[0]);
        moved += now != last ? 1 : 0;
        held += scene.IsFresh(scene.meshes[0]) ? 0 : 1;
        last = now;
    }

    CHECK(moved == 12 && held > 0);
}

// 끄면 그 프레임에 모두 계산하고 줄인 일을 되돌린다. 다시 켜면 처음부터 배분한다.
TEST(AnimationBudgetSubsystem_TurningOffRestoresEverything) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    int reduced = 0;
    for (const ObjectHandle mesh : scene.meshes) {
        REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(c.workReductionChanged.TryAddLambda(
                [&reduced](bool isReduced) noexcept { reduced += isReduced ? 1 : -1; }));
        }));
    }

    scene.Enable();
    scene.Run(60);
    CHECK(reduced == static_cast<int>(CrowdSize));
    CHECK(scene.Budget().Stats().reducedWork == CrowdSize);
    CHECK(scene.CountFreshNow() < CrowdSize);

    scene.Budget().SetEnabled(false);
    // 다음 프레임에 반영한다.
    CHECK(reduced == static_cast<int>(CrowdSize));
    scene.Run();
    CHECK(reduced == 0 && scene.CountFreshNow() == CrowdSize);
    CHECK(scene.Budget().Stats().planned == 0);
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(!c.IsWorkReduced() && c.IsBudgeted() && c.IsPoseVisible());
    }));

    scene.Budget().SetEnabled(true);
    scene.Run();
    CHECK(scene.CountFreshNow() == CrowdSize);
    scene.Run(30);
    CHECK(scene.Budget().Stats().skipping == CrowdSize);
}

// CVar로 끄면 World에서 켜도 일하지 않는다.
TEST(AnimationBudgetSubsystem_ConsoleSwitchTurnsItOff) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    scene.Enable();
    scene.Run(10);
    CHECK(scene.Budget().Stats().skipping == CrowdSize);
    REQUIRE(scene.settings.Assign("animation_budget.enabled", "false"));
    scene.Run();
    CHECK(scene.Budget().IsEnabled() && scene.Budget().Stats().planned == 0);
    CHECK(scene.CountFreshNow() == CrowdSize);
}

// 조종하는 캐릭터는 언제나 매 프레임 계산하고, 나머지는 중요한 것부터 계산한다.
TEST(AnimationBudgetSubsystem_PriorityDecidesWhoIsEvaluated) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    AnimationBudgetPriority priority;
    priority.neverSkip = true;
    REQUIRE(scene.Mesh(scene.meshes[3], [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetBudgetPriority(priority));
        priority.significance = platform::PlatformMath::QuietNaN<float>();
        CHECK(c.SetBudgetPriority(priority).Error() == ErrorCode::InvalidArgument);
        CHECK(c.BudgetPriority().neverSkip && c.BudgetPriority().significance == 0.0f);
    }));
    REQUIRE(scene.Mesh(scene.meshes[5], [&](BudgetedSkeletalMeshComponent& c) noexcept {
        AnimationBudgetPriority important;
        important.significance = 5.0f;
        CHECK(c.SetBudgetPriority(important));
    }));
    scene.Enable();
    scene.Run(40);
    constexpr int Frames = 40;
    int fresh[CrowdSize] = {};
    for (int frame = 0; frame < Frames; ++frame) {
        scene.Run();
        for (usize index = 0; index < CrowdSize; ++index) {
            fresh[index] += scene.IsFresh(scene.meshes[index]) ? 1 : 0;
        }
    }

    CHECK(fresh[3] == Frames);
    for (const usize index : {0, 1, 2, 4}) {
        CHECK(fresh[index] > 0 && fresh[index] < fresh[5]);
    }
}

// 바깥에서 쓴 시간은 다음 배분의 예산에서 뺀다.
TEST(AnimationBudgetSubsystem_ExternalTimeUsesTheBudget) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    AnimationBudgetParameters parameters = BudgetScene::Tight();
    parameters.budgetMs = 10.0f;
    scene.Enable(parameters);
    scene.Run(5);
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 10.0f, 1.0e-2f));
    CHECK(scene.Budget().AddExternalTime(3.0f));
    CHECK(scene.Budget().AddExternalTime(4.0f));
    CHECK(scene.Budget().AddExternalTime(-1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Budget().AddExternalTime(platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    scene.Run();
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 3.0f, 1.0e-2f));
    scene.Run();
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 10.0f, 1.0e-2f));
}

// SetParameters는 CVar보다 먼저이고, 되돌리면 CVar를 쓴다.
TEST(AnimationBudgetSubsystem_ParametersOverrideTheConsole) {
    CrowdScene scene;
    REQUIRE(scene.ready && scene.settings.Assign("animation_budget.budget_ms", "4") &&
            scene.settings.Assign("animation_budget.initial_work_unit_ms", "1"));
    scene.Budget().SetEnabled(true);
    scene.Run(3);
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 4.0f, 1.0e-2f));
    scene.Budget().SetParameters(BudgetScene::Tight());
    scene.Run();
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 1.0f, 1.0e-2f));
    scene.Budget().ResetParameters();
    scene.Run();
    CHECK(Near(scene.Budget().Stats().workUnitBudget, 4.0f, 1.0e-2f));
    // 범위를 벗어난 값은 자른다.
    AnimationBudgetParameters wrong = BudgetScene::Tight();
    wrong.budgetMs = -5.0f;
    scene.Budget().SetParameters(wrong);
    scene.Run();
    CHECK(scene.Budget().Stats().workUnitBudget > 0.0f);
}

// 요청하면 이미 정한 step과 상관없이 바로 다음 Tick에 보이고, 움직임을 모션 벡터에 넣지 않는다.
TEST(AnimationBudgetSubsystem_RequestPoseNowShowsTheNextTick) {
    // 가장 드물게 계산하는 것이라, 부탁하지 않으면 바로 다음 프레임에 계산하는 일이 드물다.
    constexpr usize Last = CrowdSize - 1;
    for (const bool interpolates : {false, true}) {
        CrowdScene scene;
        REQUIRE(scene.ready);
        AnimationBudgetParameters parameters = BudgetScene::Tight();
        parameters.maxInterpolatedComponents = interpolates ? 100 : 0;
        scene.Enable(parameters);
        scene.Run(60);
        CHECK(scene.CountFresh(scene.meshes[Last], 20) <= (interpolates ? 8 : 5));
        int requested = 0;
        for (int frame = 0; frame < 20; ++frame) {
            scene.Run();
            if (scene.IsFresh(scene.meshes[Last])) {
                continue;
            }

            REQUIRE(scene.Mesh(scene.meshes[Last], [](BudgetedSkeletalMeshComponent& c) noexcept {
                c.RequestPoseNow();
            }));
            scene.Run();
            CHECK(scene.IsFresh(scene.meshes[Last]) && scene.IsStill());
            ++requested;
        }

        CHECK(requested > 3);
    }
}

// Tick 간격이 있는 메시는 배분기가 고른 프레임에 돌지 않아도 계산을 잃지 않는다(BGD10).
TEST(AnimationBudgetSubsystem_KeepsAnEvaluationForSlowTicks) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle slow = scene.meshes[1];
    REQUIRE(scene.Current().SetTickInterval({slow}, FrameSeconds * 3.5));
    scene.Enable();
    scene.Run(30);
    int changes = 0;
    float last = scene.ArmOf(slow);
    for (int frame = 0; frame < 60; ++frame) {
        scene.Run();
        const float now = scene.ArmOf(slow);
        if (now != last) {
            // 바뀐 pose는 언제나 그 Tick의 시간으로 계산한 것이다.
            CHECK(scene.IsFresh(slow));
            ++changes;
        }

        last = now;
    }

    // 60프레임에 17번쯤 Tick한다. 잃으면 여섯 번쯤만 바뀐다.
    CHECK(changes >= 12);
}

// 꺼진 메시는 배분에서 빠지고, 다시 켜면 바로 계산한다.
TEST(AnimationBudgetSubsystem_DisabledMeshesLeaveThePlan) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    scene.Enable();
    scene.Run(20);
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTickEnabled(false));
    }));
    REQUIRE(scene.Mesh(scene.meshes[1], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetEnabled(false));
    }));
    ObjectHandle owner;
    REQUIRE(scene.Mesh(scene.meshes[2],
                       [&](BudgetedSkeletalMeshComponent& c) noexcept { owner = c.GetOwner(); }));
    REQUIRE(scene.Current().With<Actor>(
        owner, [](Actor& actor) noexcept { CHECK(actor.SetEnabled(false)); }));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == CrowdSize - 3);
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTickEnabled(true));
    }));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == CrowdSize - 2 && scene.IsFresh(scene.meshes[0]));
}

// 등록을 풀면 다음 Tick부터 매 프레임 계산한다. 다시 등록할 수 있다.
TEST(AnimationBudgetSubsystem_RegistersAndUnregisters) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle manual = scene.Add(
        InView, [](BudgetedSkeletalMeshComponent& c) noexcept { c.autoRegister = false; });
    REQUIRE(!manual.IsNull());
    scene.Enable();
    scene.Run(20);
    CHECK(scene.Budget().Stats().planned == CrowdSize && scene.CountFresh(manual, 12) == 12);
    REQUIRE(scene.Mesh(manual, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(!c.IsBudgeted());
        CHECK(scene.Budget().Register(c) && scene.Budget().Register(c));
        CHECK(c.IsBudgeted());
    }));
    scene.Run(20);
    CHECK(scene.Budget().Stats().planned == CrowdSize + 1 && scene.CountFresh(manual, 12) < 12);

    REQUIRE(scene.Mesh(manual, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        scene.Budget().Unregister(c);
        scene.Budget().Unregister(c);
        CHECK(!c.IsBudgeted());
    }));
    CHECK(scene.CountFresh(manual, 12) == 12);
    CHECK(scene.Budget().Stats().planned == CrowdSize);

    // 없앤 것은 스스로 빠진다.
    ObjectHandle owner;
    REQUIRE(scene.Mesh(scene.meshes[0],
                       [&](BudgetedSkeletalMeshComponent& c) noexcept { owner = c.GetOwner(); }));
    REQUIRE(scene.Current().DestroyActor(owner));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == CrowdSize - 1);

    // World에 붙지 않은 것은 받지 않는다.
    BudgetedSkeletalMeshComponent loose(scene.fixture.allocator);
    CHECK(scene.Budget().Register(loose).Error() == ErrorCode::InvalidArgument);
    CHECK(!loose.IsBudgeted());
}

// 등록할 메모리가 없으면 예산 없이 매 프레임 계산한다.
TEST(AnimationBudgetSubsystem_RegisterFailureLeavesTheMeshUnbudgeted) {
    // 자리, 묶음, 배분기의 배열 여섯이 하나씩 실패한다. 실패한 뒤에도 앞의 배열은 늘어나 있으므로
    // 매번 새 World에서 한다.
    constexpr uint32 Allocations = 6;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 20; ++attempt) {
        BudgetScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle mesh = scene.Add(
            InView, [](BudgetedSkeletalMeshComponent& c) noexcept { c.autoRegister = false; });
        REQUIRE(!mesh.IsNull());
        scene.Enable();
        scene.Run();
        bool isRegistered = false;
        REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            scene.fixture.worldAllocator.FailOnAttempt(attempt);
            const Result<void> registered = scene.Budget().Register(c);
            scene.fixture.worldAllocator.DisableFailure();
            isRegistered = registered.IsOk();
            CHECK(isRegistered == c.IsBudgeted());
            if (!isRegistered) {
                CHECK(registered.Error() == ErrorCode::OutOfMemory);
            }
        }));
        if (isRegistered) {
            scene.Run();
            CHECK(scene.Budget().Stats().planned == 1);
            break;
        }

        ++failures;
        CHECK(scene.CountFresh(mesh, 3) == 3 && scene.Budget().Stats().planned == 0);
        // 실패한 등록은 자리를 남기지 않는다.
        REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(scene.Budget().Register(c));
        }));
        scene.Run();
        CHECK(scene.Budget().Stats().planned == 1);
    }

    CHECK(failures >= Allocations);
}

// 배분기 뒤에 다시 켠 메시는 그 프레임부터 바로 움직인다.
TEST(AnimationBudgetSubsystem_ReenabledMeshesDoNotWaitForThePlan) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    scene.Enable();
    scene.Run(20);
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTickEnabled(false));
    }));
    scene.Run(3);
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.IsPoseVisible() && c.SetTickEnabled(true));
    }));
    scene.Run();
    CHECK(scene.IsFresh(scene.meshes[0]));
}

// 멈춘 World에서도 Tick하는 메시는 예산을 쓰지 않는 것처럼 움직이고, 그 시간은 세지 않는다.
TEST(AnimationBudgetSubsystem_PausedWorldsDoNotSpendTheBudget) {
    CrowdScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle menu = scene.Add(InView, [](BudgetedSkeletalMeshComponent& c) noexcept {
        PrimaryTickAccess::Of(c).tickWhenPaused = true;
    });
    REQUIRE(!menu.IsNull());
    scene.Enable();
    scene.Run(40);
    scene.Current().SetPaused(true);
    CHECK(scene.CountFresh(menu, 10) == 10);
    const float held = scene.ArmOf(scene.meshes[0]);
    scene.Run();
    CHECK(scene.ArmOf(scene.meshes[0]) == held);
    scene.Budget().SetEnabled(false);
    scene.Budget().SetEnabled(true);
    scene.Current().SetPaused(false);
    scene.Run();
    CHECK(Near(scene.Budget().Stats().spentMs, static_cast<float>(CrowdSize + 1), 1.0e-3f));
}

// 켠 뒤 매 프레임 하는 배분은 할당하지 않는다. 예산이 없을 때와 할당 수가 같다.
TEST(AnimationBudgetSubsystem_DistributingDoesNotAllocate) {
    CrowdScene scene;
    REQUIRE(scene.ready && scene.Look(scene.AddPlayer(), Vec3d::Zero()));
    REQUIRE(scene.Mesh(scene.meshes[0], [](BudgetedSkeletalMeshComponent& c) noexcept {
        c.autoCalculateSignificance = true;
        c.useOwnerVisibility = true;
    }));
    const auto countAllocations = [&]() noexcept {
        scene.fixture.worldAllocator.DisableFailure();
        scene.Run(20);
        return scene.fixture.worldAllocator.Attempts();
    };
    scene.Run(20);
    const uint64 without = countAllocations();
    scene.Enable();
    scene.Run(40);
    CHECK(countAllocations() <= without);
}

// 전용 서버에는 배분기가 없고 컴포넌트는 그대로 움직인다.
TEST(AnimationBudgetSubsystem_DedicatedServersHaveNone) {
    BudgetScene scene(true);
    REQUIRE(scene.ready);
    CHECK(scene.Current().GetSubsystem<AnimationBudgetSubsystem>() == nullptr);
    const ObjectHandle mesh = scene.Add();
    REQUIRE(!mesh.IsNull());
    scene.Run(3);
    REQUIRE(scene.Mesh(mesh, [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(!c.IsBudgeted() && !c.IsPoseVisible());
        c.RequestPoseNow();
    }));
    scene.Run();
}

} // namespace animation_budget_subsystem_tests_file
} // namespace rocks::test
