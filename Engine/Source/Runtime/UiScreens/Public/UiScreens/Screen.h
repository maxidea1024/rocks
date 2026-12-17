#pragma once

#include <UiWidget/Core/Widget.h>
#include <UiWidget/Core/UserWidget.h>
#include <InputActions/InputContext.h>
#include <Object/SoftObjectRef.h>
#include <Localization/Text.h>
#include <UiScreens/ScreenActionDisplay.h>
#include <UiScreens/ScreenInputConfig.h>

namespace rocks::ui {

class ScreenContainer;

ROCKS_CLASS()
class ROCKS_UISCREENS_API Screen : public UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit Screen(Allocator& allocator) noexcept;
    // 같은 action은 한 번만 등록한다. 콜백이 false를 반환하면 화면의 HandleAction으로 계속
    // 전달한다. 두 인자 판의 표시 값은 기본값(표시줄에 보임, 이름은 액션 설명)이다.
    Result<void> BindAction(Guid action, Delegate<bool()>&& callback) noexcept;
    // 표시 값을 함께 준다(UE FBindUIActionArgs — Docs/Design/UiToolkit 51.7절 UG3b 1항).
    //
    // 사용 예:
    //   ScreenActionDisplay display;
    //   display.displayInActionBar = false;  // 단축키만, 표시줄에는 없음
    //   (void)screen.BindAction(quickSave, Move(callback), display);
    //
    // 오류: 빈 action·빈 콜백·장치 bit 밖 exemptDevices InvalidArgument, 이미 있음 AlreadyExists,
    // 할당 실패 OutOfMemory.
    Result<void> BindAction(Guid action, Delegate<bool()>&& callback,
                            const ScreenActionDisplay& display) noexcept;
    // 바인딩을 지운다(revision이 오른다). 그 action 바인딩이 없으면 거짓이다.
    bool UnbindAction(Guid action) noexcept;
    // 바인딩의 표시 값을 바꾼다(UE FUIActionBindingHandle::SetDisplayInActionBar — 같은 값이면
    // revision을 올리지 않는다). 오류: 장치 bit 밖 exemptDevices InvalidArgument, 그 action
    // 바인딩이 없으면 NotFound.
    Result<void> SetActionDisplay(Guid action, const ScreenActionDisplay& display) noexcept;
    // 바인딩의 표시 값이다(없으면 null — 다음 바인딩 변경까지 유효).
    const ScreenActionDisplay* FindActionDisplay(Guid action) const noexcept;
    // 그 action 바인딩의 콜백만 부르고 그 반환값을 돌려준다(UE FUIActionBinding::OnExecuteAction —
    // HandleAction으로 넘기지 않고 주입도 하지 않는다. 동작 표시줄 단추 — Docs/Design/UiToolkit
    // 51.7절 UG3c 2항). 바인딩이 없으면 거짓이다. 콜백 안에서 바인딩을 풀거나 화면을 닫아도 된다.
    bool ExecuteBinding(Guid action) noexcept;
    // 이 화면을 든 컨테이너다(붙어 있는 동안 — 없으면 null). 화면 빌림을 놓은 뒤 컨테이너의 Back을
    // 부르는 데 쓴다(Back이 이 화면을 다시 빌린다 — 동작 표시줄의 뒤로 단추).
    ScreenContainer* Container() const noexcept;
    void SetActionDomain(Guid domain) noexcept;
    // 활성인 동안 동작 표시줄 끝에 뒤로 항목을 둘지와 그 이름이다(UE
    // bIsBackActionDisplayedInActionBar·OverrideBackActionDisplayName — 빈 이름은 "Back").
    void SetDisplayBackInActionBar(bool display) noexcept;
    bool DisplayBackInActionBar() const noexcept;
    void SetOverrideBackDisplayName(Text name) noexcept;
    const Text& OverrideBackDisplayName() const noexcept;
    // 바인딩·표시 값·action domain·뒤로 표시 값을 API로 바꿀 때마다 1씩 오른다(동작 표시줄이 바뀜을
    // 아는 지문의 재료 — 51.7절 UG3b 6항). 같은 값을 다시 넣으면 오르지 않는다. 편집기의 속성 직접
    // 편집은 세지 않는다.
    uint64 BindingRevision() const noexcept;
    void SetInputConfig(ScreenInputConfig config) noexcept;
    void SetModal(bool modal) noexcept;
    Result<void> SetFocusTarget(ObjectRegistry& objects, ObjectHandle widget) noexcept;
    bool IsActive() const noexcept;
    bool IsModal() const noexcept;
    ScreenInputConfig InputConfig() const noexcept;
    ObjectHandle FocusTarget() const noexcept;
    Result<void> Dismiss() noexcept;

    // 활성인 동안 소유 플레이어 PC에 넣는 InputActions 컨텍스트 에셋과 우선순위다(UE
    // UCommonActivatableWidget::InputMapping·InputMappingPriority — CommonActivatableWidget.h
    // 230행). 넣고 빼기는 게임 viewport의 PlayerScreenUi(UiWorld)가 하며 로드하지 않는다 — 화면을
    // 만드는 쪽이 그 에셋을 상주시켜 둔다(Docs/Design/UiToolkit 51.6절 "UG2c 세부"). 값은 다음 Sync
    // 부터 따른다. null id는 뗀다.
    //
    // 사용 예(메뉴 화면 생성자나 화면을 올리는 코드):
    //   (void)screen->SetInputMapping(menuContextAsset, 1);
    //
    // 오류: 할당 실패는 OutOfMemory다(값은 그대로다).
    Result<void> SetInputMapping(AssetId context, int32 priority) noexcept;
    AssetId InputMapping() const noexcept;
    int32 InputMappingPriority() const noexcept;

    Guid ActionDomain() const noexcept;
    virtual bool HandleAction(Guid action) noexcept;
    virtual bool OnBack() noexcept;
    virtual void OnActivated() noexcept;
    virtual void OnDeactivated() noexcept;

private:
    friend class ScreenContainer;
    bool DispatchBoundAction(Guid action) noexcept;
    struct Binding {
        Guid action;
        SharedPtr<Delegate<bool()>> callback;
        ScreenActionDisplay display;
    };
    ROCKS_NATIVE() Array<Binding> bindings_;
    ROCKS_NATIVE() uint64 bindingRevision_ = 0;
    ROCKS_PROPERTY(Name = "displayBackInActionBar", Edit, Category = "Back",
                   DisplayName = "Is Back Action Displayed In Action Bar")
    bool displayBackInActionBar_ = false;
    ROCKS_PROPERTY(Name = "overrideBackDisplayName", Edit, Category = "Back",
                   DisplayName = "Override Back Action Display Name",
                   Help = "Action bar name of the back entry; empty uses Back.")
    Text overrideBackDisplayName_;
    ROCKS_PROPERTY(Name = "inputConfig", Edit, Category = "Input", DisplayName = "Input Config")
    ScreenInputConfig config_;
    ROCKS_PROPERTY(Name = "actionDomain", Edit, Category = "Input",
                   Help = "Input action domain of the screen; empty uses the default.")
    Guid domain_{};
    ROCKS_PROPERTY(Name = "modal", Edit, Category = "Activation", DisplayName = "Is Modal")
    bool modal_ = false;
    ROCKS_PROPERTY(Name = "restoreFocus", Edit, Category = "Activation",
                   DisplayName = "Auto Restore Focus")
    bool restoreFocus_ = true;
    ROCKS_PROPERTY(
        ReadOnly, Name = "focusTarget", Edit, Category = "Activation",
        DisplayName = "Desired Focus Target",
        Help = "Widget that takes focus when the screen activates; empty focuses the screen.")
    ObjectRef<Widget> focusTarget_;
    // Screen은 엔진 Registry 객체라 에셋을 Hard ObjectRef로 걸 수 없다(AssetSystem 6장) — Soft로
    // 저장하고 PlayerScreenUi가 상주 lease로 쥔다.
    ROCKS_PROPERTY(Name = "inputMapping", Edit, Category = "Input", DisplayName = "Input Mapping",
                   Help = "Input context the owning player gets while the screen is active; the "
                          "creator keeps it loaded.")
    SoftObjectRef<input::InputContext> inputMapping_;
    ROCKS_PROPERTY(Name = "inputMappingPriority", Edit, Category = "Input",
                   DisplayName = "Input Mapping Priority")
    int32 inputMappingPriority_ = 0;
    ROCKS_NATIVE() ScreenContainer* container_ = nullptr;
    ROCKS_NATIVE() bool active_ = false;
};

ROCKS_UISCREENS_API Result<void> RegisterScreenTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks::ui
