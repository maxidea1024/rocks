#pragma once

#include "../Progress/ProgressDisplayModel.h"
#include "../Text/ShellTexts.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <Progress/ProgressSnapshot.h>

namespace rocks::ui {
class NotificationItem;
} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class StatusBarProgressArea;

// "{Task} (+{Count} more)" 서식이다(Docs/Design/RocksStrata 28장 STD100 — UE SStatusBar
// "ProgressBarLabel"). 인자가 있는 서식이라 셸 문자열 표(인자 없이 푼다)가 아니라 Localized
// Text로 만든다.
inline constexpr LocalizedTextDesc ProgressMoreFormatText{ShellTextNamespace, "Progress.MoreFormat",
                                                          "{Task} (+{Count} more)"};

// 셸 진행 소비자다(28장 STD99): 프레임마다 hub 스냅샷을 자기 cursor로 당겨 표시 모델에 넣고 상태
// 표시줄 진행 영역(STD100)과 실패 알림(STD101)에 옮긴다. 실패 알림은 사람이 Dismiss로 닫을 때까지
// 남는다(UE bKeepOpenOnFailure). UI 스레드에서만 쓰고, 상태 표시줄·알림 서비스보다 먼저 부서진다.
//
// 사용 예(셸 프레임 — 백그라운드 갱신):
//   ShellProgress progress(allocator, notifications, texts, content.progress.Get());
//   (void)progress.Initialize();
//   windows.SetBackgroundUpdate(... return progress.Pull(); ...);
class ShellProgress {
public:
    ShellProgress(Allocator& allocator, EditorNotifications& notifications, const ShellTexts& texts,
                  StatusBarProgressArea* statusBar) noexcept;

    // 상태 표시줄 목록 공급을 뗀다(영역이 더 오래 산다).
    ~ShellProgress() noexcept;

    ShellProgress(const ShellProgress&) = delete;
    ShellProgress& operator=(const ShellProgress&) = delete;

    // "+N more" 서식을 만들고 상태 표시줄 펼침 목록에 작업 줄·Cancel을 단다(28.5절 4). 서식이
    // 실패하면 Warning이고 글은 작업 문구만 보인다(오류는 그 오류 — 목록은 그래도 단다).
    Result<void> Initialize() noexcept;

    // 스냅샷을 당겨 상태 표시줄(요약이 바뀐 때만)·실패 알림을 맞춘다(28.5절 3). 살아 있는 최상위
    // Background·Blocking 작업이 있으면 참이다(셸이 유휴 대기를 줄여 막대가 움직인다). hub가 꺼져
    // 있으면 처음 한 번 Warning 뒤 거짓이다.
    bool Pull() noexcept;

    // summary를 상태 표시줄 영역에 옮긴다(Pull이 부른다 — self-test가 지연이 지난 요약을 직접
    // 준다).
    void ApplyStatusBar(const StatusBarProgressSummary& summary) noexcept;

    const ProgressDisplayModel& Model() const noexcept {
        return model_;
    }

    // 지금 남아 있는 실패 알림 수다(self-test — 사라진 알림은 다음 Pull에서 빠진다).
    usize KeptFailureCount() const noexcept {
        return kept_.Size();
    }

    // 남은 실패 알림을 모두 닫는다(self-test 정리 — 사라짐 시간을 기다리지 않는다).
    void DismissAll() noexcept;

private:
    struct KeptFailure {
        uint64 key = 0;
        WeakPtr<ui::NotificationItem> item;
    };

    void Notify(const ProgressFailureNotice& failure) noexcept;
    void Dismiss(uint64 key) noexcept;
    // 펼침 목록 Cancel이다. hub가 거절하면 Warning이다(끝난 작업 StaleHandle 포함 — 목록이 한
    // 프레임 늦은 경우라 다음 Pull이 줄을 뺀다).
    void CancelTask(ProgressTaskId id) noexcept;
    void PruneKept() noexcept;

    Allocator& allocator_;
    EditorNotifications& notifications_;
    const ShellTexts& texts_;
    StatusBarProgressArea* statusBar_;
    ProgressSnapshot snapshot_;
    // 0은 "지금부터"다(ProgressReporting 7.3절).
    uint64 cursor_ = 0;
    ProgressDisplayModel model_;
    // Pull이 마지막으로 상태 표시줄에 옮긴 요약이다(바뀐 때만 옮긴다).
    StatusBarProgressSummary applied_;
    Text moreFormat_;
    Array<KeptFailure> kept_;
    uint64 nextKey_ = 1;
    bool hubWarned_ = false;
};

} // namespace rocks::editor
