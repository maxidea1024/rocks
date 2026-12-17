#pragma once

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <InputActions/InputKey.h>
#include <UiWidget/Core/Widget.h>

namespace rocks {

struct ActionIconState;
class InputIconSubsystem;

// 화면 동작 하나의 입력 아이콘이다(UE UCommonActionWidget — Docs/Design/UiToolkit 51.7절 UG3c 1항,
// "UG3c 구현 세부" 4항). 대상 플레이어(표시줄이 넣은 플레이어, 없으면 소유 플레이어)의 지금 장치에
// 맞는 action의 첫 key로 InputIconSubsystem에서 그림을 찾아 그린다. 장치·리바인딩·아이콘 자료가
// 바뀌면 바로 다시 고른다.
//
// 접히는 경우: CVar `ui.input.show_keys` 거짓, alwaysHidden, 대상 플레이어나 그 PlayerScreenUi가
// 없음(Warning 한 번), InputIconSubsystem 없음(Warning 한 번), 지금 장치의 key 없음, 아이콘 없음
// (subsystem이 진단한다), 자료 준비 전(OnIconsChanged에 다시 본다).
//
// 사용 예(HUD UserWidget 안 — 소유 플레이어가 정해진 Widget):
//   auto icon = tree->ConstructWidget(objects, GeneratedType<ActionIconWidget>::Id(), "JumpIcon");
//   resolved->SetAction(jumpAction);
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_UIWORLD_API ActionIconWidget final : public ui::Widget {
    ROCKS_GENERATED_BODY()

public:
    explicit ActionIconWidget(Allocator& allocator) noexcept;
    // PlayerScreenInfo 구독을 끊는다.
    ~ActionIconWidget() noexcept;

    // 아이콘을 보일 InputActions 액션 Guid다. Element가 있으면 바로 다시 고른다.
    void SetAction(Guid action) noexcept;
    Guid Action() const noexcept;
    // 비어 있지 않으면 action 대신 이 key의 아이콘을 보인다(표시줄의 화면 뒤로 항목 — 그 장치의
    // 뒤로 key, BoundScreenAction::key). 빈 key(InputKeyKind::None)면 action을 쓴다.
    void SetFixedKey(input::InputKey key) noexcept;
    input::InputKey FixedKey() const noexcept;
    // 참이면 늘 접힌다(UE bAlwaysHideOverride).
    void SetAlwaysHidden(bool hidden) noexcept;
    bool AlwaysHidden() const noexcept;
    // 아이콘 장치·key를 볼 플레이어다(표시줄이 넣는다 — UE 표시 바인딩의 플레이어). 빈 handle이면
    // 소유 플레이어다. Element가 있으면 그 플레이어의 문맥을 다시 찾고 다시 고른다. 오류는 없다 —
    // 문맥을 찾지 못하면 Warning 한 번 뒤 접힌다. 같은 플레이어면 아무것도 하지 않는다. 문맥은
    // 연결할 때 한 번 찾는다 — 그 플레이어가 지워지면 접히고, 같은 자리에 새 플레이어가 와도
    // Element를 다시 만들거나 다시 넣을 때까지 다시 찾지 않는다. 표시줄 entry처럼 다시 쓰이는
    // 위젯은 소유 플레이어일 때도 빈 handle로 늘 부른다(앞 쓰임의 값이 남지 않게).
    void SetRepresentedPlayer(ObjectRegistry& objects, ObjectHandle player) noexcept;
    ObjectHandle RepresentedPlayer() const noexcept;
    // 지금 아이콘을 보이는지다(시험·진단).
    bool IsIconShown() const noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<ui::Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    void ApplyVisibility(ui::Element& element) noexcept override;
    void ApplyProperties(ui::Element& element, ui::PropertyApplyReport& report) noexcept override;

private:
    // 대상 플레이어의 문맥을 찾아 구독하고 다시 고른다(live는 이 위젯의 Element).
    void Connect(ObjectRegistry& objects, const SharedPtr<ui::Element>& live) noexcept;
    // 구독을 끊는다. releaseIcons가 거짓이면(소멸자) InputIconSubsystem 구독은 두고 기록만 지운다.
    void Disconnect(bool releaseIcons) noexcept;
    // 상태 블록의 값으로 다시 고르고 Element에 넣는다.
    void Refresh() noexcept;

    ROCKS_PROPERTY(Name = "action", Edit, Category = "Action",
                   Help = "Input action whose key icon is shown for the current input device.")
    Guid action_{};
    ROCKS_PROPERTY(Name = "alwaysHidden", Edit, Category = "Action", DisplayName = "Always Hide")
    bool alwaysHidden_ = false;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Name = "designTimeKey", Edit, Category = "Action",
                   Help = "Key name shown in the editor preview (for example SpaceBar).")
    String designTimeKey_;
#endif
    ROCKS_NATIVE() ObjectHandle representedPlayer_ {};
    ROCKS_NATIVE() input::InputKey fixedKey_ {};
    // 구독이 쥐는 공유 상태다(위젯이 먼저 사라져도 구독이 안전하다).
    ROCKS_NATIVE() SharedPtr<ActionIconState> state_;
    ROCKS_NATIVE() DelegateHandle infoHandle_ {};
    ROCKS_NATIVE() DelegateHandle iconsHandle_ {};
    // iconsHandle_을 건 subsystem이다(Element를 놓을 때 끊는다 — 엔진 Subsystem 정리 전).
    ROCKS_NATIVE() InputIconSubsystem* iconsSource_ = nullptr;
    ROCKS_NATIVE() bool contextWarned_ = false;
    ROCKS_NATIVE() bool iconsWarned_ = false;
};

} // namespace rocks
