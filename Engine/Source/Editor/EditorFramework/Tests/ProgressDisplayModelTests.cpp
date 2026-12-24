#include "../Private/Progress/ProgressDisplayModel.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셸 진행 표시 모델 시험이다(Docs/Design/RocksStrata/28-ProgressAndElementTree.ko.md 28.6절 ST5f1):
// 손으로 만든 스냅샷으로 상태 표시줄 지연·"+N more"·평균 비율·marquee·하위 작업과 Hidden 무시,
// 실패 끝(Failed·Abandoned만, 최상위만) 알림 목록, 펼침 목록 줄(ST5f2), 진행 창 항목(ST5f3)을 본다.
// 진짜 hub 연결은 셸 self-test가 본다.

namespace progress_display_model_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 지연을 넘긴 시각과 넘기지 않은 시각이다(작업은 0에 시작한다).
constexpr uint64 AfterDelay = StatusBarProgressDelayNanoseconds;
constexpr uint64 BeforeDelay = StatusBarProgressDelayNanoseconds - 1;
// 진행 창 지연 1초다(나노초).
constexpr uint64 OneSecond = 1'000'000'000;

struct TaskSpec {
    ProgressTaskId id = NoProgressTask;
    ProgressTaskId parent = NoProgressTask;
    StringView title;
    ProgressPresentation presentation = ProgressPresentation::Background;
    ProgressShape shape = ProgressShape::Fraction;
    double fraction = 0.0;
    uint64 start = 0;
    bool cancellable = false;
    bool cancelRequested = false;
    StringView taskMessage = {};
    double modalDelay = DefaultModalProgressDelay;
};

void AddTask(ProgressSnapshot& snapshot, const TaskSpec& spec) noexcept {
    ProgressTaskView view;
    view.id = spec.id;
    view.parent = spec.parent;
    view.title = Text::FromValue(spec.title);
    view.presentation = spec.presentation;
    view.shape = spec.shape;
    view.fraction = spec.fraction;
    view.startNanoseconds = spec.start;
    view.cancellable = spec.cancellable;
    view.cancelRequested = spec.cancelRequested;
    view.modalDelaySeconds = spec.modalDelay;
    if (!spec.taskMessage.IsEmpty()) {
        view.taskMessage = Text::FromValue(spec.taskMessage);
    }

    REQUIRE(snapshot.tasks.TryPushBack(Move(view)).IsOk());
}

void AddBegin(ProgressSnapshot& snapshot, ProgressTaskId id, ProgressTaskId parent,
              StringView title, ProgressPresentation presentation) noexcept {
    ProgressEvent event;
    event.kind = ProgressEventKind::Begin;
    event.id = id;
    event.parent = parent;
    event.title = Text::FromValue(title);
    event.presentation = presentation;
    REQUIRE(snapshot.events.TryPushBack(Move(event)).IsOk());
}

void AddEnd(ProgressSnapshot& snapshot, ProgressTaskId id, ProgressOutcome outcome,
            StringView detail = {}) noexcept {
    ProgressEvent event;
    event.kind = ProgressEventKind::End;
    event.id = id;
    event.outcome = outcome;
    if (!detail.IsEmpty()) {
        event.detail = Text::FromValue(detail);
    }

    REQUIRE(snapshot.events.TryPushBack(Move(event)).IsOk());
}

// 다음 스냅샷을 위해 비운다(소비자가 같은 객체를 다시 쓰는 것과 같다).
void Reset(ProgressSnapshot& snapshot, uint64 taken) noexcept {
    snapshot.tasks.Clear();
    snapshot.events.Clear();
    snapshot.lostEvents = 0;
    snapshot.takenNanoseconds = taken;
}

} // namespace

TEST(ProgressDisplayModel_StatusBarWaitsForDelay) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    Reset(snapshot, BeforeDelay);
    AddTask(snapshot, {.id = 1, .title = "Cooking", .fraction = 0.25});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(!model.StatusBar().visible);
    CHECK(model.HasLiveTasks());

    Reset(snapshot, AfterDelay);
    AddTask(snapshot, {.id = 1, .title = "Cooking", .fraction = 0.25});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.StatusBar().visible);
    CHECK(!model.StatusBar().marquee);
    CHECK(model.StatusBar().fraction == 0.25f);
    CHECK(model.StatusBar().message.SourcePattern() == "Cooking");
    CHECK(model.StatusBar().moreCount == 0);
}

TEST(ProgressDisplayModel_StatusBarSummarizesTopLevelBackground) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    Reset(snapshot, AfterDelay);
    // 하나만 지연을 넘겨도 보인다. 글은 가장 나중에 시작한 작업, 비율은 정해진 작업의 평균이다.
    AddTask(snapshot, {.id = 1, .title = "Cooking", .fraction = 0.2});
    AddTask(snapshot, {.id = 2, .parent = 1, .title = "Child", .fraction = 0.9});
    AddTask(snapshot, {.id = 3, .title = "Hidden", .presentation = ProgressPresentation::Hidden});
    AddTask(snapshot, {.id = 4, .title = "Modal", .presentation = ProgressPresentation::Blocking});
    AddTask(snapshot, {.id = 5, .title = "Waiting", .shape = ProgressShape::Indeterminate});
    AddTask(snapshot, {.id = 6, .title = "Importing", .fraction = 0.6, .start = AfterDelay});
    REQUIRE(model.Update(snapshot).IsOk());
    const StatusBarProgressSummary& summary = model.StatusBar();
    CHECK(summary.visible);
    CHECK(summary.message.SourcePattern() == "Importing");
    CHECK(summary.moreCount == 2);
    CHECK(summary.fraction > 0.39f && summary.fraction < 0.41f);
    CHECK(!summary.marquee);
}

TEST(ProgressDisplayModel_StatusBarMarqueeWhenAllIndeterminate) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    Reset(snapshot, AfterDelay);
    AddTask(snapshot, {.id = 1, .title = "Scanning", .shape = ProgressShape::Indeterminate});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.StatusBar().visible);
    CHECK(model.StatusBar().marquee);

    // 보일 작업이 없으면 접힌다(Blocking·Hidden은 상태 표시줄이 아니다).
    Reset(snapshot, AfterDelay);
    AddTask(snapshot, {.id = 2, .title = "Modal", .presentation = ProgressPresentation::Blocking});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(!model.StatusBar().visible);
    CHECK(model.HasLiveTasks());
    Reset(snapshot, AfterDelay);
    AddTask(snapshot, {.id = 3, .title = "Hidden", .presentation = ProgressPresentation::Hidden});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(!model.StatusBar().visible);
    CHECK(!model.HasLiveTasks());
}

TEST(ProgressDisplayModel_BackgroundTasksListTopLevelBackgroundBeforeDelay) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    // 펼침 목록 줄은 지연과 무관하다(영역이 접혀 있으면 목록도 열 수 없다). 하위·Hidden·Blocking은
    // 줄이 아니다.
    Reset(snapshot, BeforeDelay);
    AddTask(snapshot, {.id = 1, .title = "Cooking", .fraction = 0.5, .cancellable = true});
    AddTask(snapshot, {.id = 2, .parent = 1, .title = "Child"});
    AddTask(snapshot, {.id = 3, .title = "Hidden", .presentation = ProgressPresentation::Hidden});
    AddTask(snapshot, {.id = 4, .title = "Modal", .presentation = ProgressPresentation::Blocking});
    AddTask(snapshot, {.id = 5,
                       .title = "Scanning",
                       .shape = ProgressShape::Indeterminate,
                       .cancellable = true,
                       .cancelRequested = true,
                       .taskMessage = "Reading files"});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(!model.StatusBar().visible);
    const Span<const BackgroundTaskRow> rows = model.BackgroundTasks();
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].id == 1);
    CHECK(rows[0].title.SourcePattern() == "Cooking");
    CHECK(!rows[0].marquee);
    CHECK(rows[0].fraction == 0.5f);
    CHECK(rows[0].cancellable);
    CHECK(!rows[0].cancelRequested);
    CHECK(rows[1].id == 5);
    CHECK(rows[1].marquee);
    CHECK(rows[1].cancelRequested);
    CHECK(rows[1].message.SourcePattern() == "Reading files");
    // 문구 없는 작업은 줄 문구가 비었다(제목만 보인다).
    CHECK(!rows[0].message.IsValid());

    // 작업이 끝나면 줄도 빠진다.
    Reset(snapshot, AfterDelay);
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.BackgroundTasks().Size() == 0);
}

TEST(ProgressDisplayModel_FailuresAreTopLevelFailedOrAbandoned) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    Reset(snapshot, 0);
    AddBegin(snapshot, 1, NoProgressTask, "Cook", ProgressPresentation::Background);
    AddBegin(snapshot, 2, NoProgressTask, "Save", ProgressPresentation::Blocking);
    AddBegin(snapshot, 3, NoProgressTask, "Import", ProgressPresentation::Background);
    AddBegin(snapshot, 4, NoProgressTask, "Probe", ProgressPresentation::Hidden);
    AddBegin(snapshot, 5, 1, "Child", ProgressPresentation::Background);
    AddBegin(snapshot, 6, NoProgressTask, "Copy", ProgressPresentation::Background);
    AddEnd(snapshot, 5, ProgressOutcome::Failed);
    AddEnd(snapshot, 1, ProgressOutcome::Failed, "Disk full");
    AddEnd(snapshot, 2, ProgressOutcome::Abandoned);
    AddEnd(snapshot, 3, ProgressOutcome::Succeeded);
    AddEnd(snapshot, 4, ProgressOutcome::Failed);
    AddEnd(snapshot, 6, ProgressOutcome::Cancelled);
    REQUIRE(model.Update(snapshot).IsOk());
    const Span<const ProgressFailureNotice> failures = model.Failures();
    REQUIRE(failures.Size() == 2);
    CHECK(failures[0].task == 1);
    CHECK(failures[1].task == 2);
    CHECK(failures[0].title.SourcePattern() == "Cook");
    CHECK(failures[0].detail.SourcePattern() == "Disk full");
    CHECK(failures[0].outcome == ProgressOutcome::Failed);
    CHECK(failures[1].title.SourcePattern() == "Save");
    CHECK(!failures[1].detail.IsValid());
    CHECK(failures[1].outcome == ProgressOutcome::Abandoned);
    CHECK(model.TrackedCount() == 0);

    // 다음 Update는 실패 목록을 비운다.
    Reset(snapshot, 0);
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.Failures().Size() == 0);
}

TEST(ProgressDisplayModel_TaskSeenBeforeEventsStillReportsFailure) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    // 소비자보다 먼저 시작한 작업은 Begin 사건 없이 행으로만 보인다.
    Reset(snapshot, 0);
    AddTask(snapshot, {.id = 7, .title = "Early"});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.TrackedCount() == 1);

    Reset(snapshot, 0);
    AddEnd(snapshot, 7, ProgressOutcome::Failed);
    REQUIRE(model.Update(snapshot).IsOk());
    REQUIRE(model.Failures().Size() == 1);
    CHECK(model.Failures()[0].title.SourcePattern() == "Early");
    CHECK(model.TrackedCount() == 0);
}

TEST(ProgressDisplayModel_LostEndForgetsTask) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    Reset(snapshot, 0);
    AddTask(snapshot, {.id = 8, .title = "Lost"});
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.TrackedCount() == 1);

    // 끝 사건이 고리에서 넘쳐 사라지면(유실 Warning) 행이 없는 작업을 잊는다.
    Reset(snapshot, 0);
    snapshot.lostEvents = 1;
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.TrackedCount() == 0);
    CHECK(model.Failures().Size() == 0);
}

TEST(ProgressDisplayModel_WindowItemsWaitForOwnModalDelay) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    // 진행 창은 최상위 Blocking 작업이 자기 지연을 넘긴 뒤다(Background·Hidden·하위 작업은 아님).
    const auto addTasks = [&snapshot]() noexcept {
        AddTask(snapshot, {.id = 1,
                           .title = "Saving",
                           .presentation = ProgressPresentation::Blocking,
                           .fraction = 0.25,
                           .cancellable = true,
                           .taskMessage = "Saving packages",
                           .modalDelay = 1.0});
        AddTask(snapshot, {.id = 2, .title = "Cooking"});
        AddTask(snapshot, {.id = 3,
                           .parent = 1,
                           .title = "Writing",
                           .presentation = ProgressPresentation::Blocking,
                           .fraction = 0.5});
        AddTask(snapshot, {.id = 4,
                           .parent = 1,
                           .title = "Second child",
                           .presentation = ProgressPresentation::Blocking});
    };
    Reset(snapshot, OneSecond - 1);
    addTasks();
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.WindowItems().Size() == 0);
    CHECK(model.HasLiveTasks());

    Reset(snapshot, OneSecond);
    addTasks();
    REQUIRE(model.Update(snapshot).IsOk());
    REQUIRE(model.WindowItems().Size() == 1);
    const ProgressWindowItem& item = model.WindowItems()[0];
    CHECK(item.id == 1);
    CHECK(item.message.SourcePattern() == "Saving packages");
    CHECK(!item.marquee);
    CHECK(item.fraction == 0.25f);
    CHECK(item.cancellable && !item.cancelRequested);
    // 보조 막대는 시작 순 첫 하위 작업 하나다(UE MaxNumSecondaryBars 1).
    CHECK(item.hasSecondary);
    CHECK(item.secondaryMessage.SourcePattern() == "Writing");
    CHECK(item.secondaryFraction == 0.5f);

    // 한 번 들어간 작업은 시각이 되돌아가도 남는다(깜빡이지 않게).
    Reset(snapshot, 0);
    addTasks();
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.WindowItems().Size() == 1);

    // 끝나면 빠지고, 같은 id가 다시 와도 지연을 다시 잰다.
    Reset(snapshot, OneSecond);
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.WindowItems().Size() == 0);
    Reset(snapshot, 0);
    addTasks();
    REQUIRE(model.Update(snapshot).IsOk());
    CHECK(model.WindowItems().Size() == 0);
}

TEST(ProgressDisplayModel_WindowItemsWithoutDelayOrChild) {
    SystemAllocator allocator;
    ProgressDisplayModel model(allocator);
    ProgressSnapshot snapshot(allocator);
    // 지연 0(과 음수)은 바로 들어간다. 하위 작업이 없으면 보조 막대가 없다. 취소 요청은 옮겨진다.
    Reset(snapshot, 0);
    AddTask(snapshot, {.id = 1,
                       .title = "Loading",
                       .presentation = ProgressPresentation::Blocking,
                       .shape = ProgressShape::Indeterminate,
                       .cancellable = true,
                       .cancelRequested = true,
                       .modalDelay = 0.0});
    AddTask(snapshot, {.id = 2,
                       .title = "Building",
                       .presentation = ProgressPresentation::Blocking,
                       .start = 0,
                       .modalDelay = -1.0});
    REQUIRE(model.Update(snapshot).IsOk());
    REQUIRE(model.WindowItems().Size() == 2);
    CHECK(model.WindowItems()[0].id == 1);
    CHECK(model.WindowItems()[0].marquee);
    CHECK(model.WindowItems()[0].message.SourcePattern() == "Loading");
    CHECK(!model.WindowItems()[0].hasSecondary);
    CHECK(model.WindowItems()[0].cancelRequested);
    CHECK(model.WindowItems()[1].id == 2);
    CHECK(!model.WindowItems()[1].cancellable);
    // 상태 표시줄 줄과 요약에는 들어가지 않는다.
    CHECK(model.BackgroundTasks().Size() == 0);
    CHECK(!model.StatusBar().visible);
}

// 진행 창 백분율은 끝나기 전에 100이 되지 않고, 10분의 n은 float 오차로 1 낮아지지 않는다.
TEST(ProgressDisplayModel_WholePercentTruncates) {
    for (int32 tenth = 0; tenth <= 10; ++tenth) {
        CHECK(WholeProgressPercent(static_cast<float>(tenth) / 10.0f) == tenth * 10);
    }

    CHECK(WholeProgressPercent(0.999f) == 99);
    CHECK(WholeProgressPercent(0.009f) == 0);
}

} // namespace progress_display_model_tests_file
