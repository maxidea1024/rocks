#pragma once

#include "AutosaveRestoreRow.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <Localization/Text.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::config {

class ConfigContext;
struct SyncChanges;

} // namespace rocks::config

namespace rocks::ui {

class NotificationItem;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetEditing;

class EditorLevelSession;
class EditorNotifications;

// 셸 자동 저장 재료다(Docs/Design/RocksStrata/32-AutosaveShell.ko.md STD141–STD143 — UE
// FPackageAutoSaver의 셸 쪽). 자동 저장 서비스를 소유하고 config의 LoadingSavingSettings(Editor ›
// Loading & Saving)를 따른다. 레벨 세션에 서비스를 건다(참여자·ForgetPackage는 레벨 세션 몫 — 32장
// 개정 2). 프레임마다 Tick(now, busy)이 바쁨을 알리고 경고 알림(Cancel·Save Now)을 띄우고 고친 뒤
// 서비스 Tick 결과로 알림을 닫는다. 조작은 입력 전처리기가 NoteInteraction으로 알린다.
//
// 사용 예:
//   ShellAutosave autosave(allocator, set, files, layout, notifications, settings, &levels);
//   if (auto started = autosave.Start(DateTime::UtcNow()); !started) { ... }
//   ... 프레임마다 autosave.Tick(DateTime::UtcNow(), modalOpen);
//   ... 입력마다 autosave.NoteInteraction(DateTime::UtcNow());
//   autosave.Shutdown();   // 정상 끝(표를 restoreEnabled: false로)
//
// 수명: set·files·layout·notifications·settings·levels는 이 객체보다 오래 산다. 소멸자는 레벨
// 세션과 설정 알림에서 떼고 떠 있는 경고 알림을 단추 없이 사라지게 한다(Shutdown을 부르지 않았으면
// 표는 복구 켜짐으로 남는다 — 다음 실행이 묻는다). UI 스레드 전용이다.
class ShellAutosave final {
public:
    // settings·levels는 없을 수 있다(시험 — settings가 없으면 기본 설정이다).
    ShellAutosave(Allocator& allocator, EditorPackageSet& set, platform::FileSystem& files,
                  const ProjectLayout& layout, EditorNotifications& notifications,
                  config::ConfigContext* settings, EditorLevelSession* levels) noexcept;
    ~ShellAutosave() noexcept;

    ShellAutosave(const ShellAutosave&) = delete;
    ShellAutosave& operator=(const ShellAutosave&) = delete;

    // 에셋 편집 세션을 참여자로 걸 대상으로 둔다(33장 33.10절 2 — Start가 걸고 소멸이 뗀다). Start
    // 전에 부른다(뒤에 부르면 InvalidArgument). assetEditing은 이 객체보다 오래 산다.
    Result<void> SetAssetEditing(ShellAssetEditing* assetEditing) noexcept;

    // 지난 세션의 복구 표를 읽고(HasPendingRestore — 복구 창은 ST5h3) 설정을 읽어 서비스를 시작한
    // 뒤 설정 Sync 알림을 구독하고 레벨 세션에 건다. 복구 표 오류는 Warning이고 계속한다(서비스가
    // 남긴다). 오류: 두 번째 호출 InvalidArgument, 서비스 Start·구독·레벨 세션 걸기의 오류(할당
    // 실패 — 실패하면 건 것을 되돌린다).
    Result<void> Start(DateTime now) noexcept;

    bool IsStarted() const noexcept {
        return service_.IsStarted();
    }

    // 지난 세션이 복구할 항목을 남겼는지다(Start가 읽은 표 — 복구 창이 고르거나 미룰 때까지 참).
    bool HasPendingRestore() const noexcept {
        return pendingRestore_;
    }

    // 복구 창 행(이어받은 항목, 표 순서)을 out에 담는다(비운 뒤). 오류: 할당 실패.
    Result<void> RestoreRows(Array<AutosaveRestoreRow>& out) const noexcept;

    // Restore Selected다(32장 STD144·STD145): chosen 중 이어받은 항목을 사본으로 열고 나머지
    // 이어받은 항목은 버린다(고른 것이 없으면 SkipRestore와 같다). 연 항목 수·실패(다음 실행이 다시
    // 묻는다)· 첫 레벨·지우지 못한 버림 수를 report에 둔다. 결정은 이번 실행에서
    // 끝난다(HasPendingRestore 거짓). 오류: Restore·Discard의 오류(할당 실패 등 — 그 전까지 한 것은
    // 남는다).
    Result<void> ApplyRestore(Span<const AssetId> chosen, AutosaveRestoreReport& report) noexcept;

    // Skip Restore다: 이어받은 항목을 모두 버린다. 값은 사본을 지우지 못해 남은 항목 수다.
    // 오류: Discard의 오류.
    Result<uint32> SkipRestore() noexcept;

    // 창 X다: 아무것도 버리지 않고 이번 실행의 결정만 미룬다(다음 실행이 다시 묻는다).
    void DeferRestore() noexcept;

    // 사용자 조작 시각이다(입력 전처리기 — Start 전·Shutdown 뒤에도 해롭지 않다).
    void NoteInteraction(DateTime now) noexcept {
        service_.NoteInteraction(now);
    }

    // 서비스 마감이 된 프레임인지다(frame update가 열린 메뉴 순회를 이때만 한다 — 32장 개정 7).
    bool IsDue(DateTime now) const noexcept {
        return service_.IsDue(now);
    }

    // 프레임 한 번이다(32장 세부 3): 바쁨 → 경고 알림 띄우기·고치기 → 서비스 Tick → 결과로 알림
    // 닫기. busy는 모달 창·진행 창이 열린 프레임이다. Start 전·Shutdown 뒤는 아무것도 하지 않는다.
    void Tick(DateTime now, bool busy) noexcept;

    // 경고 알림 Cancel이다: 다음 마감을 마지막 Tick 시각 + 주기로 미루고 알림을 "Autosave
    // postponed"로 닫는다(UE ResetAutoSaveTimer).
    void Postpone() noexcept;

    // 경고 알림 Save Now다: 다음 Tick이 바로 쓴다(UE ForceAutoSaveTimer — 알림은 Tick 결과로
    // 닫는다).
    void SaveNow() noexcept;

    // 정상 끝이다: 레벨 세션에서 떼고 서비스 Shutdown(true)(표를 restoreEnabled: false로), 떠 있는
    // 알림을 미룸 글로 닫는다. Start 전·두 번째 호출은 아무것도 하지 않는다.
    void Shutdown() noexcept;

    // 서비스다(시험 — 항목·설정·마감을 본다).
    const AutosaveService& Service() const noexcept {
        return service_;
    }

    // 떠 있는 경고 알림이다(없으면 null — 시험).
    SharedPtr<ui::NotificationItem> WarningItem() const noexcept {
        return warning_.Lock();
    }

    // 경고 알림에 쓴 남은 초다(떠 있지 않으면 -1, 마감 뒤 "Autosave pending"은 0 — 시험).
    int64 WarningSeconds() const noexcept {
        return shownSeconds_;
    }

    // 마지막으로 닫은 알림과 그 닫기 글이다(사라지는 중일 수 있다 — 시험이 상태·글을 본다).
    SharedPtr<ui::NotificationItem> ClosedItem() const noexcept {
        return closed_.Lock();
    }

    const Text& ClosedText() const noexcept {
        return closedText_;
    }

private:
    // config의 LoadingSavingSettings를 서비스에 준다(없으면 Warning과 지금 설정 그대로).
    void ApplySettings() noexcept;
    void OnSynced(const config::SyncChanges& changes) noexcept;
    // 열린 id 패키지의 대표 객체가 LevelAsset인지다(STD145).
    bool IsLevelPackage(AssetId id) const noexcept;
    // 경고 알림을 띄우거나 남은 초가 바뀌었으면 글을 고친다.
    void ShowWarning(DateTime now) noexcept;
    // 떠 있는 경고 알림을 글·상태로 닫는다(없으면 아무것도 않는다).
    void CloseWarning(Text&& text, ui::NotificationCompletionState state) noexcept;
    // 레벨 세션·설정 알림에서 뗀다.
    void Detach() noexcept;

    Allocator& allocator_;
    EditorPackageSet& set_;
    AutosaveService service_;
    EditorNotifications& notifications_;
    config::ConfigContext* settings_;
    EditorLevelSession* levels_;
    ShellAssetEditing* assetEditing_ = nullptr;
    WeakPtr<ui::NotificationItem> warning_;
    WeakPtr<ui::NotificationItem> closed_;
    Text closedText_;
    DelegateHandle synced_{};
    DateTime lastNow_{};
    // 경고 알림에 마지막으로 쓴 남은 초다(마감 뒤 pending 글은 0).
    int64 shownSeconds_ = -1;
    bool pendingRestore_ = false;
    bool attachedLevels_ = false;
    bool attachedAssets_ = false;
    bool shutdown_ = false;
};

} // namespace rocks::editor
