#pragma once

#include <UiWidget/Core/Widget.h>
#include <UiWidget/Core/UserWidget.h>
#include <InputActions/InputContext.h>
#include <Object/SoftObjectRef.h>
#include <UiScreens/ScreenInputConfig.h>

namespace rocks::ui {

class ScreenContainer;

ROCKS_CLASS()
class ROCKS_UISCREENS_API Screen : public UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit Screen(Allocator& allocator) noexcept;
    // 같은 action은 한 번만 등록한다. 콜백이 false를 반환하면 화면의 HandleAction으로 계속
    // 전달한다.
    Result<void> BindAction(Guid action, Delegate<bool()>&& callback) noexcept;
    bool UnbindAction(Guid action) noexcept;
    void SetActionDomain(Guid domain) noexcept;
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
    // 231행). 넣고 빼기는 게임 viewport의 PlayerScreenUi(UiWorld)가 하며 로드하지 않는다 — 화면을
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
    };
    ROCKS_NATIVE() Array<Binding> bindings_;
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
