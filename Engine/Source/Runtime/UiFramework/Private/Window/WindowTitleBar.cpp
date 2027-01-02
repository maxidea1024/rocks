#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Window/WindowTitleBar.h>

namespace rocks::ui {

namespace {

// 두 번 누르기의 누름 횟수다.
constexpr uint8 TitleBarDoubleClickCount = 2;

constexpr usize ButtonCount = 3;
// 창 버튼 툴팁 글자다(UE SWindowTitleBar.cpp 636–653행).
constexpr TextLiteral MinimizeToolTip = Loc("UiFramework.WindowTitleBar.Minimize", "Minimize");
constexpr TextLiteral MaximizeToolTip = Loc("UiFramework.WindowTitleBar.Maximize", "Maximize");
constexpr TextLiteral RestoreToolTip = Loc("UiFramework.WindowTitleBar.Restore", "Restore Down");
constexpr TextLiteral CloseToolTip = ui::CommonText::Close;
constexpr TextLiteral ExitFullscreenToolTip =
    Loc("UiFramework.WindowTitleBar.ExitFullscreen", "Exit Fullscreen");
constexpr WindowButtonRole ButtonOrder[ButtonCount] = {
    WindowButtonRole::Minimize, WindowButtonRole::Maximize, WindowButtonRole::Close};

} // namespace

WindowTitleBar::WindowTitleBar(Allocator& allocator, const WindowStyle& style) noexcept
    : Element(allocator), allocator_(allocator), style_(style) {
}

Result<void> WindowTitleBar::Construct(Args&& args) noexcept {
    Allocator& allocator = allocator_;
    if (args.showAppIcon) {
        auto icon =
            SharedPtr<WindowAppIcon>::TryMake(allocator, allocator, style_, args.largeAppIcon);
        if (!icon) {
            return Result<void>::Failure(icon.Error());
        }

        icon_ = Move(icon.Value());
        largeIcon_ = args.largeAppIcon;
        // 큰 아이콘은 WindowChrome이 단다.
        if (auto added = largeIcon_ ? Result<void>::Success() : TryAddChild(icon_); !added) {
            return added;
        }
    }

    if (args.leftContent) {
        left_ = Move(args.leftContent);
        auto added = TryAddChild(left_);
        if (!added) {
            return added;
        }
    }

    makeLabel_ = Move(args.makeLabel);
    toggleFullscreen_ = Move(args.onToggleFullscreen);
    if (args.title) {
        auto titled = SetTitle(Move(args.title));
        if (!titled) {
            return titled;
        }
    }

    Delegate<void()>* actions[ButtonCount] = {&args.onMinimize, &args.onToggleMaximize,
                                              &args.onClose};
    for (usize i = 0; i < ButtonCount; ++i) {
        auto button =
            SharedPtr<WindowControlButton>::TryMake(allocator, allocator, ButtonOrder[i], style_);
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        button.Value()->SetOnClicked(Move(*actions[i]));
        // 창이 허용하지 않는 동작의 버튼은 끈다(UE IsEnabled = HasMinimizeBox·HasMaximizeBox).
        const bool allowed = (ButtonOrder[i] != WindowButtonRole::Minimize || args.canMinimize) &&
                             (ButtonOrder[i] != WindowButtonRole::Maximize || args.canMaximize);
        button.Value()->SetEnabled(allowed);
        buttons_[i] = Move(button.Value());
        auto added = TryAddChild(buttons_[i]);
        if (added && makeLabel_.IsBound()) {
            added = AttachToolTip(*buttons_[i], ButtonOrder[i]);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WindowTitleBar::AttachToolTip(WindowControlButton& button,
                                           WindowButtonRole role) noexcept {
    // 최대화 버튼의 글자는 열 때의 상태(최대화 중이면 "Restore Down")를 따른다.
    return button.SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
        [this, &button, role]() noexcept -> Result<SharedPtr<Element>> {
            const TextLiteral& text = role == WindowButtonRole::Minimize ? MinimizeToolTip
                                      : role == WindowButtonRole::Close  ? CloseToolTip
                                      : button.IsFullscreen()            ? ExitFullscreenToolTip
                                      : button.IsMaximized()             ? RestoreToolTip
                                                                         : MaximizeToolTip;
            auto label = makeLabel_.Execute(
                text, FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle()).text.font);
            if (!label) {
                return Result<SharedPtr<Element>>::Failure(label.Error());
            }

            auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
            if (!tip) {
                return Result<SharedPtr<Element>>::Failure(tip.Error());
            }

            auto built = tip.Value()->Construct({.text = label.Value()});
            return built ? Result<SharedPtr<Element>>::Success(tip.Value())
                         : Result<SharedPtr<Element>>::Failure(built.Error());
        }));
}

Result<void> WindowTitleBar::SetTitle(SharedPtr<TextLabel> title) noexcept {
    if (title_) {
        (void)RemoveChild(*title_);
    }

    title_ = Move(title);
    if (!title_) {
        InvalidateLayout();
        return Result<void>::Success();
    }

    title_->SetColor(style_.title.color);
    // 좁은 창에서 버튼·왼쪽 내용 밑으로 그리지 않게 자기 칸에서 자른다.
    title_->SetClipToBounds(true);
    (void)title_->SetRenderOpacity(active_ ? 1.0f : InactiveWindowTitleOpacity);
    return TryAddChild(title_);
}

void WindowTitleBar::SetActive(bool active) noexcept {
    if (active_ == active) {
        return;
    }

    active_ = active;
    const float opacity = active ? 1.0f : InactiveWindowTitleOpacity;
    if (title_) {
        (void)title_->SetRenderOpacity(opacity);
    }

    if (icon_) {
        (void)icon_->SetRenderOpacity(opacity);
    }
}

bool WindowTitleBar::IsActive() const noexcept {
    return active_;
}

float WindowTitleBar::FlashCurve(float t) noexcept {
    if (!(t >= 0.0f && t < 1.0f)) {
        return 0.0f;
    }

    const float rate = math::TwoPi<float> * WindowFlashDuration * WindowFlashFrequency;
    const float wave = 0.5f * (math::Sin(t * rate) + 1.0f);
    return wave * (1.0f - t);
}

Result<void> WindowTitleBar::Flash() noexcept {
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    flashElapsed_ = 0;
    if (!flashTimer_) {
        auto timer =
            app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                           [this](double delta) noexcept { StepFlash(delta); }));
        if (!timer) {
            return Result<void>::Failure(timer.Error());
        }

        flashTimer_ = timer.Value();
    }

    StepFlash(0);
    return Result<void>::Success();
}

bool WindowTitleBar::IsFlashing() const noexcept {
    return static_cast<bool>(flashTimer_);
}

float WindowTitleBar::FlashValue() const noexcept {
    return flash_;
}

void WindowTitleBar::StepFlash(double delta) noexcept {
    flashElapsed_ += delta > 0 ? delta : 0;
    const double t = flashElapsed_ / WindowFlashDuration;
    flash_ = t >= 1.0 ? 0.0f : FlashCurve(static_cast<float>(t));
    ApplyFlashTint();
    InvalidatePaint();
    if (t >= 1.0) {
        // 콜백 안에서 자기 타이머를 놓는다 — Application은 약한 참조로 들고 있다.
        flashTimer_.Reset();
    }
}

void WindowTitleBar::ApplyFlashTint() noexcept {
    // UE GetWindowTitleContentColor — 흰색 → 검정(곱하는 색)을 값만큼 섞는다.
    const float keep = 1.0f - flash_;
    const LinearColor tint{keep, keep, keep, 1.0f};
    for (const SharedPtr<WindowControlButton>& button : buttons_) {
        if (button) {
            button->SetIconTint(tint);
        }
    }

    if (icon_) {
        icon_->SetIconTint(tint);
    }
}

Result<void> WindowTitleBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 반짝임 흰색은 내용 밑에 덮는다(UE SOverlay 첫 칸 FlashTitleBrush — SWindowTitleBar.cpp
    // 31–37행).
    if (flash_ <= 0.0f) {
        return Result<void>::Success();
    }

    return list.TryAddBox(
        {GetGeometry(), LinearColor{1, 1, 1, flash_ * WindowFlashAreaOpacity}, layer});
}

float WindowTitleBar::DesiredHeight(const WindowStyle& style, float titleHeight) noexcept {
    const float icon = style.appIconSize.y + style.appIconPadding.y + style.appIconPadding.w;
    const float title = titleHeight + style.titlePadding.y + style.titlePadding.w;
    return math::Max(math::Max(style.buttonSize.y, icon), title);
}

void WindowTitleBar::SetFullscreen(bool fullscreen) noexcept {
    fullscreen_ = fullscreen;
    if (const auto& button = ControlButton(WindowButtonRole::Maximize)) {
        button->SetFullscreen(fullscreen);
    }
}

void WindowTitleBar::SetMaximized(bool maximized) noexcept {
    if (const auto& button = ControlButton(WindowButtonRole::Maximize)) {
        button->SetMaximized(maximized);
    }
}

const SharedPtr<WindowControlButton>&
WindowTitleBar::ControlButton(WindowButtonRole role) const noexcept {
    return buttons_[static_cast<usize>(role)];
}

input::WindowRegion WindowTitleBar::GetWindowRegion() const noexcept {
    // 전체 화면에서는 끌어 옮기지 않도록 Client로 답한다(UE SWindowTitleBarArea
    // GetWindowZoneOverride).
    return fullscreen_ ? input::WindowRegion::Client : input::WindowRegion::Caption;
}

PointerReply WindowTitleBar::OnPointerEvent(const PointerEvent& event) noexcept {
    // 창 모드의 두 번 누르기는 OS가 제목 줄로 처리한다(최대화). 전체 화면에서만 여기서 받는다.
    if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left &&
        event.clickCount >= TitleBarDoubleClickCount && fullscreen_ &&
        toggleFullscreen_.IsBound()) {
        toggleFullscreen_.Execute();
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

Vec2 WindowTitleBar::ComputeDesiredSize(float) const noexcept {
    // 높이는 버튼·아이콘·제목 중 큰 것, 폭은 모두를 늘어놓은 합이다.
    const Vec2 iconSize = icon_ ? icon_->GetDesiredSize() : Vec2{};
    const Vec2 leftSize = left_ ? left_->GetDesiredSize() : Vec2{};
    const Vec4 pad = style_.titlePadding;
    const Vec2 titleSize =
        title_ ? title_->GetDesiredSize() + Vec2{pad.x + pad.z, pad.y + pad.w} : Vec2{};
    const float buttons = style_.buttonSize.x * static_cast<float>(ButtonCount);
    const float iconHeight = largeIcon_ ? style_.largeIconBarHeight : iconSize.y;
    const float height =
        math::Max(math::Max(style_.buttonSize.y, iconHeight), math::Max(leftSize.y, titleSize.y));
    return {iconSize.x + leftSize.x + titleSize.x + buttons, height};
}

Result<void> WindowTitleBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Vec2 size = geometry.size;
    const auto place = [this](Element& child, Vec2 at, Vec2 extent) noexcept {
        return child.ArrangeIfNeeded(
            GetGeometry().MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };

    // 버튼은 오른쪽 위에 닫기·최대화·최소화 순으로 붙인다(UE VAlign_Top).
    float buttonsLeft = size.x;
    for (usize i = ButtonCount; i > 0; --i) {
        const auto& button = buttons_[i - 1];
        if (!button) {
            continue;
        }

        buttonsLeft -= style_.buttonSize.x;
        auto placed = place(*button, {buttonsLeft, 0}, style_.buttonSize);
        if (!placed) {
            return placed;
        }
    }

    float leftEnd = 0;
    if (icon_) {
        const Vec2 iconSize = icon_->GetDesiredSize();
        if (!largeIcon_) {
            auto placed = place(*icon_, {0, 0}, {iconSize.x, math::Min(size.y, iconSize.y)});
            if (!placed) {
                return placed;
            }
        }

        leftEnd = iconSize.x;
    }

    if (left_) {
        const Vec2 leftSize = left_->GetDesiredSize();
        const float width = math::Max(0.0f, math::Min(leftSize.x, buttonsLeft - leftEnd));
        auto placed = place(*left_, {leftEnd, 0}, {width, size.y});
        if (!placed) {
            return placed;
        }

        leftEnd += width;
    }

    if (title_) {
        // 제목은 막대 전체의 가운데에 두되 왼쪽 내용과 버튼 사이로 줄인다(UE 제목 overlay 가운데).
        const Vec4 pad = style_.titlePadding;
        const Vec2 desired = title_->GetDesiredSize();
        const float available = math::Max(0.0f, buttonsLeft - leftEnd - pad.x - pad.z);
        const float width = math::Min(desired.x, available);
        float x = (size.x - width) * 0.5f;
        x = math::Clamp(x, leftEnd + pad.x,
                        math::Max(leftEnd + pad.x, buttonsLeft - pad.z - width));
        const float height = math::Min(desired.y, size.y);
        auto placed = place(*title_, {x, (size.y - height) * 0.5f}, {width, height});
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
