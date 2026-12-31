#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellLightingMenu.h"
#include "ShellLightingTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>

// 셸의 조명 굽기 시험이다(Docs/Design/Ignis 14.16.7절): 시작하지 못하는 까닭, 쓰기 잠금을 기다렸다
// 저장, 고친 것을 따라가는 굽기, Tryout 동안 미룸, 굽는 동안의 거부와 취소, 시작 실패의 보고.
namespace shell_light_bake_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;

namespace {

// 기다리는 채로 남는지 보는 프레임 수다.
constexpr uint32 WaitingFrames = 4;

constexpr StringView BusyNotice = "Lighting is being built. Cancel the build to continue.";
constexpr StringView LockNotice =
    "The built lighting is saved when the other process finishes using the project.";
constexpr StringView CompletedNotice = "Lighting build completed";
constexpr StringView CancelledNotice = "Lighting build cancelled";
constexpr StringView FailedNotice = "Lighting build failed";

// World가 알리는 동안에는 결과를 적용할 수 없다. 그때 저장하게 해서 잠금을 쥔 채 멈춘다.
void TickWhileNotifying(void* owner, World&, ObjectHandle, LevelChange) noexcept {
    static_cast<ShellLightBake*>(owner)->Tick();
}

// 진행 중계를 켠다.
struct LightingProgressHub {
    explicit LightingProgressHub(Allocator& allocator) noexcept
        : snapshot(allocator), ready(ProgressHub::Get().Initialize(allocator, {}).IsOk()) {
    }

    ~LightingProgressHub() {
        if (ready) {
            ProgressHub::Get().Shutdown();
        }
    }

    // 상태 표시줄의 취소처럼 보이는 작업을 하나씩 취소한다. RequestCancelAllTopLevel은 뒤에
    // 시작하는 작업도 취소한다.
    bool CancelShownTasks() noexcept {
        if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
            return false;
        }

        bool cancelled = false;
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.parent == NoProgressTask) {
                cancelled = ProgressHub::Get().RequestCancel(task.id).IsOk() || cancelled;
            }
        }

        return cancelled;
    }

    ProgressSnapshot snapshot;
    uint64 cursor = 0;
    bool ready;
};

} // namespace

TEST(ShellLightBake_OffReasons) {
    LightingScene scene("shell-light-bake-off", "shell-light-bake-off-engine");
    REQUIRE(scene.ready);
    CHECK(scene.bake->OffReason() == LightBakeOffReason::NoLevel);
    scene.bake->Build();
    CHECK(!scene.bake->IsBuilding());
    CHECK(scene.bake->FinishedCount() == 0);
    CHECK(!scene.bake->WarnIfBuilding());

    REQUIRE(scene.OpenDisabledLevel());
    CHECK(scene.bake->OffReason() == LightBakeOffReason::None);
    scene.tryout.inProgress = true;
    CHECK(scene.bake->OffReason() == LightBakeOffReason::Tryout);
    scene.bake->Build();
    CHECK(!scene.bake->IsBuilding());
    scene.tryout.inProgress = false;

    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.bake->OffReason() == LightBakeOffReason::Building);
    CHECK(scene.notices.Count() == 0);

    // 까닭마다 다른 툴팁이다.
    constexpr LightBakeOffReason Reasons[] = {
        LightBakeOffReason::None, LightBakeOffReason::NoLevel, LightBakeOffReason::ReadOnlyLevel,
        LightBakeOffReason::Building, LightBakeOffReason::Tryout};
    for (usize index = 0; index < sizeof(Reasons) / sizeof(Reasons[0]); ++index) {
        const Text text = ShellLightingMenu::BuildToolTip(Reasons[index]);
        CHECK(!text.SourcePattern().IsEmpty());
        for (usize other = 0; other < index; ++other) {
            CHECK(ShellLightingMenu::BuildToolTip(Reasons[other]).SourcePattern() !=
                  text.SourcePattern());
        }
    }
}

// 다른 프로세스가 프로젝트를 쓰는 동안 기다렸다가 저장한다. 알림은 한 번이다.
TEST(ShellLightBake_WaitsForWriteLock) {
    LightingScene scene("shell-light-bake-lock", "shell-light-bake-lock-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    AssetDatabaseLock other;
    REQUIRE(other.Acquire(scene.base.session.Layout(), 0));

    scene.bake->Build();
    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        scene.bake->Tick();
    }

    CHECK(scene.bake->IsBuilding());
    CHECK(scene.notices.Count() == 1);
    CHECK(scene.notices.Last() == LockNotice);
    CHECK(!scene.results->StatusText().SourcePattern().IsEmpty());

    other.Release();
    REQUIRE(scene.Finish());
    CHECK(scene.bake->FinishedCount() == 1);
    CHECK(scene.base.session.WriteDepth() == 0);
    CHECK(scene.notices.Last() == CompletedNotice);
    // IGN027은 이 레벨의 구운 조명이 꺼져 있다는 Info다.
    CHECK(scene.HasResult("IGN027"));
    CHECK(scene.results->ProblemCount() == 0);
    CHECK(scene.results->StatusText().SourcePattern().IsEmpty());
}

TEST(ShellLightBake_HoldsDuringTryout) {
    LightingScene scene("shell-light-bake-tryout", "shell-light-bake-tryout-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    scene.tryout.inProgress = true;
    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        scene.bake->Tick();
        CHECK(scene.base.session.WriteDepth() == 0);
    }

    CHECK(scene.bake->IsBuilding());
    scene.tryout.inProgress = false;
    REQUIRE(scene.Finish());
    CHECK(scene.notices.Last() == CompletedNotice);
}

// 고친 것을 따라가는 굽기는 장면을 프레임마다 조금씩 읽는다. Tryout 중에는 읽지도 저장하지도
// 않는다.
TEST(ShellLightBake_FollowsEdits) {
    LightingScene scene("shell-light-bake-follow", "shell-light-bake-follow-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.preferences.SetFollowsEdits(true);
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.bake->Session().State() == LightBakeState::Extracting);
    scene.tryout.inProgress = true;
    // 읽던 것은 멈추고, Tryout이 끝날 때까지 기다린다.
    const auto isWaiting = [&scene]() noexcept {
        return scene.bake->Session().EditStatus().state == LightBakeEditState::Waiting;
    };
    while (scene.bake->IsBuilding() && !isWaiting()) {
        scene.bake->Tick();
        platform::SleepFor(1);
    }

    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        scene.bake->Tick();
        CHECK(isWaiting());
        CHECK(scene.base.session.WriteDepth() == 0);
    }

    REQUIRE(scene.bake->IsBuilding());
    scene.tryout.inProgress = false;
    scene.FinishFollowing();
    CHECK(scene.notices.Last() == CompletedNotice);
    CHECK(scene.HasResult("IGN027"));
    CHECK(scene.results->ProblemCount() == 0);

    // 문서를 거치지 않은 편집을 알려도 고친 장면으로 끝난다.
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    scene.bake->NoteEdited();
    scene.FinishFollowing();
    CHECK(scene.notices.Last() == CompletedNotice);

    // 미리보기가 꺼져 있으면 따라가지 않는다.
    scene.preferences.SetShowsPreview(false);
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.bake->Session().State() != LightBakeState::Extracting);
    CHECK(scene.bake->Session().EditStatus().state == LightBakeEditState::Off);
    REQUIRE(scene.Finish());
}

// 문서를 거치지 않은 편집도 알려 주면, 읽던 것을 멈추고 더 고치지 않기를 기다린다.
TEST(ShellLightBake_NotedEditsRestartReading) {
    // 시험이 도는 동안 끝나지 않는 대기다.
    constexpr uint32 LongDelay = 3'600'000;
    LightingScene scene("shell-light-bake-noted", "shell-light-bake-noted-engine", true, LongDelay);
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.preferences.SetFollowsEdits(true);
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.bake->Session().EditStatus().state != LightBakeEditState::Waiting);
    scene.bake->NoteEdited();
    const auto isWaiting = [&scene]() noexcept {
        return scene.bake->Session().EditStatus().state == LightBakeEditState::Waiting;
    };
    while (scene.bake->IsBuilding() && !isWaiting()) {
        scene.bake->Tick();
        platform::SleepFor(1);
    }

    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        scene.bake->Tick();
        CHECK(isWaiting());
    }

    REQUIRE(scene.bake->IsBuilding());
    scene.bake->Cancel();
    scene.FinishFollowing();
    CHECK(scene.notices.Last() == CancelledNotice);
}

// 굽는 동안 막힌 일은 까닭을 알린다. 취소하면 저장하지 않고 끝난다.
TEST(ShellLightBake_WarnsAndCancels) {
    LightingScene scene("shell-light-bake-cancel", "shell-light-bake-cancel-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.bake->WarnIfBuilding());
    CHECK(scene.notices.Last() == BusyNotice);

    // 취소는 Tryout 중에도 끝난다.
    scene.tryout.inProgress = true;
    scene.bake->Cancel();
    REQUIRE(scene.Finish());
    CHECK(scene.notices.Last() == CancelledNotice);
    CHECK(scene.results->ProblemCount() == 0);
    CHECK(!scene.bake->WarnIfBuilding());
    CHECK(scene.bake->FinishedCount() == 1);

    // 굽는 중에 부수어도 끝난다.
    scene.tryout.inProgress = false;
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    scene.bake.Reset();
    CHECK(scene.base.session.WriteDepth() == 0);
}

// 상태 표시줄의 취소는 진행 작업으로 온다. 저장하다가 Tryout으로 멈춘 굽기도 끝난다.
TEST(ShellLightBake_CancelsThroughProgress) {
    SystemAllocator allocator;
    LightingProgressHub hub(allocator);
    REQUIRE(hub.ready);
    LightingScene scene("shell-light-bake-token", "shell-light-bake-token-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    World& world = *scene.levels->GetWorld();
    REQUIRE(world.AddLevelListener(&TickWhileNotifying, scene.bake.Get()));
    CHECK(world.SetLevelLightingData(world.MainLevel(), FixedId(LightingDataId)));
    REQUIRE(world.RemoveLevelListener(&TickWhileNotifying, scene.bake.Get()));
    REQUIRE(scene.bake->IsBuilding());
    CHECK(scene.base.session.WriteDepth() == 1);
    scene.tryout.inProgress = true;
    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        scene.bake->Tick();
    }

    CHECK(scene.bake->IsBuilding());
    REQUIRE(hub.CancelShownTasks());
    REQUIRE(scene.Finish());
    CHECK(scene.base.session.WriteDepth() == 0);
    scene.tryout.inProgress = false;

    // 취소한 굽기는 잠금을 기다리지 않는다.
    AssetDatabaseLock other;
    REQUIRE(other.Acquire(scene.base.session.Layout(), 0));
    scene.bake->Build();
    REQUIRE(scene.bake->IsBuilding());
    REQUIRE(hub.CancelShownTasks());
    REQUIRE(scene.Finish());
    CHECK(scene.notices.Last() == CancelledNotice);
    CHECK(scene.bake->FailedTask() == NoProgressTask);
    CHECK(scene.bake->FinishedCount() == 2);
}

// 굽기에 필요한 파일이 없으면 시작하지 않고 결과와 알림으로 말한다.
TEST(ShellLightBake_ReportsStartFailure) {
    LightingScene scene("shell-light-bake-failed", "shell-light-bake-failed-engine", false);
    REQUIRE(scene.ready);
    REQUIRE(scene.OpenDisabledLevel());
    scene.bake->Build();
    CHECK(!scene.bake->IsBuilding());
    CHECK(scene.bake->FinishedCount() == 1);
    CHECK(scene.notices.Last() == FailedNotice);
    REQUIRE(scene.results->Count() == 1);
    CHECK(scene.results->At(0).severity == MessageLogSeverity::Error);
    CHECK(scene.results->ProblemCount() == 1);
}

} // namespace shell_light_bake_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
