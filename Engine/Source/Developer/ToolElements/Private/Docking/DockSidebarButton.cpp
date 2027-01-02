#include "DockSidebarButton.h"

#include "CurrentTabIndicator.h"
#include "DockTabLooks.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogDockSidebar{"ToolElements.DockSidebar"};

// 고정 단추 그림이다(UE Icons.Pinned·Icons.Unpinned — Rocks가 그린 SVG).
constexpr VectorImageKey PinnedIcon = VectorImageKey::FromPath("Common/Pinned");
constexpr VectorImageKey UnpinnedIcon = VectorImageKey::FromPath("Common/Unpinned");
constexpr Vec2 PinIconSize{16.0f, 16.0f};
// 고정 단추는 그림 둘레에 여백 2가 있다(UE SCheckBox Padding 2).
constexpr Vec2 PinButtonSize{20.0f, 20.0f};
constexpr Vec2 SidebarIconSize{16.0f, 16.0f};
// 아이콘·이름·고정 단추 칸의 위아래 여백이다(UE STabDrawerButton — 고정 단추 칸의 아래만 4).
constexpr float SidebarSlotPadding = 5.0f;
constexpr float SidebarPinBottomPadding = 4.0f;
// 열린 단추의 테두리다(UE Docking.Sidebar.Border_SquareLeft·SquareRight).
constexpr float OpenBorderRadius = 5.0f;
constexpr float OpenBorderWidth = 1.0f;

constexpr TextLiteral PinTabText = Loc("ToolElements.DockTab.Pin", "Pin Tab");
constexpr TextLiteral UnpinTabText = Loc("ToolElements.DockTab.Unpin", "Unpin Tab");

} // namespace

DockSidebarButton::DockSidebarButton(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     DockTabLook look, const DockTabStyle& style) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), look_(look), style_(style) {
    SetClipToBounds(true);
}

Result<void> DockSidebarButton::Initialize(Args&& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const FontStyle font{};
    auto label = MakeStyledLabel(allocator_, shaper_, args.text, font);
    auto marker = MakeEllipsisMarker(allocator_, shaper_, font.size);
    if (!label || !marker) {
        return Result<void>::Failure(!label ? label.Error() : marker.Error());
    }

    // 길면 끝을 줄인다. 누름은 단추가 받는다.
    label.Value()->SetEllipsisMarker(marker.Value());
    label.Value()->SetOverflow(TextOverflow::End);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    rightSide_ = args.rightSide;
    onPressed_ = Move(args.onPressed);
    Result<void> built = TryAddChild(label.Value());
    if (built) {
        built = SetIcon(args.icon);
    }

    if (built) {
        built = MakePinButton(Move(args.onPinClicked));
    }

    if (built) {
        built = SetTextToolTip(*this, allocator_, shaper_, args.text);
    }

    if (built) {
        label_ = label.Value();
        UpdatePinButton();
    }

    return built;
}

Result<void> DockSidebarButton::SetText(const Text& text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto shown = BindPlainLabel(*label_, shaper_, text, FontStyle{}.size); !shown) {
        return shown;
    }

    return SetTextToolTip(*this, allocator_, shaper_, text);
}

Result<void> DockSidebarButton::SetIcon(VectorImageKey icon) noexcept {
    if (icon.IsNull()) {
        if (icon_) {
            (void)RemoveChild(*icon_);
            icon_.Reset();
            InvalidateLayout();
        }

        return Result<void>::Success();
    }

    const StyleBrush brush = StyleBrush::SvgForeground(icon, SidebarIconSize);
    if (icon_) {
        return icon_->SetStyleBrush(brush);
    }

    auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->SetDesiredSize(SidebarIconSize);
    made.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = made.Value()->SetStyleBrush(brush);
    if (built) {
        built = TryAddChild(made.Value());
    }

    if (built) {
        icon_ = made.Value();
    }

    return built;
}

Result<void> DockSidebarButton::MakePinButton(Delegate<void()>&& onClicked) noexcept {
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(!icon ? icon.Error() : button.Error());
    }

    icon.Value()->SetDesiredSize(PinIconSize);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    Result<void> built = button.Value()->Construct({.content = icon.Value(),
                                                    .horizontalAlignment = StackAlignment::Center,
                                                    .verticalAlignment = StackAlignment::Center,
                                                    .onClicked = Move(onClicked),
                                                    .focusable = false});
    if (built) {
        built = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (built) {
        built = TryAddChild(button.Value());
    }

    if (built) {
        pinIcon_ = icon.Value();
        pin_ = button.Value();
    }

    return built;
}

void DockSidebarButton::UpdatePinButton() noexcept {
    if (!pin_) {
        return;
    }

    Result<void> updated = StaticElementCast<Frame>(*pinIcon_).SetStyleBrush(
        StyleBrush::SvgForeground(pinned_ ? PinnedIcon : UnpinnedIcon, PinIconSize));
    if (updated) {
        updated = SetTextToolTip(*pin_, allocator_, shaper_, pinned_ ? UnpinTabText : PinTabText);
    }

    // 숨김은 불투명도 0이다(자리는 늘 두고, 첫 이동의 누름도 놓치지 않는다 — 닫기 단추와 같다).
    if (updated) {
        updated = pin_->SetRenderOpacity(pinned_ || current_ || hoverCount_ != 0 ? 1.0f : 0.0f);
    }

    if (!updated) {
        Log::Warning(LogDockSidebar,
                     "The pin button of a sidebar tab could not be updated: {Error}",
                     ErrorCodeName(updated.Error()));
    }
}

void DockSidebarButton::SetState(bool open, bool pinned, bool sideOpen) noexcept {
    if (sideOpen_ != sideOpen) {
        sideOpen_ = sideOpen;
        InvalidateLayout();
    }

    if (open_ == open && pinned_ == pinned) {
        return;
    }

    open_ = open;
    pinned_ = pinned;
    UpdatePinButton();
    InvalidatePaint();
}

void DockSidebarButton::SetCurrent(bool current) noexcept {
    if (current_ == current) {
        return;
    }

    current_ = current;
    UpdatePinButton();
    InvalidatePaint();
}

bool DockSidebarButton::IsDrawerOpen() const noexcept {
    return open_;
}

bool DockSidebarButton::IsPinned() const noexcept {
    return pinned_;
}

const Element* DockSidebarButton::PinButton() const noexcept {
    return pin_.Get();
}

const TextLabel* DockSidebarButton::Label() const noexcept {
    return label_.Get();
}

void DockSidebarButton::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        UpdatePinButton();
        InvalidatePaint();
    }
}

void DockSidebarButton::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ && --hoverCount_ == 0) {
        UpdatePinButton();
        InvalidatePaint();
    }
}

PointerReply DockSidebarButton::OnPointerEvent(const PointerEvent& event) noexcept {
    const bool primary =
        event.source != PointerSource::Mouse || event.button == input::MouseButton::Left;
    if (event.type != PointerEventType::Down || !primary) {
        return Element::OnPointerEvent(event);
    }

    // 떼는 때를 기다리지 않는다(UE FOnTabDrawerButtonPressed).
    onPressed_.ExecuteIfBound();
    return {.handled = true};
}

Vec2 DockSidebarButton::ComputeDesiredSize(float) const noexcept {
    const Vec2 text = label_ ? label_->GetDesiredSize() : Vec2{};
    const float icon = icon_ ? SidebarIconSize.y + SidebarSlotPadding * 2.0f : 0.0f;
    const float pin = SidebarSlotPadding + PinButtonSize.y + SidebarPinBottomPadding;
    return {style_.maxTabSize.y, style_.tabPadding.y + icon + text.x + SidebarSlotPadding * 2.0f +
                                     pin + style_.tabPadding.w};
}

Result<void> DockSidebarButton::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_ || !pin_) {
        return Result<void>::Success();
    }

    const Vec2 size = geometry.size;
    const float bottom = size.y - style_.tabPadding.w - SidebarPinBottomPadding;
    const float pinTop = math::Max(0.0f, bottom - PinButtonSize.y);
    auto placed = pin_->ArrangeIfNeeded(GetGeometry().MakeChild(
        PinButtonSize, {1, 0, 0, 1, (size.x - PinButtonSize.x) * 0.5f, pinTop}, {}, {}));
    if (!placed) {
        return placed;
    }

    float top = style_.tabPadding.y + SidebarSlotPadding;
    if (icon_) {
        placed = icon_->ArrangeIfNeeded(GetGeometry().MakeChild(
            SidebarIconSize, {1, 0, 0, 1, (size.x - SidebarIconSize.x) * 0.5f, top}, {}, {}));
        if (!placed) {
            return placed;
        }

        top += SidebarIconSize.y + SidebarSlotPadding * 2.0f;
    }

    // 이름은 90도 돌린다. 왼쪽 사이드바는 위에서 아래로 읽고 오른쪽은 그 반대다. 그쪽 서랍이 열리면
    // 서로 바뀐다(UE STabDrawerButton::UpdateAppearance).
    const Vec2 text = label_->GetDesiredSize();
    const float room = math::Max(0.0f, pinTop - SidebarSlotPadding * 2.0f - top);
    const Vec2 box{math::Min(text.x, room), text.y};
    const float left = (size.x - box.y) * 0.5f;
    const bool upward = rightSide_ != sideOpen_;
    const AffineTransform2D turn = upward ? AffineTransform2D{0, -1, 1, 0, left + box.y, top}
                                          : AffineTransform2D{0, 1, -1, 0, left, top + box.x};
    return label_->ArrangeIfNeeded(GetGeometry().MakeChild(box, turn, {}, {}));
}

Result<void> DockSidebarButton::OnPaint(PaintList& list, int32 layer) const noexcept {
    auto painted = Result<void>::Success();
    // 열렸거나 올린 단추는 Panel 사각형이다(UE Docking.SidebarButton.Opened·Closed).
    if (open_ || hoverCount_ != 0) {
        painted = list.TryAddBrush(
            GetGeometry(),
            StyleBrush::Color(ThemeSlot::Panel).Resolve(list.Theme(), list.ColorContext()),
            {1, 1, 1, 1}, layer);
    }

    if (painted && open_) {
        StyleBrush border = StyleBrush::RoundedBox(LinearColor{0, 0, 0, 0}, OpenBorderRadius,
                                                   LinearColor{0, 0, 0, 0}, OpenBorderWidth);
        border.outlineColor = ColorRef::FromTheme(ThemeSlot::Hover);
        // 모서리는 왼쪽 위·오른쪽 위·오른쪽 아래·왼쪽 아래 순서다. 내용 쪽은 네모나다.
        border.cornerRadii = rightSide_ ? Vec4{0.0f, OpenBorderRadius, OpenBorderRadius, 0.0f}
                                        : Vec4{OpenBorderRadius, 0.0f, 0.0f, OpenBorderRadius};
        painted = list.TryAddBrush(GetGeometry(), border.Resolve(list.Theme(), list.ColorContext()),
                                   {1, 1, 1, 1}, layer);
    }

    if (!painted || !current_) {
        return painted;
    }

    return PaintCurrentTabIndicator(
        list, GetGeometry(), style_.currentIndicator.Resolve(list.Theme(), list.ColorContext()),
        rightSide_ ? CurrentIndicatorEdge::Right : CurrentIndicatorEdge::Left, layer);
}

void DockSidebarButton::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const DockTabStyle& next = FindStyleOfLook(host, look_);
    if (style_ == next) {
        return;
    }

    style_ = next;
    InvalidateLayout();
    InvalidatePaint();
}

ColorRef DockSidebarButton::PaintForegroundColor(bool) const noexcept {
    return current_           ? style_.activeForeground
           : hoverCount_ != 0 ? style_.hoveredForeground
                              : style_.normalForeground;
}

} // namespace rocks::ui
