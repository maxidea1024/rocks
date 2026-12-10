#pragma once

#include "../Progress/ProgressDisplayModel.h"
#include "../Text/ShellTexts.h"
#include "ProgressWindowView.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <Progress/ProgressSnapshot.h>
#include <UiCore/ModalWindowService.h>

namespace rocks::ui {
class NotificationItem;
class TextShaper;
class UiWindowSet;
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
// 표시줄 진행 영역(STD100)·실패 알림(STD101)·진행 창(STD102)에 옮긴다. 실패 알림은 사람이 Dismiss로
// 닫을 때까지 남는다(UE bKeepOpenOnFailure). UI 스레드에서만 쓰고, 상태 표시줄·알림 서비스보다 먼저
// 부서진다.
//
// 사용 예(셸 프레임 — 백그라운드 갱신):
//   ShellProgress progress(allocator, notifications, texts, content.progress.Get());
//   (void)progress.Initialize();
//   windows.SetBackgroundUpdate(... return progress.Pull(); ...);
//   progress.AttachWindows(windows, shaper, content.progressWindowStyle);
//   windows.SetFrameUpdate(... progress.SyncWindow(); ...);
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

    // 진행 창(28장 STD102)을 열 창 집합과 모양을 달고, 이 스레드(UI 스레드)를 hub UI 펌프로
    // 등록한다(STD103 — 막는 작업의 진행 보고가 PumpUi를 부른다). 등록 실패는 Warning이고 UI
    // 스레드의 막는 작업은 진행 창이 보이지 않는다. 창 집합을 부수기 전에 DetachWindows를 부른다.
    void AttachWindows(ui::UiWindowSet& windows, SharedPtr<ui::TextShaper> shaper,
                       const ProgressWindowStyle& style) noexcept;
    // UI 펌프를 풀고 열린 진행 창을 닫고 창 집합을 뗀다.
    void DetachWindows() noexcept;

    // hub UI 펌프다(28.5절 6): 스냅샷을 당기고 창 집합의 모달 프레임을 한 번 돈다(프레임 갱신이
    // 진행 창을 열고, 진행 창이 없으면 그리지 않는다). 모달 프레임 오류는 처음 한 번 Warning이다.
    // self-test가 hub 간격(시계) 대신 직접 부른다.
    void PumpUi() noexcept;
    static void PumpFromHub(void* context) noexcept;

    // hub UI 펌프로 등록돼 있는지다(self-test).
    bool IsUiPumpAttached() const noexcept {
        return uiPumpAttached_;
    }

    // 진행 창을 모델 작업에 맞춰 열고·고치고·닫는다(28.5절 5 — 창 집합의 프레임 갱신, Pull 뒤).
    // 주 창에 끌기가 있으면 열기를 미루고(Debug), 열 때 주 창 팝업을 닫는다. 창을 만들지 못하면
    // Warning이고 다음 프레임에 다시 해 본다(같은 오류는 한 번만 알린다).
    void SyncWindow() noexcept;

    // 열린 진행 창 내용과 모달 창 번호다(self-test — 닫혀 있으면 null·0).
    ProgressWindowView* OpenedWindow() const noexcept {
        return window_.Get();
    }

    ui::ModalWindowId WindowId() const noexcept {
        return windowId_;
    }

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
    Result<void> OpenWindow(Span<const ProgressWindowItem> items) noexcept;
    void CloseWindow() noexcept;
    // 창 닫기 요청(X·Alt+F4)은 취소할 수 있는 작업을 모두 Cancel한 것과 같다(취소할 작업이 없으면
    // 무시 — STD102).
    void RequestWindowClose() noexcept;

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
    // 진행 창 재료다(AttachWindows 전이면 창을 열지 않는다).
    ui::UiWindowSet* windows_ = nullptr;
    SharedPtr<ui::TextShaper> windowShaper_;
    ProgressWindowStyle windowStyle_;
    SharedPtr<ProgressWindowView> window_;
    ui::ModalWindowId windowId_ = 0;
    // 끌기 때문에 열기를 미뤘다(Debug를 미룸이 시작될 때 한 번만 남긴다).
    bool windowDeferred_ = false;
    bool uiPumpAttached_ = false;
    // 모달 프레임 오류를 알렸다(펌프마다 알리지 않는다).
    bool pumpWarned_ = false;
    // 마지막으로 알린 열기 오류다(같은 오류를 프레임마다 알리지 않는다).
    ErrorCode windowError_ = ErrorCode::None;
};

} // namespace rocks::editor
