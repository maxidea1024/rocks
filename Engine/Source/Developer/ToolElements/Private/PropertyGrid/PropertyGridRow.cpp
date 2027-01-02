#include "PropertyGridRow.h"

#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

// 강조 행 바탕은 Hover를 이만큼 흐리게 덮는다.
constexpr float HighlightHoverOpacity = 0.5f;

} // namespace

PropertyGridRow::PropertyGridRow(Allocator& allocator) noexcept : Element(allocator) {
    SetClipToBounds(true);
}

void PropertyGridRow::Unbind() noexcept {
    grid_ = nullptr;
    key_ = 0;
}

uint64 PropertyGridRow::Key() const noexcept {
    return key_;
}

bool PropertyGridRow::SupportsKeyboardFocus() const noexcept {
    return true;
}

Optional<bool> PropertyGridRow::OnQueryShowFocus(FocusCause cause) const noexcept {
    // 행 초점은 키보드 이동에서만 보인다(누름으로 값 칸에 들어간 초점은 그 부품이 보인다).
    return cause == FocusCause::Navigation;
}

ThemeSlot PropertyGridRow::BackgroundSlot() const noexcept {
    return IsRowHovered() ? ThemeSlot::Header : ThemeSlot::Panel;
}

bool PropertyGridRow::IsRowHovered() const noexcept {
    return hoverCount_ > 0;
}

void PropertyGridRow::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void PropertyGridRow::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    if (hoverCount_ > 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

void PropertyGridRow::BindCommon(PropertyGrid& grid, const PropertyGrid::Node& node,
                                 const TableItem& item) noexcept {
    grid_ = &grid;
    key_ = item.key;
    // 범주 바로 아래가 0이다(UE IndentLevel — 맨 위 속성 행은 Panel 그대로).
    depth_ = item.depth > 0 ? item.depth - 1 : 0;
    stripe_ = node.item.categoryColor;
    InvalidatePaint();
}

Result<void> PropertyGridRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    const ThemeColors& theme = list.Theme();
    LinearColor background = PropertyGridDepthColor(theme.Get(BackgroundSlot()), depth_);
    const float pulse = grid_ ? grid_->PulseAmount(key_) : 0.0f;
    if (pulse > 0) {
        background = LinearColor::Lerp(background, theme.Get(ThemeSlot::Hover2), pulse);
    }

    const Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBox({geometry, background, layer});
    if (painted && stripe_) {
        painted = list.TryAddBox(
            {geometry.MakeChild({PropertyGridCategoryStripe, geometry.size.y}, {}, {}, {}),
             theme.Get(*stripe_), layer});
    }

    if (painted) {
        const float y = math::Max(0.0f, geometry.size.y - PropertyGridRowSeparator);
        painted = list.TryAddBox({geometry.MakeChild({geometry.size.x, PropertyGridRowSeparator},
                                                     {1, 0, 0, 1, 0, y}, {}, {}),
                                  theme.Get(ThemeSlot::Recessed), layer});
    }

    if (!painted) {
        return painted;
    }

    return Element::OnPaint(list, layer);
}

Result<void> PropertyGridRow::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    if (!grid_ || grid_->HighlightedItem() != Optional<uint64>(key_)) {
        return Result<void>::Success();
    }

    // HighlightItem: 1 px AccentBlue 테두리 + Hover 바탕(UE PropertyWindow.HighlightBorder).
    const ThemeColors& theme = list.Theme();
    LinearColor hover = theme.Get(ThemeSlot::Hover);
    hover.a *= HighlightHoverOpacity;
    auto painted = list.TryAddBox({GetGeometry(), hover, layer});
    if (painted) {
        painted = list.TryAddBrush(GetGeometry(),
                                   Brush::RoundedBox(LinearColor{0, 0, 0, 0}, 0,
                                                     theme.Get(ThemeSlot::AccentBlue),
                                                     PropertyGridHighlightBorder),
                                   LinearColor{1, 1, 1, 1}, layer);
    }

    return painted;
}

PointerReply PropertyGridRow::OnPointerEvent(const PointerEvent& event) noexcept {
    // 오른쪽은 놓을 때다. 누른 채 끌면 목록이 스크롤하고 놓음을 가져간다(UE SDetailTableRowBase).
    const PointerEventType wanted = event.button == input::MouseButton::Right
                                        ? PointerEventType::Up
                                        : PointerEventType::Down;
    if (!grid_ || event.type != wanted) {
        return Element::OnPointerEvent(event);
    }

    const Application* app = Application::Find(*this);
    const bool shift = app && app->IsShiftDown(event.userId);
    if (event.button == input::MouseButton::Right) {
        // Shift+오른쪽은 복사(범주 행은 단축이 없어 메뉴), 아니면 누른 자리에 행 메뉴다.
        if (shift && grid_->RowPointerShortcut(key_, false)) {
            return {.handled = true};
        }

        if (auto opened = grid_->OpenRowMenu(key_, event.userId, event.position); !opened) {
            Log::Warning(LogToolElements, "The property grid row menu could not open: {Error}",
                         ErrorCodeName(opened.Error()));
            return Element::OnPointerEvent(event);
        }

        return {.handled = true};
    }

    // Shift+왼쪽은 붙여넣기다(붙여넣을 수 없는 행이면 누름을 넘긴다).
    if (event.button == input::MouseButton::Left && shift &&
        grid_->RowPointerShortcut(key_, true)) {
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::ui
