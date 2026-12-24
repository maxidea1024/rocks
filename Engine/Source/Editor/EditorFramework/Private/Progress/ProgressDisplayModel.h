#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Progress/ProgressSnapshot.h>

namespace rocks::editor {

// Background 작업이 상태 표시줄에 보이기까지의 시간이다(Docs/Design/RocksStrata 28장 STD100 — UE
// SStatusBar NotificationDelay 3초, 짧은 작업이 깜빡이지 않게).
inline constexpr uint64 StatusBarProgressDelayNanoseconds = 3'000'000'000;

// 상태 표시줄 진행 영역에 보일 요약이다(28장 STD100).
struct StatusBarProgressSummary {
    bool visible = false;
    // 미완 작업이 모두 Indeterminate면 참이다(막대는 marquee).
    bool marquee = false;
    // Indeterminate가 아닌 미완 작업 비율의 평균(0–1)이다.
    float fraction = 0.0f;
    // 가장 나중에 시작한 미완 작업의 DisplayMessage 복제다(보이지 않으면 무효 Text).
    Text message;
    // 그 밖의 미완 작업 수다("(+N more)").
    uint32 moreCount = 0;
};

// 진행 영역 펼침 목록의 한 줄이다(28장 28.5절 4 — 살아 있는 최상위 Background 작업, 시작 순).
struct BackgroundTaskRow {
    ProgressTaskId id = NoProgressTask;
    Text title;
    // DisplayMessage 복제다. 제목으로 대체된 문구면 비었다(줄에 제목이 이미 있다).
    Text message;
    // Indeterminate면 참이다(막대는 marquee).
    bool marquee = false;
    float fraction = 0.0f;
    bool cancellable = false;
    bool cancelRequested = false;
};

// 진행 창의 한 작업이다(28장 STD102 — 자기 modal 지연을 넘긴 최상위 Blocking 작업, 시작 순).
struct ProgressWindowItem {
    ProgressTaskId id = NoProgressTask;
    // DisplayMessage 복제다(UE SSlowTaskWidget 주 글 — 문구가 없으면 제목).
    Text message;
    bool marquee = false;
    float fraction = 0.0f;
    // 첫 살아 있는 하위 작업이다(UE MaxNumSecondaryBars 1 — 없으면 hasSecondary 거짓).
    bool hasSecondary = false;
    Text secondaryMessage;
    bool secondaryMarquee = false;
    float secondaryFraction = 0.0f;
    bool cancellable = false;
    bool cancelRequested = false;
};

// 비율(0–1)을 화면에 쓸 정수 백분율로 내린다. 끝나기 전에 반올림으로 100%가 보이지 않게 버린다(UE와
// 같다). 곱셈은 float다 — double로 넓혀 곱하면 0.7f가 69.99…로 남아 69가 된다.
//
// 사용 예:
//   WholeProgressPercent(0.7f);    // 70
//   WholeProgressPercent(0.999f);  // 99
constexpr int32 WholeProgressPercent(float fraction) noexcept {
    return static_cast<int32>(fraction * 100.0f);
}

// 알림으로 남길 실패 끝이다(28장 STD101).
struct ProgressFailureNotice {
    // 끝난 작업이다(셸이 Show Message Log를 고를 때 본다 — ScriptRuntime 37-EI6f4d.ko.md d3-D3).
    ProgressTaskId task = NoProgressTask;
    Text title;
    // Finish의 사유다(없으면 무효 Text — 보이는 쪽이 outcome 이름을 쓴다).
    Text detail;
    ProgressOutcome outcome = ProgressOutcome::Failed;
};

// 진행 스냅샷을 셸 표시로 옮기는 순수 로직이다(28장 STD99 — 시각은 스냅샷의 hub 시계라 시험이
// 손으로 만든 스냅샷으로 정할 수 있다). 최상위 작업만 다룬다(하위 작업 비율은 부모 비율에 이미
// 섞였다). UI 스레드에서만 쓴다.
//
// 사용 예:
//   ProgressDisplayModel model(allocator);
//   if (ProgressHub::Get().Snapshot(snapshot, cursor)) {
//       (void)model.Update(snapshot);
//       area.Apply(model.StatusBar());
//       for (const ProgressFailureNotice& failure : model.Failures()) { Notify(failure); }
//   }
class ProgressDisplayModel {
public:
    explicit ProgressDisplayModel(Allocator& allocator) noexcept;

    ProgressDisplayModel(const ProgressDisplayModel&) = delete;
    ProgressDisplayModel& operator=(const ProgressDisplayModel&) = delete;

    // snapshot을 반영한다: 사건으로 실패 끝을 모으고 상태 표시줄 요약·진행 창 작업을 다시 만든다.
    // 사건이 유실됐으면 Warning이다(실패를 놓쳤을 수 있다). 오류: 할당 실패(그 작업의 실패 알림을
    // 잃을 수 있다 — Warning을 남긴다, 요약은 그래도 만든다).
    Result<void> Update(const ProgressSnapshot& snapshot) noexcept;

    const StatusBarProgressSummary& StatusBar() const noexcept {
        return statusBar_;
    }

    // 살아 있는 최상위 Background 작업 줄이다(시작 순 — 지연과 상관없이 모두).
    Span<const BackgroundTaskRow> BackgroundTasks() const noexcept {
        return {backgroundTasks_.Data(), backgroundTasks_.Size()};
    }

    // 진행 창 작업이다(시작 순 — 한 번 들어간 작업은 끝날 때까지 남는다). 비면 창을 닫는다.
    Span<const ProgressWindowItem> WindowItems() const noexcept {
        return {windowItems_.Data(), windowItems_.Size()};
    }

    // 이번 Update에서 끝난 실패다(다음 Update가 비운다).
    Span<const ProgressFailureNotice> Failures() const noexcept {
        return {failures_.Data(), failures_.Size()};
    }

    // 살아 있는 최상위 Background·Blocking 작업이 있는지다(셸이 그동안 프레임을 자주 돈다).
    bool HasLiveTasks() const noexcept {
        return hasLiveTasks_;
    }

    // 실패 알림을 위해 기억하는 최상위 작업 수다(시험).
    usize TrackedCount() const noexcept {
        return tracked_.Size();
    }

private:
    struct TrackedTask {
        ProgressTaskId id = NoProgressTask;
        Text title;
    };

    usize FindTracked(ProgressTaskId id) const noexcept;
    Result<void> Track(ProgressTaskId id, const Text& title) noexcept;
    Result<void> ApplyEvent(const ProgressEvent& event) noexcept;
    // 사건 없이 처음 보는 최상위 작업(소비자보다 먼저 시작)을 기억하고, 스냅샷에서 사라진 작업
    // (끝 사건 유실)을 잊는다.
    Result<void> SyncTracked(const ProgressSnapshot& snapshot) noexcept;
    void SummarizeStatusBar(const ProgressSnapshot& snapshot) noexcept;
    // 진행 창 작업을 다시 만든다(28.5절 2 — 들어간 작업 표도 살아 있는 항목으로 줄인다).
    void SummarizeWindow(const ProgressSnapshot& snapshot) noexcept;

    Array<TrackedTask> tracked_;
    Array<ProgressFailureNotice> failures_;
    Array<BackgroundTaskRow> backgroundTasks_;
    Array<ProgressWindowItem> windowItems_;
    // 진행 창에 들어간 작업이다(지연이 다시 계산돼도 빠지지 않게 — 시작 순).
    Array<ProgressTaskId> windowEntered_;
    StatusBarProgressSummary statusBar_;
    bool hasLiveTasks_ = false;
};

} // namespace rocks::editor
