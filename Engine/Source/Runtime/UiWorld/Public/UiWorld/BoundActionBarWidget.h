#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ClassRef.h>
#include <UiWidget/Lists/DynamicEntryBoxBaseWidget.h>
#include <UiWorld/BoundActionButtonWidget.h>

namespace rocks {

struct BoundActionBarState;

// 활성 화면 동작을 단추 목록으로 보이는 동작 표시줄이다(UE UCommonBoundActionBar — Docs/Design/
// UiToolkit 51.7절 UG3c 3항, "UG3c 구현 세부" 7항). 붙을 때 바로 한 번 만들고, 그 뒤 플레이어의
// 동작 목록(PlayerScreenInfo — 장치·리바인딩·화면·CVar `ui.action_bar.ignore_opt_out` 바뀜
// 포함)이나 플레이어 추가·제거가 바뀌면 다음 UI frame에 한 번 다시 만든다. 단추가 마우스 capture
// 중이면 놓은 다음 frame까지 미룬다.
//
// entry는 actionButtonClass의 BoundActionButtonWidget이다. 소유 플레이어(UserWidget 소유 사슬)의
// 동작만 보이거나(기본), displayOwningPlayerActionsOnly가 거짓이면 다른 플레이어 동작을 먼저 보이고
// 소유 플레이어 동작을 맨 뒤에 둔다. ignoreDuplicateActions면 한 플레이어 안의 같은 action은 한
// 번이다.
//
// 사용 예(HUD UserWidget 트리 안):
//   auto bar = tree->ConstructWidget(objects, GeneratedType<BoundActionBarWidget>::Id(), "Bar");
//   (void)resolved->SetActionButtonClass(ClassRef<BoundActionButtonWidget>::Of<MyButton>());
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_UIWORLD_API BoundActionBarWidget final : public ui::DynamicEntryBoxBaseWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit BoundActionBarWidget(Allocator& allocator) noexcept;
    // 구독 상태의 주인 포인터를 지운다.
    ~BoundActionBarWidget() noexcept;

    // entry 단추 클래스다(UE ActionButtonClass). 바꾸면 다시 만들기를 요청한다. 비었거나 풀리지
    // 않는 클래스면 만들 때 Error 한 번이고 빈 표시줄이다.
    void SetActionButtonClass(ClassRef<BoundActionButtonWidget> type) noexcept;
    ClassRef<BoundActionButtonWidget> ActionButtonClass() const noexcept;
    void SetDisplayOwningPlayerActionsOnly(bool only) noexcept;
    bool DisplayOwningPlayerActionsOnly() const noexcept;
    void SetIgnoreDuplicateActions(bool ignore) noexcept;
    bool IgnoreDuplicateActions() const noexcept;
    // 다시 만들기가 끝날 때마다 알린다(UE OnActionBarUpdated).
    MulticastDelegate<void()>& OnActionBarUpdated() noexcept;
    // 다시 만들기를 기다리는지다(시험·진단).
    bool IsRebuildQueued() const noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<ui::Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    friend struct BoundActionBarState;

    // 표시 대상 플레이어들의 바뀜·플레이어 추가 제거를 구독한다(앞 구독은 끊는다).
    void Connect(ObjectRegistry& objects) noexcept;
    // 구독을 끊는다. releaseViewports가 거짓이면(소멸자) GameViewportUiSubsystem 구독은 두고 기록만
    // 지운다.
    void Disconnect(bool releaseViewports) noexcept;
    // 다시 만들기를 표시하고, 창 트리에 붙어 있으면 다음 UI frame 타이머를 건다.
    void RequestRebuild() noexcept;
    // 다음 UI frame 타이머가 부른다. capture 중이면 다음 frame을 기다린다.
    void OnRebuildFrame() noexcept;
    // entry를 지금 다시 만든다(this가 쓰기 빌림된 상태에서 부른다).
    void Rebuild(ObjectRegistry& objects) noexcept;

    ROCKS_PROPERTY(Name = "actionButtonClass", Edit, Category = "Action Bar",
                   Help = "Bound action button class every entry is created from.")
    ClassRef<BoundActionButtonWidget> actionButtonClass_;
    ROCKS_PROPERTY(Name = "displayOwningPlayerActionsOnly", Edit, Category = "Action Bar",
                   DisplayName = "Display Owning Player Actions Only")
    bool displayOwningPlayerActionsOnly_ = true;
    ROCKS_PROPERTY(Name = "ignoreDuplicateActions", Edit, Category = "Action Bar")
    bool ignoreDuplicateActions_ = true;
    ROCKS_NATIVE() SharedPtr<BoundActionBarState> state_;
    ROCKS_NATIVE() MulticastDelegate<void()> updated_;
    ROCKS_NATIVE() bool classWarned_ = false;
    ROCKS_NATIVE() bool contextWarned_ = false;
};

} // namespace rocks
