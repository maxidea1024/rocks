#pragma once

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <EditorFramework/Shell/ShellNavigationState.h>
#include <Progress/ProgressTaskHandle.h>
#include <World/Navigation/NavigationBuildStatus.h>

namespace rocks {

class NavigationSystem;
class TextLiteral;

} // namespace rocks

namespace rocks::editor {

class EditorLevelSession;
class EditorNotifications;
class ShellNavigationPreferences;
class ShellTryoutState;

// Build Paths를 지금 할 수 없는 까닭이다(메뉴 툴팁).
enum class NavigationBuildOffReason : uint8 {
    None,
    NoLevel,
    // 레벨을 저장할 수 없어서 지은 navmesh를 남길 수 없다.
    ReadOnlyLevel,
    Building,
    Tryout,
    // 맵이 navigation을 껐거나 World에 navigation system이 없다.
    Disabled
};

// ShellNavigationBuild가 쓰는 셸 재료다. 모두 ShellNavigationBuild보다 오래 산다.
struct ShellNavigationBuildDesc {
    EditorLevelSession* levels = nullptr;
    const ShellTryoutState* tryout = nullptr;
    const ShellNavigationPreferences* preferences = nullptr;
    EditorNotifications* notifications = nullptr;
};

// 셸의 navmesh 짓기다(Docs/Design/Navigation 15.7절 — UE FNavigationBuildingNotificationImpl과
// FEditorBuildUtils의 Build Paths). 짓는 일은 편집 World의 NavigationSystem이 프레임마다 나눠 하고,
// 이 객체는 요청·취소, 진행 작업, 알림, 레벨의 dirty를 맡는다. navmesh가 낡았는지를 패널에
// 알린다(ShellNavigationState).
//
// 예(셸 RunWindows):
//   ShellNavigationBuild navigationBuild(allocator, {...});
//   ... 메뉴: navigationBuild.Build();
//   ... 프레임마다: navigationBuild.Tick(seconds);
//   ... 편집 World를 갱신하기 바로 전: navigationBuild.PrepareWorldFrame();
//
// UI 스레드 전용이다.
class ShellNavigationBuild final : public ShellNavigationState {
public:
    // 자동 갱신이 이보다 오래 걸리면 진행 작업을 보인다(초 — UE와 같다).
    static constexpr double AutomaticProgressDelay = 0.1;
    // 자동 갱신이 멎고 이만큼 지나야 진행 작업을 끝낸다(초 — UE와 같다). 물체를 끄는 동안 깜박이지
    // 않게 한다.
    static constexpr double AutomaticProgressLinger = 1.0;

    ShellNavigationBuild(Allocator& allocator, const ShellNavigationBuildDesc& desc) noexcept;
    ~ShellNavigationBuild() override;

    ShellNavigationBuild(const ShellNavigationBuild&) = delete;
    ShellNavigationBuild& operator=(const ShellNavigationBuild&) = delete;

    NavigationBuildOffReason OffReason() const noexcept;

    // 열린 레벨의 navmesh를 모두 다시 짓게 한다. 기다리지 않는다. OffReason이 None이 아니면
    // 아무것도 하지 않는다. 끝나거나 실패하면 알린다.
    void Build() noexcept;

    // 요청한 짓기를 그만둔다. 앞의 navmesh가 남는다. 짓고 있지 않으면 아무것도 하지 않는다.
    void Cancel() noexcept;

    // Build로 요청한 짓기가 도는지다. 편집을 따라 짓는 것은 세지 않는다.
    bool IsBuilding() const noexcept {
        return isRequested_;
    }

    // 사용자 설정과 Tryout 상태를 편집 World에 넘긴다. 편집 World를 갱신하기 바로 전에 프레임마다
    // 부른다.
    void PrepareWorldFrame() noexcept;

    // 프레임마다 한 번 부른다. seconds는 뒤로 가지 않는 시계(초)다.
    void Tick(double seconds) noexcept;

    // Tick이 할 일이 남았다(셸 유휴 대기 판정).
    bool HasPendingWork() const noexcept;

    bool NeedsRebuild() const noexcept override {
        return isRebuildShown_;
    }

    MulticastDelegate<void()>& OnNeedsRebuildChanged() noexcept override {
        return changed_;
    }

private:
    enum class Outcome : uint8 {
        Completed,
        Failed,
        Cancelled
    };

    // 다른 레벨이 열렸으면 앞 레벨의 일을 잊는다.
    void FollowLevel() noexcept;
    // 열린 레벨의 navigation system이다. 없으면 null이다.
    NavigationSystem* Navigation() const noexcept;
    NavigationBuildStatus Status() const noexcept;
    bool ShouldShowRebuild(const NavigationBuildStatus& status) const noexcept;
    // 낡음으로 저장한 레벨의 navmesh가 다시 맞았는지다. 저장본이 화면과 달라졌다.
    bool HasOutgrownSave(const NavigationBuildStatus& status) const noexcept;
    void FinishRequest(Outcome outcome) noexcept;
    void UpdateAutomaticProgress(const NavigationBuildStatus& status, double seconds) noexcept;
    void BeginProgress(bool cancellable) noexcept;
    void ShowRemaining(uint32 tiles) noexcept;
    void EndProgress(Outcome outcome) noexcept;
    void Notify(const TextLiteral& text, Outcome outcome) noexcept;

    Allocator& allocator_;
    ShellNavigationBuildDesc desc_;
    MulticastDelegate<void()> changed_;
    ProgressTaskHandle task_;
    // 마지막으로 본 레벨이다.
    uint64 generation_ = 0;
    // 자동 갱신이 일하기 시작한 시각과 마지막으로 일한 시각(초)이다.
    double automaticStart_ = 0.0;
    double automaticEnd_ = 0.0;
    // 진행 작업에 적은 남은 tile 수다.
    uint32 shownTiles_ = 0;
    bool isRequested_ = false;
    bool isAutomaticRunning_ = false;
    // 이번 자동 갱신의 진행 작업을 이미 시작해 보았다.
    bool isAutomaticShown_ = false;
    // 레벨을 dirty로 두어야 한다. 편집 기록이 바쁘면 다음 프레임에 다시 한다.
    bool isMarkPending_ = false;
    // dirty로 둘 navmesh를 짓기 시작했을 때의 EditorLevelSession::NavigationCurrentSaves다.
    uint64 unsavedSince_ = 0;
    bool isRebuildShown_ = false;
    bool isProgressWarned_ = false;
};

} // namespace rocks::editor
