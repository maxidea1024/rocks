#pragma once

#include "../Progress/ProgressDisplayModel.h"
#include "ProgressWindowView.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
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

// 셸 진행 소비자다(28장 STD99): 프레임마다 hub 스냅샷을 자기 cursor로 당겨 표시 모델에 넣고 상태
// 표시줄 진행 영역(STD100)·실패 알림(STD101)·진행 창(STD102)에 옮긴다. 실패 알림은 사람이 Dismiss로
// 닫을 때까지 남는다(UE bKeepOpenOnFailure). UI 스레드에서만 쓰고, 상태 표시줄·알림 서비스보다 먼저
// 부서진다.
//
// 사용 예(셸 프레임 — 백그라운드 갱신):
//   ShellProgress progress(allocator, notifications, content.progress.Get());
//   progress.Initialize();
//   windows.SetBackgroundUpdate(... return progress.Pull(); ...);
//   progress.AttachWindows(windows, shaper, content.progressWindowStyle);
//   windows.SetFrameUpdate(... progress.SyncWindow(); ...);
//   windows.SetModalFrameUpdate(... progress.SyncWindow(); ...); // 막는 작업 중 UI 펌프
class ShellProgress {
public:
    // 실패한 작업 id에 맞는 Message Log listing id다(없으면 빈 값 — Show Log를 단다).
    using FailureMessageLogFinder = Delegate<StringView(ProgressTaskId)>;

    ShellProgress(Allocator& allocator, EditorNotifications& notifications,
                  StatusBarProgressArea* statusBar) noexcept;

    // 상태 표시줄 목록 공급을 뗀다(영역이 더 오래 산다 — 더한 영역도).
    ~ShellProgress() noexcept;

    ShellProgress(const ShellProgress&) = delete;
    ShellProgress& operator=(const ShellProgress&) = delete;

    // 상태 표시줄 펼침 목록에 작업 줄·Cancel을 단다(28.5절 4).
    void Initialize() noexcept;

    // 다른 창의 진행 영역을 더한다(MaterialEditor 5.7절 ME1b2b 세부 5 — 에셋 편집기 창 상태
    // 표시줄): 작업 줄·Cancel을 달고 마지막으로 당긴(Pull) 요약과 목록을 바로
    // 옮긴다(ApplyStatusBar로 직접 준 요약은 아니다 — 다음 Pull이 덮지 않게 기억하지 않는다). 그 뒤
    // Pull· ApplyStatusBar는 생성자 영역과 더한 영역 모두에 옮긴다. 같은 영역(생성자 영역 포함) 두
    // 번이면 AlreadyExists, 할당 실패는 그 오류다. 영역은 RemoveStatusBar나 이 객체가 부서질 때까지
    // 산다.
    Result<void> AddStatusBar(StatusBarProgressArea& area) noexcept;
    // 더한 영역을 뺀다(작업 줄 공급을 뗀다 — 영역은 더 오래 살아도 된다). 더하지 않은 영역이면
    // 계약 위반이라 Warning 뒤 아무것도 하지 않는다.
    void RemoveStatusBar(StatusBarProgressArea& area) noexcept;

    // 더한 영역 수다(생성자 영역은 세지 않는다 — 시험).
    usize AddedStatusBarCount() const noexcept {
        return added_.Size();
    }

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

    // 실패 알림의 링크를 고를 finder를 단다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절
    // d3-D3 — 저장 compile이 진단과 함께 실패하면 Show Message Log). 빈 finder는 뗀다. finder가
    // listing을 주지만 링크를 달지 못하면(등록부 없음) Show Log다.
    void SetFailureMessageLogFinder(FailureMessageLogFinder&& finder) noexcept {
        messageLogFinder_ = Move(finder);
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
    // area에 작업 줄 공급과 Cancel을 단다.
    void AttachTaskSource(StatusBarProgressArea& area) noexcept;
    Result<void> OpenWindow(Span<const ProgressWindowItem> items) noexcept;
    void CloseWindow() noexcept;
    // 창 닫기 요청(X·Alt+F4)은 취소할 수 있는 작업을 모두 Cancel한 것과 같다(취소할 작업이 없으면
    // 무시 — STD102).
    void RequestWindowClose() noexcept;

    Allocator& allocator_;
    EditorNotifications& notifications_;
    StatusBarProgressArea* statusBar_;
    // 더한 영역이다(에셋 편집기 창 — 생성자 영역은 넣지 않는다).
    Array<StatusBarProgressArea*> added_;
    ProgressSnapshot snapshot_;
    // 0은 "지금부터"다(ProgressReporting 7.3절).
    uint64 cursor_ = 0;
    ProgressDisplayModel model_;
    // Pull이 마지막으로 상태 표시줄에 옮긴 요약이다(바뀐 때만 옮긴다).
    StatusBarProgressSummary applied_;
    Array<KeptFailure> kept_;
    FailureMessageLogFinder messageLogFinder_;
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
