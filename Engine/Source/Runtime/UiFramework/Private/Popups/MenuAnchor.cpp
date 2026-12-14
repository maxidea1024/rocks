#include "MenuPopupLayer.h"
#include <Core/ScopeExit.h>
#include <Core/Math/MathUtility.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMenuAnchor{"UiFramework.MenuAnchor"};
// 하위 메뉴를 따라 올라가는 상한이다(메뉴 안 anchor가 연 메뉴 — 실제 깊이는 몇 단계다).
constexpr usize MaxMenuChainDepth = 64;

} // namespace

MenuAnchor::MenuAnchor(Allocator& allocator) noexcept : Button(allocator), allocator_(allocator) {
    // 마우스는 누를 때 열고 닫는다(UE SComboButton ClickMethod MouseDown — 20.15절). 터치는 끌어
    // 스크롤과 겹치지 않게 뗄 때다.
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
        return;
    }

    auto weak = app->WeakContext();
    auto observer = app->AddPressObserver(Application::PressObserver::CreateLambda(
        [this](const PointerEvent&, Element* hit) noexcept {
            if (hit == nullptr || !IsInMenuStack(*hit)) {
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

    pressApp_ = Move(weak.Value());
    pressObserver_ = observer.Value();
}

void MenuAnchor::StopWatchingPresses() noexcept {
    if (pressObserver_ == 0) {
        return;
    }

    if (auto app = pressApp_.Lock(); app && *app) {
        (*app)->RemovePressObserver(pressObserver_);
    }

    pressObserver_ = 0;
    pressApp_ = {};
}

bool MenuAnchor::IsInMenuStack(const Element& element) const noexcept {
    const Element* at = &element;
    for (usize depth = 0; at != nullptr && depth < MaxMenuChainDepth; ++depth) {
        if (at->IsWithin(*this) || (layer_ && at->IsWithin(*layer_))) {
            return true;
        }

        at = FindMenuOwner(*at);
    }

    return false;
}

MenuAnchor* MenuAnchor::FindMenuOwner(const Element& element) noexcept {
    for (const Element* at = &element; at != nullptr; at = at->Parent()) {
        if (const auto* layer = ElementCast<MenuPopupLayer>(at)) {
            return layer->Anchor();
        }
    }

    return nullptr;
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
            if (current && current->IsWithin(*layer)) {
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
