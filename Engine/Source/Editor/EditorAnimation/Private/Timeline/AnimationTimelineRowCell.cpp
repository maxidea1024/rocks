#include "AnimationTimelineRowCell.h"

#include "../EditorAnimationLog.h"
#include "AnimationTimelineRowList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Editing/ElementInput.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_timeline_row_cell {

constexpr TextLiteral ExpandText =
    Loc("AnimationTimeline.Row.Expand", "Expand", {.note = "Shows the rows under this row."});
constexpr TextLiteral CollapseText =
    Loc("AnimationTimeline.Row.Collapse", "Collapse", {.note = "Hides the rows under this row."});

constexpr Vec2 IconSize{16.0f, 16.0f};
// 칸과 칸 사이, 줄의 양 끝의 여백이다.
constexpr float CellGap = 4.0f;
// 한 단계 들여쓰는 폭이다.
constexpr float DepthIndent = 12.0f;
// 줄 사이의 선이다. TrackLaneView의 것과 같은 자리라 양쪽의 줄이 이어져 보인다.
constexpr float SeparatorHeight = 1.0f;

// left에서 시작하고 세로로 가운데인 자리에 child를 놓는다.
Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float left,
                       Vec2 size) noexcept {
    const Vec2 fitted{math::Max(size.x, 0.0f), math::Min(size.y, row.size.y)};
    const float top = math::Floor((row.size.y - SeparatorHeight - fitted.y) * 0.5f);
    return child.ArrangeIfNeeded(
        row.MakeChild(fitted, {1, 0, 0, 1, left, math::Max(top, 0.0f)}, {}, {}));
}

} // namespace animation_timeline_row_cell

AnimationTimelineRowCell::AnimationTimelineRowCell(Allocator& allocator,
                                                   AnimationTimelineRowList& list,
                                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), list_(&list), shaper_(Move(shaper)) {
}

AnimationTimelineRowCell::~AnimationTimelineRowCell() noexcept {
    Detach();
}

void AnimationTimelineRowCell::Detach() noexcept {
    list_ = nullptr;
    if (menu_) {
        menu_->DisconnectMenu();
        menu_->SetOnOpenChanged({});
    }
}

Result<void> AnimationTimelineRowCell::MakeArrow() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto arrow = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!icon || !arrow) {
        return Result<void>::Failure(!icon ? icon.Error() : arrow.Error());
    }

    arrowIcon_ = Move(icon.Value());
    arrow_ = Move(arrow.Value());
    arrowIcon_->SetDesiredSize(animation_timeline_row_cell::IconSize);
    auto built = arrow_->Construct({.content = arrowIcon_,
                                    .style = ui::SimpleButtonStyle(),
                                    .horizontalAlignment = ui::StackAlignment::Center,
                                    .verticalAlignment = ui::StackAlignment::Center,
                                    .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                        if (list_ != nullptr) {
                                            list_->SetCollapsed(lane_, !row_.isCollapsed);
                                        }
                                    })});
    // 단추를 눌러도 초점은 트랙에 남는다.
    arrow_->SetFocusable(false);
    return built ? TryAddChild(arrow_) : Move(built);
}

Result<void> AnimationTimelineRowCell::MakeMenuButton() noexcept {
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto menu = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !menu) {
        return Result<void>::Failure(!label ? label.Error() : menu.Error());
    }

    menuLabel_ = Move(label.Value());
    menu_ = Move(menu.Value());
    auto built = menu_->Construct(
        {.content = menuLabel_,
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda([this]() noexcept {
             return list_ != nullptr ? list_->MakeRowMenu(lane_, *menu_)
                                     : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
         })});
    if (built) {
        built =
            menu_->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
    }

    if (!built) {
        return built;
    }

    menu_->SetFocusable(false);
    menu_->SetVisibility(ui::Visibility::Collapsed);
    menu_->SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool isOpen) noexcept {
        isMenuOpen_ = isOpen;
        ShowMenuButton();
    }));
    return TryAddChild(menu_);
}

Result<void> AnimationTimelineRowCell::Initialize() noexcept {
    if (name_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto made = MakeArrow(); !made) {
        return made;
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), ui::SmallFontSize);
    if (!icon || !name) {
        return Result<void>::Failure(!icon ? icon.Error() : name.Error());
    }

    icon_ = Move(icon.Value());
    name_ = Move(name.Value());
    icon_->SetDesiredSize(animation_timeline_row_cell::IconSize);
    icon_->SetVisibility(ui::Visibility::Collapsed);
    name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    auto done = ui::EnableEllipsis(*name_, allocator_, shaper_, ui::SmallFontSize);
    if (done) {
        done = TryAddChild(icon_);
    }

    if (done) {
        done = TryAddChild(name_);
    }

    return done ? MakeMenuButton() : Move(done);
}

Result<void> AnimationTimelineRowCell::BindArrow() noexcept {
    using namespace animation_timeline_row_cell;
    arrow_->SetVisibility(row_.hasChildren ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!row_.hasChildren) {
        return Result<void>::Success();
    }

    auto shown = arrowIcon_->SetStyleBrush(ui::StyleBrush::SvgForeground(
        row_.isCollapsed ? ui::icons::CaretRight : ui::icons::CaretDown, IconSize));
    if (shown) {
        shown = ui::SetTextToolTip(*arrow_, allocator_, shaper_,
                                   Text(row_.isCollapsed ? ExpandText : CollapseText));
    }

    return shown;
}

Result<void> AnimationTimelineRowCell::BindIcon() noexcept {
    using namespace animation_timeline_row_cell;
    const bool hasIcon = !(row_.icon == ui::VectorImageKey{});
    icon_->SetVisibility(hasIcon ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!hasIcon) {
        return Result<void>::Success();
    }

    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(row_.icon, IconSize);
    brush.fill = row_.iconColor;
    auto shown = icon_->SetStyleBrush(brush);
    if (shown) {
        shown = ui::SetTextToolTip(*icon_, allocator_, shaper_, row_.iconToolTip);
    }

    return shown;
}

Result<void> AnimationTimelineRowCell::Bind(usize lane, AnimationTimelineRow&& row) noexcept {
    if (!menu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (isBound_ && lane != lane_) {
        menu_->Close();
    }

    isBound_ = true;
    lane_ = lane;
    row_ = Move(row);
    ShowMenuButton();
    InvalidateLayout();
    InvalidatePaint();
    auto bound =
        ui::BindPlainLabel(*name_, shaper_, ui::BlankIfEmpty(row_.name), ui::SmallFontSize);
    if (bound) {
        // 줄의 어디에 올려도 보인다. 아이콘과 단추에는 자기 툴팁이 있다.
        bound = ui::SetTextToolTip(*this, allocator_, shaper_, row_.toolTip);
    }

    if (bound) {
        bound = BindArrow();
    }

    if (bound) {
        bound = BindIcon();
    }

    if (bound) {
        bound = ui::BindPlainLabel(*menuLabel_, shaper_, ui::BlankIfEmpty(row_.menuLabel),
                                   ui::SmallFontSize);
    }

    return bound;
}

void AnimationTimelineRowCell::ShowMenuButton() noexcept {
    const bool isShown = !row_.menuLabel.IsEmpty() && (isHovered_ || isMenuOpen_);
    menu_->SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
}

Vec2 AnimationTimelineRowCell::ComputeDesiredSize(float) const noexcept {
    // 높이는 목록이 트랙의 줄과 맞춘다.
    return {0.0f, animation_timeline_row_cell::IconSize.y};
}

Result<void> AnimationTimelineRowCell::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_timeline_row_cell;
    SetGeometry(geometry);
    if (!menu_) {
        return Result<void>::Success();
    }

    // 화살표의 자리는 화살표가 없어도 비워 둔다. 이름이 같은 깊이끼리 나란해진다.
    float left = CellGap + DepthIndent * static_cast<float>(row_.depth);
    auto placed = PlaceCell(*arrow_, geometry, left, IconSize);
    left += IconSize.x + CellGap;
    if (placed && icon_->GetVisibility() == ui::Visibility::Visible) {
        placed = PlaceCell(*icon_, geometry, left, IconSize);
        left += IconSize.x + CellGap;
    }

    float right = geometry.size.x - CellGap;
    if (placed && menu_->GetVisibility() == ui::Visibility::Visible) {
        const Vec2 size = menu_->SlotDesiredSize();
        right -= size.x;
        placed = PlaceCell(*menu_, geometry, right, size);
        right -= CellGap;
    }

    return placed ? PlaceCell(*name_, geometry, left, {right - left, name_->SlotDesiredSize().y})
                  : Move(placed);
}

Result<void> AnimationTimelineRowCell::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    using namespace animation_timeline_row_cell;
    const ui::Geometry& area = GetGeometry();
    const Vec2 size{area.size.x, math::Max(area.size.y - SeparatorHeight, 0.0f)};
    const ui::StyleBrush background =
        ui::StyleBrush::Color(row_.depth == 0 ? ui::ThemeSlot::Header : ui::ThemeSlot::Panel);
    return list.TryAddBrush(area.MakeChild(size, {1, 0, 0, 1, 0, 0}, {}, {}),
                            background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

ui::PointerReply AnimationTimelineRowCell::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (list_ == nullptr) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        // 줄을 눌러도 키보드는 고른 막대에 간다.
        list_->FocusTracks(event.userId);
        return {.handled = true};
    }

    if (event.type == ui::PointerEventType::Up && event.button == input::MouseButton::Right &&
        !row_.menuLabel.IsEmpty()) {
        list_->OpenRowMenu(lane_, event);
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

void AnimationTimelineRowCell::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    isHovered_ = true;
    ShowMenuButton();
}

void AnimationTimelineRowCell::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    isHovered_ = false;
    ShowMenuButton();
}

} // namespace rocks::editor
