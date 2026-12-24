#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Object/ClassRef.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiScreens/Screen.h>
#include <UiWidget/Core/WidgetPool.h>

namespace rocks::ui {

// 저장소와 Application이 컨테이너보다 오래 살아야 한다. 화면과 포커스는 플레이어별로 관리한다.
// owningWidget(없으면 빈 handle)은 이 컨테이너를 Element로 둔 Widget이다. AddScreen(type)이 만드는
// 화면의 outer가 되어 화면이 바깥 트리의 글꼴·OS 서비스와 소유 플레이어를 찾는다(WidgetPool).
class ROCKS_UISCREENS_API ScreenContainer : public Switcher {
    ROCKS_UI_ELEMENT(ScreenContainer, Switcher)

public:
    ~ScreenContainer() noexcept override;
    Result<ObjectHandle> AddScreen(ClassRef<Screen> type) noexcept;
    Result<void> AddScreen(ObjectHandle screen) noexcept;
    Result<void> RemoveScreen(ObjectHandle screen) noexcept;
    Result<bool> Back() noexcept;
    usize ScreenCount() const noexcept;
    ObjectHandle ScreenAt(usize index) const noexcept;
    // 화면을 모두 닫는다. 클래스로 연 화면은 풀이 남겨 다시 쓰므로 OnDestruct는 돌지 않는다.
    Result<void> ClearScreens() noexcept;
    // 화면을 모두 닫고 풀에 남은 화면까지 그 자리에서 해체한다(OnDeactivated → OnDestruct —
    // Docs/Design/UiToolkit 21.4절). 컨테이너를 버리기 전에 부르면 미룬 해체가 남지 않는다. 그 뒤
    // 다시 화면을 열 수 있다. 오류: 화면 전환·해체 통지 안에서 부름 Busy(남은 화면은 그대로다).
    Result<void> ReleaseScreens() noexcept;
    ObjectHandle ActiveScreen() const noexcept;
    uint32 UserId() const noexcept;
    ScreenInputConfig InputConfig() const noexcept;
    bool IsModal() const noexcept;
    SharedPtr<Element> ActiveRoot() const noexcept;
    // 활성 화면의 원하는 초점 대상에 초점을 준다(Docs/Design/UiToolkit 20.8절 — UE
    // DesiredFocusWidget): 남겨 둔 초점(restoreFocus) → 화면 FocusTarget → 화면 안 첫 대상. 활성화
    // 때와 초점이 사라진 채 navigation·확인 입력이 올 때 쓴다. 초점을 주었으면 true다.
    bool FocusDesiredTarget() noexcept;
    Result<bool> DispatchAction(Guid domain, Guid action) noexcept;
    // 활성 화면이 있고 domain이 맞고(빈 domain이거나 화면 domain과 같음 — DispatchAction과 같은
    // 판정) 그 화면에 action의 BindAction 바인딩이 있는지다(UE 바인딩이 도달할 수 있음 —
    // Docs/Design/UiToolkit 51.7절 "UG3b3 구현 세부" 2항). 활성 화면을 읽지 못하면 거짓이다.
    bool HasBoundAction(Guid domain, Guid action) const noexcept;

    Result<void> AttachPopupLayer(const PopupRequest& popup) noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;

protected:
    enum class Order : uint8 {
        Stack,
        Queue,
        Switcher
    };
    Result<void> ActivateAt(usize index) noexcept;
    ScreenContainer(ObjectRegistry& objects, uint32 userId, Order order,
                    ObjectHandle owningWidget) noexcept;
    // 붙을 때 해체 대기열을 넣을 호스트 묶음을 기억한다(21.4절 — 소멸자는 트리에서 떨어진 뒤다).
    void OnUiHostServicesChanged() noexcept override;

private:
    using Switcher::SetActiveIndex;

    struct Pool {
        TypeId type;
        UniquePtr<WidgetPool> widgets;
    };
    struct Page {
        ObjectHandle screen;
        SharedPtr<Element> root;
        WeakPtr<Element> focus;
        WidgetPool* pool;
        // 떠날 때의 초점 원인이다(돌아올 때 외곽선 여부를 잇는다).
        FocusCause focusCause = FocusCause::Direct;
    };

    Result<void> Attach(ObjectHandle handle, WidgetPool* pool) noexcept;
    usize Top() const noexcept;
    void Deactivate(Page& page) noexcept;
    void Activate(Page& page) noexcept;
    bool ApplyDesiredFocus(Page& page, const Screen& screen) noexcept;

    ObjectRegistry& objects_;
    SharedPtr<UiHostServices> teardownHost_;
    uint32 userId_;
    Order order_;
    ObjectHandle owningWidget_;
    usize selected_ = 0;
    Array<Pool> pools_;
    Array<Page> pages_;
    WeakPtr<Element> previousFocus_;
    FocusCause previousCause_ = FocusCause::Direct;
    // 마지막으로 떠난 화면의 초점 원인이다(새 화면의 첫 초점에 잇는다).
    FocusCause lastCause_ = FocusCause::Direct;
    bool changing_ = false;
    bool backing_ = false;
    // InputConfig가 읽지 못해 경고한 마지막 활성 화면이다(같은 화면은 사건마다 다시 경고하지
    // 않는다).
    mutable ObjectHandle warnedConfigScreen_{};
};

class ROCKS_UISCREENS_API ScreenStack final : public ScreenContainer {
    ROCKS_UI_ELEMENT(ScreenStack, ScreenContainer)

public:
    ScreenStack(ObjectRegistry& objects, uint32 userId, ObjectHandle owningWidget = {}) noexcept;
};

class ROCKS_UISCREENS_API ScreenQueue final : public ScreenContainer {
    ROCKS_UI_ELEMENT(ScreenQueue, ScreenContainer)

public:
    ScreenQueue(ObjectRegistry& objects, uint32 userId, ObjectHandle owningWidget = {}) noexcept;
};

} // namespace rocks::ui
