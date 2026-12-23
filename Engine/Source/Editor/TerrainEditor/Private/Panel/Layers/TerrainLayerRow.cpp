// Target Layers의 줄 하나(Docs/Design/Terrain 8.10.5절): 고르기, 메뉴, 끌어서 옮기기, 바탕.
#include "TerrainLayerRow.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerDragOperation.h"
#include "TerrainLayerListView.h"
#include "TerrainLayerText.h"
#include "TerrainLayerThumbnail.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Text.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/DragOperation.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr float LayerRowCorner = 4.0f;
constexpr float LayerRowHoverOpacity = 0.45f;
// 놓을 자리를 보이는 선이다.
constexpr float LayerDropLineHeight = 2.0f;

} // namespace

TerrainLayerRow::TerrainLayerRow(Allocator& allocator, TerrainLayerListView& view,
                                 SharedPtr<TerrainLayerCommands> commands,
                                 TerrainLayerTarget target, Name layer) noexcept
    : ui::Frame(allocator), allocator_(allocator), view_(view), commands_(Move(commands)),
      target_(target), layer_(layer), isSelected_(*this, false) {
    if (IsWeight()) {
        isSelected_.Assign(ui::Bindable<bool>(Delegate<bool()>::CreateLambda(
            [this]() noexcept { return commands_->IsSelected(layer_); })));
    }
}

TerrainLayerRow::~TerrainLayerRow() noexcept = default;

Result<void> TerrainLayerRow::Initialize() noexcept {
    return thumbnail_ ? Result<void>::Failure(ErrorCode::AlreadyExists) : MakeParts();
}

Result<void> TerrainLayerRow::Sync(const TerrainLayerEntry& entry) noexcept {
    if (!name_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto synced = thumbnail_->Sync(entry);
    // 이름의 대소문자만 바뀌면 같은 줄이다.
    if (synced && !name_->IsInEditMode() && !(name_->GetText() == entry.name.View())) {
        synced = name_->SetText(entry.name.View());
    }

    if (synced) {
        synced = blend_->BindText(ui::BlankIfEmpty(TerrainLayerBlendText(entry)),
                                  commands_->RowUi().shaper,
                                  ui::FontStyle{.size = commands_->RowUi().fontSize});
    }

    if (synced) {
        synced = asset_->Refresh();
    }

    const ui::CheckState state =
        entry.isSubtractive ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    if (synced && subtractive_->GetState() != state) {
        synced = subtractive_->SetState(state);
    }

    subtractive_->SetVisibility(entry.hasLayerInfo ? ui::Visibility::Visible
                                                   : ui::Visibility::Collapsed);
    const uint64 channel = commands_->DebugChannel(layer_);
    if (synced && !channels_->HasValue(channel)) {
        synced = channels_->SetValues(Span<const uint64>(&channel, 1));
    }

    return synced;
}

void TerrainLayerRow::BeginRename() noexcept {
    if (name_) {
        const ui::Application* app = ui::Application::Find(*this);
        name_->EnterEditingMode(app != nullptr ? app->LastInputUser() : 0);
    }
}

// --- 바탕

ui::AccessibleRole TerrainLayerRow::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::ListItem;
}

Result<void> TerrainLayerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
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

Result<void> TerrainLayerRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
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

void TerrainLayerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void TerrainLayerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

// --- 누름

ui::PointerReply TerrainLayerRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const bool isTouch = event.source == ui::PointerSource::Touch;
    const bool isPrimary = isTouch || event.button == input::MouseButton::Left;
    const bool isSecondary = !isTouch && event.button == input::MouseButton::Right;
    switch (event.type) {
    case ui::PointerEventType::Down:
        if (isPrimary || isSecondary) {
            pressed_ = event.button;
            return {.handled = true,
                    .capture = true,
                    .allowTouchPan = isTouch,
                    .detectDrag = isPrimary && IsWeight()};
        }

        break;
    case ui::PointerEventType::Up:
        if (pressed_ && *pressed_ == event.button) {
            pressed_.Reset();
            const bool isInside = GetGeometry().Contains(event.position);
            if (isInside && isPrimary) {
                commands_->Select(layer_);
            } else if (isInside && isSecondary) {
                view_.OpenMenu(target_, layer_, event);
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

void TerrainLayerRow::OnPointerCaptureLost(ui::PointerSource source, uint32 userId,
                                           uint32 pointerId) noexcept {
    pressed_.Reset();
    Element::OnPointerCaptureLost(source, userId, pointerId);
}

// --- 끌기

void TerrainLayerRow::SetDropsBelow(const Optional<bool>& below) noexcept {
    if (dropsBelow_ != below) {
        dropsBelow_ = below;
        InvalidatePaint();
    }
}

ui::PointerReply TerrainLayerRow::OnDragDetected(const ui::PointerEvent&) noexcept {
    const TerrainEditMode* mode = commands_->Mode();
    if (!pressed_ || mode == nullptr) {
        return {};
    }

    pressed_.Reset();
    // 고른 줄의 이름을 누르면 잠시 뒤 고치기가 시작된다. 끌기로 바뀌었으면 시작하지 않는다.
    name_->CancelPendingEnter();
    auto drag = SharedPtr<TerrainLayerDragOperation>::TryMake(allocator_, commands_->RowUi().shaper,
                                                              mode->TerrainGuid(), layer_);
    if (!drag) {
        Log::Warning(LogTerrainEditor, "The terrain layer could not be dragged: {Error}",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(Text::FromValue(name_->GetText()));
    return {.handled = true, .beginDrag = drag.Value()};
}

ui::DragOverReply TerrainLayerRow::OnDragOver(const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<TerrainLayerDragOperation>(event.operation.Get());
    const TerrainEditMode* mode = commands_->Mode();
    if (drag == nullptr || mode == nullptr || !IsWeight() ||
        !(drag->TerrainGuid() == mode->TerrainGuid())) {
        return ui::DragOverReply::Unhandled;
    }

    // 제자리에 놓는 것도 받는다. 바뀌는 것이 없으므로 선은 보이지 않는다.
    SetDropsBelow(drag->Layer() == layer_
                      ? Optional<bool>()
                      : Optional<bool>(commands_->GoesBelow(drag->Layer(), layer_)));
    drag->SetVerdict(ui::DragOverReply::Accept);
    return ui::DragOverReply::Accept;
}

void TerrainLayerRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetDropsBelow({});
    if (auto* drag = ui::DragOperationCast<TerrainLayerDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool TerrainLayerRow::OnDrop(const ui::DragEvent& event) noexcept {
    SetDropsBelow({});
    const auto* drag = ui::DragOperationCast<TerrainLayerDragOperation>(event.operation.Get());
    const TerrainEditMode* mode = commands_->Mode();
    if (drag == nullptr || mode == nullptr || !IsWeight() ||
        !(drag->TerrainGuid() == mode->TerrainGuid())) {
        return false;
    }

    commands_->Reorder(drag->Layer(), layer_);
    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
