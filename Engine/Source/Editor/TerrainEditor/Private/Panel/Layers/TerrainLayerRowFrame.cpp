// 지형 패널의 목록에 있는 줄의 바탕(Docs/Design/Terrain 8.10.5절, 8.11.3절): 고른 표시, 누름, 끌기.
#include "TerrainLayerRowFrame.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <UiCore/DragEvent.h>
#include <UiCore/DragOperation.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks {

namespace {

constexpr float LayerRowCorner = 4.0f;
constexpr float LayerRowHoverOpacity = 0.45f;
// 놓을 자리를 보이는 선이다.
constexpr float LayerDropLineHeight = 2.0f;
// 줄 안에 놓을 때 줄을 덮는 색이다.
constexpr float LayerDropIntoOpacity = 0.35f;

} // namespace

TerrainLayerRowFrame::TerrainLayerRowFrame(Allocator& allocator) noexcept
    : ui::Frame(allocator), isSelected_(*this, false) {
}

TerrainLayerRowFrame::~TerrainLayerRowFrame() noexcept = default;

void TerrainLayerRowFrame::BindSelected(Delegate<bool()>&& isSelected) noexcept {
    isSelected_.Assign(ui::Bindable<bool>(Move(isSelected)));
}

// --- 바탕

ui::AccessibleRole TerrainLayerRowFrame::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::ListItem;
}

Result<void> TerrainLayerRowFrame::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const bool isSelected = isSelected_.Get();
    const bool isHovered = hoverCount_ != 0;
    if (!isSelected && !isHovered) {
        return Result<void>::Success();
    }

    const ui::ThemeSlot slot = !isSelected ? ui::ThemeSlot::Hover
                               : isHovered ? ui::ThemeSlot::SelectHover
                                           : ui::ThemeSlot::Select;
    ui::StyleBrush back = ui::StyleBrush::RoundedBox(slot, LayerRowCorner);
    back.opacity = isSelected ? 1.0f : LayerRowHoverOpacity;
    return list.TryAddBrush(GetGeometry(), back.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> TerrainLayerRowFrame::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (dropsInto_) {
        ui::StyleBrush cover = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Primary, LayerRowCorner);
        cover.opacity = LayerDropIntoOpacity;
        return list.TryAddBrush(GetGeometry(), cover.Resolve(list.Theme(), list.ColorContext()),
                                LinearColor{1, 1, 1, 1}, layer);
    }

    if (!dropsBelow_) {
        return Result<void>::Success();
    }

    const Vec2 size = GetGeometry().size;
    const float top = *dropsBelow_ ? size.y - LayerDropLineHeight : 0.0f;
    const ui::Geometry line =
        GetGeometry().MakeChild({size.x, LayerDropLineHeight}, {1, 0, 0, 1, 0, top}, {}, {});
    return list.TryAddBrush(
        line,
        ui::StyleBrush::Color(ui::ThemeSlot::Primary).Resolve(list.Theme(), list.ColorContext()),
        LinearColor{1, 1, 1, 1}, layer);
}

void TerrainLayerRowFrame::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void TerrainLayerRowFrame::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

// --- 누름

ui::PointerReply TerrainLayerRowFrame::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const bool isTouch = event.source == ui::PointerSource::Touch;
    const bool isPrimary = isTouch || event.button == input::MouseButton::Left;
    const bool isSecondary = !isTouch && event.button == input::MouseButton::Right;
    switch (event.type) {
    case ui::PointerEventType::Down:
        if (isPrimary || isSecondary) {
            pressed_ = event.button;
            // 빠르게 네 번이면 두 번 누르기 둘이다.
            isSecondPress_ = isPrimary && event.clickCount % 2 == 0;
            return {.handled = true,
                    .capture = true,
                    .allowTouchPan = isTouch,
                    .detectDrag = isPrimary && CanDragRow()};
        }

        break;
    case ui::PointerEventType::Up:
        if (pressed_ && *pressed_ == event.button) {
            pressed_.Reset();
            const bool isInside = GetGeometry().Contains(event.position);
            if (isInside && isPrimary) {
                const bool isDouble = isSecondPress_;
                OnRowClicked();
                if (isDouble) {
                    OnRowDoubleClicked();
                }
            } else if (isInside && isSecondary) {
                OnRowMenu(event);
            }

            return {.handled = true, .releaseCapture = true};
        }

        break;
    case ui::PointerEventType::Cancel:
        pressed_.Reset();
        break;
    case ui::PointerEventType::Move:
    case ui::PointerEventType::Wheel:
        break;
    }

    return Element::OnPointerEvent(event);
}

void TerrainLayerRowFrame::OnPointerCaptureLost(ui::PointerSource source, uint32 userId,
                                                uint32 pointerId) noexcept {
    pressed_.Reset();
    Element::OnPointerCaptureLost(source, userId, pointerId);
}

// --- 끌기

void TerrainLayerRowFrame::ShowDropPlace(const DropPlace& place) noexcept {
    if (dropsBelow_ != place.isBelow || dropsInto_ != place.isInto) {
        dropsBelow_ = place.isBelow;
        dropsInto_ = place.isInto;
        InvalidatePaint();
    }
}

ui::PointerReply TerrainLayerRowFrame::OnDragDetected(const ui::PointerEvent&) noexcept {
    if (!pressed_) {
        return {};
    }

    pressed_.Reset();
    const SharedPtr<editor::EditorDragOperation> drag = BeginRowDrag();
    return drag ? ui::PointerReply{.handled = true, .beginDrag = drag} : ui::PointerReply{};
}

ui::DragOverReply TerrainLayerRowFrame::OnDragOver(const ui::DragEvent& event) noexcept {
    const DropPlace place = event.operation ? FindDropPlace(*event.operation) : DropPlace{};
    if (!place.isAccepted) {
        // 끄는 동안 받을 수 없게 되었으면 앞의 표시를 지운다.
        OnDragLeave(event);
        return ui::DragOverReply::Unhandled;
    }

    ShowDropPlace(place);
    acceptsDrag_ = true;
    if (auto* drag = ui::DragOperationCast<editor::EditorDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Accept);
    }

    return ui::DragOverReply::Accept;
}

void TerrainLayerRowFrame::OnDragLeave(const ui::DragEvent& event) noexcept {
    ShowDropPlace({});
    auto* drag = ui::DragOperationCast<editor::EditorDragOperation>(event.operation.Get());
    if (drag != nullptr && acceptsDrag_) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }

    acceptsDrag_ = false;
}

bool TerrainLayerRowFrame::OnDrop(const ui::DragEvent& event) noexcept {
    ShowDropPlace({});
    acceptsDrag_ = false;
    if (!event.operation || !FindDropPlace(*event.operation).isAccepted) {
        return false;
    }

    DropRow(*event.operation);
    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
