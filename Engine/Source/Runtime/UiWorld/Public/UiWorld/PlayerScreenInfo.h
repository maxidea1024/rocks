#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/BoundScreenAction.h>
#include <UiScreens/ScreenActionKeys.h>
#include <UiScreens/ScreenDeviceState.h>

namespace rocks {

namespace input {
class PlayerActionInput;
} // namespace input

class PlayerController;

// 한 LocalPlayer의 화면 동작 snapshot이다(Docs/Design/UiToolkit 51.7절 "플레이어 문맥"·UG3b
// 3·4·6항, "UG3b2 구현 세부"). 게임 viewport의 PlayerScreenUi가 만들어 SharedPtr로
// 내주고(PlayerScreenUi::Info) 프레임마다 Sync가 그 PC의 World 빌림 안에서 채운다. 동작
// 아이콘·표시줄 위젯과 화면 라우터가 PC 빌림 없이 읽는다 — 그 플레이어 라우터들의 키
// 원천(ScreenActionKeys)이 이 객체다.
//
// 담는 것:
// - 장치 상태(라우터들과 같은 ScreenDeviceState)와 viewport 사용자 번호("[P{n}]"의 n − 1).
// - PC 평가기의 바인딩 key와 액션 표시 자료(KeysFor·InfoFor — 평가기 표의 모든 action).
// - 활성 화면의 표시 동작 목록(Actions — 뒤로 동작이 끝, 그다음 navBarPriority 오름차순, 같으면
//   mapping 순서)과 그 revision.
//
// 알림: OnChanged는 Sync가 바뀜(활성 라우터·PC·활성 화면과 그 바인딩·뒤로 표시 값·mapping·장치·
// 패드 이름 다시 정함·리바인딩·CVar `ui.action_bar.ignore_opt_out`)을 본 프레임에 한 번, 플레이어를
// 지울 때 한 번(목록을 비우고 Player()가 null이 된 뒤) 알린다. 알림은 Sync 안(World 빌림 중)이라
// 처리기는 다시 만들기를 표시만 하고 바로 만들지 않는다.
//
// 사용 예(동작 표시줄 위젯):
//   SharedPtr<PlayerScreenInfo> info = local.GetSubsystem<PlayerScreenUi>()->Info();
//   auto handle = info->OnChanged().TryAddLambda([this]() noexcept { rebuildQueued_ = true; });
//   for (const ui::BoundScreenAction& action : info->Actions()) { /* 단추 하나 */ }
//
// 수명: SharedPtr라 플레이어가 지워져도 쥔 동안 읽을 수 있다(빈 목록·빈 key·표시 자료 없음). 엔진
// allocator로 만들어지므로 쥔 쪽은 엔진이 끝나기 전에(엔진 allocator가 살아 있는 동안) 놓는다.
// 스레드: 게임 스레드 전용이다.
class ROCKS_UIWORLD_API PlayerScreenInfo final : public ui::ScreenActionKeys {
public:
    // PlayerScreenUi만 만들 수 있게 하는 표지다.
    class ConstructKey {
        friend class PlayerScreenUi;
        ConstructKey() noexcept = default;
    };

    // PlayerScreenUi가 엔진 allocator로 만든다. device는 그 플레이어 라우터들이 나누는 장치
    // 상태다(비어 있으면 안 된다).
    PlayerScreenInfo(ConstructKey key, Allocator& allocator,
                     SharedPtr<ui::ScreenDeviceState> device) noexcept;
    // 장치 상태 구독을 끊는다.
    ~PlayerScreenInfo() noexcept override;
    PlayerScreenInfo(const PlayerScreenInfo&) = delete;
    PlayerScreenInfo& operator=(const PlayerScreenInfo&) = delete;

    // 그 플레이어의 입력 장치 상태다(라우터들과 같은 것 — 지운 뒤에도 마지막 상태를 읽는다).
    SharedPtr<ui::ScreenDeviceState> DeviceState() const noexcept;
    // 이 snapshot의 LocalPlayer handle이다. 플레이어를 지운 뒤 null이다.
    ObjectHandle Player() const noexcept;
    // 그 플레이어의 viewport UI 사용자 번호다(Sync가 고친다 — 창이 붙기 전은 0).
    uint32 UserIndex() const noexcept;
    // 활성 화면의 표시 동작이다(다음 Sync까지 유효 — 바꾸면 OnChanged가 먼저 알린다).
    Span<const ui::BoundScreenAction> Actions() const noexcept;
    // 알릴 때마다 1씩 오른다.
    uint64 Revision() const noexcept;
    // 바뀜 알림이다(위 "알림" — Sync 안이나 플레이어를 지울 때 온다). 처리기는 표시만 한다.
    MulticastDelegate<void()>& OnChanged() noexcept;

    // ScreenActionKeys — 마지막 Sync가 복사한 그 PC 평가기의 바인딩·액션 표시 자료다.
    Result<void> KeysFor(const Guid& action, Array<input::InputKey>& keys) const noexcept override;
    Result<bool> InfoFor(const Guid& action, ui::ScreenActionInfo& out) const noexcept override;
    bool IsGenericAction(const Guid& action) const noexcept override;

private:
    friend class PlayerScreenUi;

    // PC 평가기 바인딩 하나의 사본이다.
    struct BoundKey {
        Guid action;
        input::InputKey key;
    };

    // PC 평가기 표의 action 하나의 표시 자료 사본이다.
    struct ActionEntry {
        explicit ActionEntry(Allocator& allocator) noexcept : info(allocator) {
        }

        Guid action;
        ui::ScreenActionInfo info;
    };

    // 장치 상태 알림을 센다(Sync 밖의 장치 바뀜·같은 패드 이름 다시 정하기도 바뀜이다). 오류: 구독
    // 할당 실패.
    Result<void> FollowDevice() noexcept;
    // key·표시 자료를 비운다(비울 것이 있었을 때만 표시 자료 세대를 올린다).
    void ClearTables() noexcept;
    // PC의 지금 바인딩으로 바꾼다. PC handle이 없거나 바뀌었는데 PC를 풀지 못했으면 비우고, 같은
    // handle을 이 프레임에 풀지 못했으면 앞 표를 그대로 둔다(PC 교체가 아니다 — 51.6절 개정 20).
    // 같은 action·key는 한 번이다. 자리를 잡지 못하면 Warning을 남기고 앞 표를 그대로 둔다.
    void RefreshKeys(const PlayerController* controller, bool controllerChanged,
                     bool noController) noexcept;
    // 평가기 표의 모든 action(바인딩 없는 것·주입 전용 것 포함 — HUD 아이콘도 그린다)의 표시 자료를
    // 복사한다(51.7절 UG3b 3항). PC·BindingRevision·표의 action id 열이 바뀔 때만 다시 만든다.
    // 할당이 실패하면 Warning을 남기고 다음 Sync에 다시 한다.
    void RefreshActionInfo(const input::PlayerActionInput& input, bool controllerChanged) noexcept;
    // 평가기 표의 action id 열(설정 있는 것)이 복사한 자료와 같은 순서로 같은지다.
    bool SameActionTable(const input::PlayerActionInput& input) const noexcept;
    // 목록을 바꾸고 revision을 올린 뒤 알린다.
    void Publish(Array<ui::BoundScreenAction>&& actions) noexcept;
    // 플레이어를 지운다: 목록·key·표시 자료를 비우고 Player()를 null로 한 뒤 한 번 알린다.
    void Remove() noexcept;

    SharedPtr<ui::ScreenDeviceState> device_;
    DelegateHandle deviceSubscription_{};
    bool followingDevice_ = false;
    uint64 deviceNotices_ = 0;
    ObjectHandle player_{};
    uint32 userIndex_ = 0;
    Array<BoundKey> keys_;
    Array<ActionEntry> actionInfo_;
    uint64 actionInfoRevision_ = 0;
    bool actionInfoCopied_ = false;
    // 액션 표시 자료를 다시 복사하거나 비울 때마다 오른다(바뀜 지문 — 표 구성 바뀜도 든다).
    uint64 actionInfoGeneration_ = 0;
    Array<ui::BoundScreenAction> actions_;
    uint64 revision_ = 0;
    MulticastDelegate<void()> changed_;
};

} // namespace rocks
