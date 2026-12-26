#include "MenuPopupLayer.h"
#include <Core/ScopeExit.h>
#include <Core/Math/MathUtility.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMenuAnchor{"UiFramework.MenuAnchor"};

// 초점에서 메뉴 stack을 찾아 올라가는 단계 수 한도다(누름 경로 한도와 같은 크기 — 순환 끊기).
constexpr usize MaxMenuStackWalk = 4096;

// element에서 위로(팝업 층은 연 요소로 건너) 메뉴 층 layer나 anchor를 지나는지다. 단계 수 한도는
// 순환(층을 연 요소가 그 층 안 — 계약 위반)을 끊는다.
bool IsUnderMenuLayer(const Element& element, const Element& layer,
                      const Element* anchor) noexcept {
    const Element* at = &element;
    for (usize step = 0; at != nullptr && step < MaxMenuStackWalk; ++step) {
        if (at == &layer || at == anchor) {
            return true;
        }

        const Element* parent = at->Parent();
        if (parent == nullptr) {
            return false;
        }

        const SharedPtr<Element> owner = parent->HostedPopupOwner(*at);
        at = owner ? owner.Get() : parent;
    }

    return false;
}

} // namespace

MenuAnchor::MenuAnchor(Allocator& allocator) noexcept : Button(allocator), allocator_(allocator) {
}

void MenuAnchor::OpenOnMousePress() noexcept {
    // 세 값 모두 유효한 조합이라 실패하지 않는다.
    (void)SetInputMethods(ButtonClickMethod::Down, ButtonClickMethod::DownAndUp,
                          ButtonPressMethod::DownAndUp);
}

MenuAnchor::~MenuAnchor() noexcept {
    DisconnectMenu();
}

Result<void> MenuAnchor::Construct(Args&& args) noexcept {
    SetPlacement(args.placement);
    SetFitInWindow(args.fitInWindow);
    auto added = args.content.AttachTo(*this);
    if (added) {
        SetMenuFactory(Move(args.makeMenu));
        SetOnOpening(Move(args.onOpening));
    }

    return added;
}

void MenuAnchor::SetOnOpening(Delegate<void()>&& callback) noexcept {
    openingEvent_ = Move(callback);
}

void MenuAnchor::SetMenuFactory(MenuFactory&& factory) noexcept {
    factory_ = Move(factory);
}

void MenuAnchor::DisconnectMenu() noexcept {
    factory_.Unbind();
    openingEvent_.Unbind();
    openChanged_.Unbind();
    Close();
}

Result<void> MenuAnchor::Open() noexcept {
    if (IsOpen()) {
        return Result<void>::Success();
    }

    if (opening_ || !factory_) {
        return Result<void>::Failure(opening_ ? ErrorCode::Busy : ErrorCode::NotReady);
    }

    auto self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!self) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Close();
    opening_ = true;
    ROCKS_ON_SCOPE_EXIT {
        opening_ = false;
    };
    openingEvent_.ExecuteIfBound();
    if (!factory_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto menu = factory_.Execute();
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    if (!factory_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!menu.Value() || IsWithin(*menu.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto layer = SharedPtr<MenuPopupLayer>::TryMake(allocator_, allocator_, *this);
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    // 층 자신은 hit되지 않는다 — 메뉴 밖은 아래 요소가 hover·누름을 받는다(UE 같은 창 메뉴,
    // 20.15절).
    layer.Value()->SetVisibility(Visibility::SelfHitTestInvisible);

    auto added = layer.Value()->TryAddChild(menu.Value());
    if (added) {
        added = AttachPopupLayer(
            {layer.Value(), self,
             [](Element& owner) noexcept { StaticElementCast<MenuAnchor>(owner).Close(); },
             keepWhileHidden_});
    }

    if (added) {
        layer_ = Move(layer.Value());
        WatchOutsidePresses();
        // 열림 상태로 모양이 바뀌는 anchor(메뉴 막대 버튼·하위 메뉴 항목)를 다시 그린다.
        InvalidatePaint();
        openChanged_.ExecuteIfBound(true);
    }

    return added;
}

Result<WeakPtr<Application*>> Application::WeakContext() noexcept {
    if (!context_) {
        auto made = SharedPtr<Application*>::TryMake(allocator_, this);
        if (!made) {
            return Result<WeakPtr<Application*>>::Failure(made.Error());
        }

        context_ = Move(made.Value());
    }

    return Result<WeakPtr<Application*>>::Success(WeakPtr<Application*>(context_));
}

Result<void> MenuAnchor::OpenFocused(uint32 user, Optional<FocusCause> openCause) noexcept {
    // 붙은 트리의 Application이다(26.3절 — 다른 창으로 옮긴 anchor도 그 창의 Application).
    Application* found = Application::Find(*this);
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Application& app = *found;
    auto context = app.WeakContext();
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    auto previous = app.GetFocus(user);
    const FocusCause cause =
        openCause ? *openCause : (previous ? app.GetFocusCause(user) : FocusCause::Direct);
    if (!previous && Parent()) {
        previous = Parent()->FindChild(this);
    }

    auto opened = Open();
    if (!opened || !layer_) {
        return opened;
    }

    auto menu = layer_->ChildRefAt(0);
    auto moved = app.MoveFocusWithin(user, menu, true, false, cause);
    if (!moved) {
        Close();
        return Result<void>::Failure(moved.Error());
    }

    if (moved.Value() && layer_ && (!previous || !previous->IsWithin(*layer_))) {
        app_ = Move(context.Value());
        restoreFocus_ = WeakPtr<Element>(previous);
        focusUser_ = user;
    }

    return Result<void>::Success();
}

Result<void> MenuAnchor::OpenAt(Vec2 local, uint32 user, Optional<FocusCause> cause) noexcept {
    if (!math::IsFinite(local.x) || !math::IsFinite(local.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 열린 메뉴는 닫고(지점도 잊는다) 새 지점으로 연다. Open 안의 Close는 닫힌 상태라 지점을 두고
    // 간다.
    Close();
    summonPoint_ = local;
    auto opened = OpenFocused(user, cause);
    if (!opened || !IsOpen()) {
        summonPoint_.Reset();
    }

    return opened;
}

Result<SharedPtr<MenuAnchor>> MenuAnchor::MakeContextAnchor(Allocator& allocator) noexcept {
    auto made = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    // 보이지 않는 크기 0 anchor다 — 바탕을 그리지 않고 초점·누름을 받지 않는다.
    MenuAnchor& anchor = *made.Value();
    if (auto styled = anchor.SetStyle(ButtonStyle{}); !styled) {
        return Result<SharedPtr<MenuAnchor>>::Failure(styled.Error());
    }

    anchor.SetFocusable(false);
    anchor.SetVisibility(Visibility::HitTestInvisible);
    anchor.SetPlacement(MenuPlacement::Below);
    return made;
}

void MenuAnchor::SetPlacement(MenuPlacement placement) noexcept {
    placement_ = placement;
    if (layer_) {
        layer_->InvalidateArrangement();
    }
}

void MenuAnchor::SetCloseOnOutsidePress(bool close) noexcept {
    closeOnOutside_ = close;
}

void MenuAnchor::WatchOutsidePresses() noexcept {
    if (!closeOnOutside_ || pressObserver_ != 0) {
        return;
    }

    Application* app = Application::Find(*this);
    if (app == nullptr) {
        // Application 밖 트리(시험) — 바깥 누름 닫기만 빠진다(Esc·Close로는 닫힌다).
        Log::Info(LogMenuAnchor,
                  "The menu is not under an application; clicking elsewhere does not close it");
        return;
    }

    auto weak = app->WeakContext();
    auto observer = app->AddPressObserver(Application::PressObserver::CreateLambda(
        [this](const PointerEvent&, Span<const SharedPtr<Element>> path) noexcept {
            if (!IsInPressPath(path)) {
                Close();
            }
        }));
    if (!weak || !observer) {
        Log::Warning(
            LogMenuAnchor,
            "The menu cannot watch presses ({Error}); clicking elsewhere does not close it",
            ErrorCodeName(!weak ? weak.Error() : observer.Error()));
        if (observer) {
            app->RemovePressObserver(observer.Value());
        }

        return;
    }

    // 초점이 메뉴 밖일 때의 Esc도 이 메뉴를 닫는다(20.15절 초점 밖 Esc — 마우스로 연 콤보는 초점을
    // 메뉴에 넣지 않는다). 초점이 이 메뉴 stack 안이면 평소 길(메뉴 층·anchor 키 처리)에 맡긴다.
    auto escape = app->AddInputPreprocessor(
        Application::InputPreprocessor::CreateLambda(
            [this, app](const InputPreview& preview) noexcept {
                if (preview.key == nullptr || preview.key->type != input::InputEventType::KeyDown ||
                    preview.key->key != input::Key::Escape || !IsOpen()) {
                    return false;
                }

                const SharedPtr<Element> focus = app->GetFocus(preview.user);
                if (focus && IsInMenuStack(*focus)) {
                    return false;
                }

                Close();
                return true;
            }),
        {.stage = InputPreprocessorStage::Overlay});
    if (!escape) {
        Log::Warning(LogMenuAnchor,
                     "The menu cannot watch Escape ({Error}); Escape closes it only from inside",
                     ErrorCodeName(escape.Error()));
    }

    pressApp_ = Move(weak.Value());
    pressObserver_ = observer.Value();
    escapePreprocessor_ = escape ? escape.Value() : 0;
}

void MenuAnchor::StopWatchingPresses() noexcept {
    if (pressObserver_ == 0) {
        return;
    }

    if (auto app = pressApp_.Lock(); app && *app) {
        (*app)->RemovePressObserver(pressObserver_);
        if (escapePreprocessor_ != 0) {
            (*app)->RemoveInputPreprocessor(escapePreprocessor_);
        }
    }

    pressObserver_ = 0;
    escapePreprocessor_ = 0;
    pressApp_ = {};
}

bool MenuAnchor::IsInPressPath(Span<const SharedPtr<Element>> path) const noexcept {
    // 경로가 팝업 층에서 연 요소로 건너가므로, 여기서 연 하위 메뉴 안 누름도 이 메뉴 층을 지난다.
    for (const SharedPtr<Element>& element : path) {
        if (element.Get() == this || (layer_ && element.Get() == layer_.Get())) {
            return true;
        }
    }

    return false;
}

bool MenuAnchor::IsInMenuStack(const Element& element) const noexcept {
    // 누름 경로와 같이 올라간다(하위 메뉴 안 초점도 이 메뉴 층을 지난다). 부르는 곳은 열려 있을
    // 때만 묻는다.
    return layer_ && IsUnderMenuLayer(element, *layer_, this);
}

void MenuAnchor::SetKeepOpenWhileHidden(bool keep) noexcept {
    keepWhileHidden_ = keep;
}

void MenuAnchor::SetFocusMenuOnOpen(bool focus) noexcept {
    focusOnOpen_ = focus;
}

void MenuAnchor::SetFitInWindow(bool fit) noexcept {
    fit_ = fit;
    if (layer_) {
        layer_->InvalidateArrangement();
    }
}

Optional<Vec2> MenuAnchor::MenuPosition() const noexcept {
    if (!IsOpen()) {
        return {};
    }

    return layer_->ChildAt(0)->GetGeometry().render.Apply({});
}

Element* MenuAnchor::MenuContent() const noexcept {
    return IsOpen() ? layer_->ChildAt(0) : nullptr;
}

SharedPtr<Element> MenuAnchor::MenuContentRef() const noexcept {
    return IsOpen() ? layer_->ChildRefAt(0) : SharedPtr<Element>{};
}

void MenuAnchor::SetMenuOffset(Vec2 offset) noexcept {
    menuOffset_ = offset;
    if (layer_) {
        layer_->InvalidateArrangement();
    }
}

void MenuAnchor::SetOnOpenChanged(Delegate<void(bool)>&& callback) noexcept {
    openChanged_ = Move(callback);
}

void MenuAnchor::Close() noexcept {
    auto layer = Move(layer_);
    if (layer) {
        StopWatchingPresses();
        summonPoint_.Reset();
        auto app = app_.Lock();
        auto restore = restoreFocus_.Lock();
        app_.Reset();
        restoreFocus_.Reset();
        if (app && *app && restore) {
            auto current = (*app)->GetFocus(focusUser_);
            // 하위 메뉴의 층은 이 층의 형제라 조상으로는 찾지 못한다. 떼기 전에 연 요소를 따라간다.
            if (current && IsUnderMenuLayer(*current, *layer, nullptr)) {
                // 메뉴 안에서 마지막으로 쓴 입력(키보드·마우스)을 복원 원인으로 잇는다.
                (void)(*app)->SetFocus(focusUser_, restore, (*app)->GetFocusCause(focusUser_));
            }
        }

        layer->Disconnect();
        if (auto* parent = layer->Parent()) {
            (void)parent->RemoveChild(*layer);
        }

        InvalidatePaint();

        openChanged_.ExecuteIfBound(false);
    }
}

bool MenuAnchor::IsOpen() const noexcept {
    return layer_ && layer_->Parent();
}

void MenuAnchor::OnActivated() noexcept {
    if (IsOpen()) {
        Close();
        return;
    }

    auto opened = focusOnOpen_ ? OpenFocused(ActivatingUser(), ActivatingCause()) : Open();
    if (!opened) {
        // 메뉴가 없는 상태(빈 콤보 등 — NotReady)는 정상이다. 그 밖의 실패만 경고한다.
        if (opened.Error() == ErrorCode::NotReady) {
            Log::Debug(LogMenuAnchor, "The menu has nothing to open");
        } else {
            Log::Warning(LogMenuAnchor, "The menu could not open: {Error}",
                         ErrorCodeName(opened.Error()));
        }
    }
}

AccessibleState MenuAnchor::GetAccessibleState() const noexcept {
    AccessibleState state;
    if (GetAccessibleActions().Contains(AccessibleAction::Expand)) {
        state.expanded = IsOpen();
    }

    return state;
}

AccessibleActions MenuAnchor::GetAccessibleActions() const noexcept {
    if (!factory_) {
        return Button::GetAccessibleActions();
    }

    AccessibleActions actions(AccessibleAction::Expand);
    actions.Add(AccessibleAction::Collapse);
    return actions;
}

bool MenuAnchor::PerformAccessibleAction(AccessibleAction action,
                                         const AccessibleArgument& argument) noexcept {
    if (!GetAccessibleActions().Contains(action)) {
        return false;
    }

    if (action == AccessibleAction::Expand) {
        if (!IsOpen()) {
            Activate(argument.user, FocusCause::Navigation);
        }

        return IsOpen();
    }

    if (action == AccessibleAction::Collapse) {
        Close();
        return true;
    }

    return Button::PerformAccessibleAction(action, argument);
}

Result<void> MenuAnchor::Arrange(const Geometry& geometry) noexcept {
    if (layer_ && geometry != GetGeometry()) {
        layer_->InvalidateArrangement();
    }

    return Button::Arrange(geometry);
}

KeyReply MenuAnchor::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    // 뒤로 동작(Escape·패드 East)이면 닫는다(20.8절).
    if (IsOpen() && event.type == input::InputEventType::KeyDown &&
        key.action == NavigationAction::Back) {
        Close();
        return KeyReply::Handled();
    }

    return Button::OnKeyEvent(key);
}

} // namespace rocks::ui
