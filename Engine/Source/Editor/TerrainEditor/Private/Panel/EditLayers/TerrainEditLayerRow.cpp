// Edit Layers의 줄 하나(Docs/Design/Terrain 8.11.3절): 값 맞추기, 고르기, 메뉴, 끌어서 옮기기.
#include "TerrainEditLayerRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "../Layers/TerrainLayerIconButton.h"
#include "../ScriptBrush/TerrainScriptBrushDragOperation.h"
#include "TerrainEditLayerCommands.h"
#include "TerrainEditLayerDragOperation.h"
#include "TerrainEditLayerListView.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Interval.h>
#include <Core/Move.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

TerrainEditLayerRow::TerrainEditLayerRow(Allocator& allocator, TerrainEditLayerListView& view,
                                         SharedPtr<TerrainEditLayerCommands> commands,
                                         const Guid& layer) noexcept
    : TerrainLayerRowFrame(allocator), allocator_(allocator), view_(view),
      commands_(Move(commands)), layer_(layer) {
    BindSelected(Delegate<bool()>::CreateLambda(
        [this]() noexcept { return commands_->IsSelected(layer_); }));
}

TerrainEditLayerRow::~TerrainEditLayerRow() noexcept = default;

Result<void> TerrainEditLayerRow::Sync(const TerrainEditLayerEntry& entry) noexcept {
    if (!delete_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto synced =
        SetTerrainLayerButtonIcon(*lock_, entry.isLocked ? ui::icons::Lock : ui::icons::Unlock);
    if (synced) {
        synced = SetTerrainLayerButtonIcon(
            *eye_,
            ui::VectorImageKey::FromPath(entry.isVisible ? "Common/Visible" : "Common/Hidden"));
    }

    if (synced) {
        synced = commands_->SyncAction(*eye_, eyeTip_, TerrainEditLayerAction::Show, layer_);
    }

    if (synced && !name_->IsInEditMode() && !(name_->GetText() == entry.nameText.View())) {
        synced = name_->SetText(entry.nameText.View());
    }

    if (synced) {
        synced = SyncNameState();
    }

    if (synced) {
        synced = SyncAlpha(entry);
    }

    return synced
               ? commands_->SyncAction(*delete_, deleteTip_, TerrainEditLayerAction::Delete, layer_)
               : Move(synced);
}

Result<void> TerrainEditLayerRow::SyncNameState() noexcept {
    // 끄면 줄을 고르고 끌 수 없으므로 고치기만 막는다.
    TerrainEditLayerCheck check = commands_->Check(TerrainEditLayerAction::Rename, layer_);
    name_->SetReadOnly(!check.isAllowed);
    return commands_->SyncToolTip(*name_, nameTip_, Move(check.toolTip));
}

Result<void> TerrainEditLayerRow::SyncAlpha(const TerrainEditLayerEntry& entry) noexcept {
    // 자리는 두어 도구를 바꿔도 이름의 너비가 그대로다.
    alphaCell_->SetVisibility(entry.alpha ? ui::Visibility::Visible : ui::Visibility::Hidden);
    const TerrainEditMode* mode = commands_->Mode();
    if (!entry.alpha || mode == nullptr) {
        return Result<void>::Success();
    }

    auto synced =
        commands_->SyncAction(*alphaCell_, alphaTip_, TerrainEditLayerAction::Alpha, layer_);
    if (synced) {
        // 숫자 칸은 자기 툴팁이 있어 바깥 것이 보이지 않는다.
        synced =
            commands_->SyncAction(*alpha_, alphaBoxTip_, TerrainEditLayerAction::Alpha, layer_);
    }

    if (alpha_->Spin()->IsDragging() || alpha_->Spin()->IsEditing()) {
        return synced;
    }

    const Interval<float> range = TerrainEditLayer::AlphaRange(mode->LayerTargetType());
    if (synced) {
        synced = alpha_->SetValueRange(range.min, range.max);
    }

    if (synced) {
        synced = alpha_->SetSliderRange(range.min, range.max);
    }

    const Optional<double> value(static_cast<double>(*entry.alpha));
    return synced && alpha_->Value() != value ? alpha_->SetValue(value) : Move(synced);
}

void TerrainEditLayerRow::BeginRename() noexcept {
    if (name_ && commands_->Check(TerrainEditLayerAction::Rename, layer_).isAllowed) {
        const ui::Application* app = ui::Application::Find(*this);
        name_->EnterEditingMode(app != nullptr ? app->LastInputUser() : 0);
    }
}

// --- 누름과 끌기

void TerrainEditLayerRow::OnRowClicked() noexcept {
    commands_->Select(layer_);
}

void TerrainEditLayerRow::OnRowDoubleClicked() noexcept {
    commands_->ToggleSplinesTool(layer_);
}

void TerrainEditLayerRow::OnRowMenu(const ui::PointerEvent& event) noexcept {
    view_.OpenMenu(layer_, event);
}

bool TerrainEditLayerRow::CanDragRow() const noexcept {
    return commands_->CanMove(layer_);
}

SharedPtr<editor::EditorDragOperation> TerrainEditLayerRow::BeginRowDrag() noexcept {
    const TerrainEditMode* mode = commands_->Mode();
    if (mode == nullptr) {
        return {};
    }

    // 고른 줄의 이름을 누르면 잠시 뒤 고치기가 시작된다. 끌기로 바뀌었으면 시작하지 않는다.
    name_->CancelPendingEnter();
    auto drag = SharedPtr<TerrainEditLayerDragOperation>::TryMake(
        allocator_, commands_->RowUi().shaper, mode->TerrainGuid(), layer_);
    if (!drag) {
        Log::Warning(LogTerrainEditor, "The edit layer could not be dragged: {Error}",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(Text::FromValue(name_->GetText()));
    return drag.Value();
}

TerrainLayerRowFrame::DropPlace
TerrainEditLayerRow::FindDropPlace(const ui::DragOperation& drag) const noexcept {
    if (const auto* const brush = ui::DragOperationCast<TerrainScriptBrushDragOperation>(&drag)) {
        const bool isAccepted =
            commands_->CanTakeBrush(brush->TerrainGuid(), brush->Layer(), layer_);
        return {.isAccepted = isAccepted, .isBelow = {}, .isInto = isAccepted};
    }

    const auto* layer = ui::DragOperationCast<TerrainEditLayerDragOperation>(&drag);
    const TerrainEditMode* mode = commands_->Mode();
    if (layer == nullptr || mode == nullptr || !(layer->TerrainGuid() == mode->TerrainGuid())) {
        return {};
    }

    // 제자리에 놓는 것도 받는다. 바뀌는 것이 없으므로 선은 보이지 않는다.
    return {.isAccepted = true,
            .isBelow = layer->Layer() == layer_
                           ? Optional<bool>()
                           : Optional<bool>(commands_->GoesBelow(layer->Layer(), layer_))};
}

void TerrainEditLayerRow::DropRow(const ui::DragOperation& drag) noexcept {
    if (const auto* const brush = ui::DragOperationCast<TerrainScriptBrushDragOperation>(&drag)) {
        commands_->TakeBrush(brush->Brush(), layer_);
        return;
    }

    if (const auto* layer = ui::DragOperationCast<TerrainEditLayerDragOperation>(&drag)) {
        commands_->MoveTo(layer->Layer(), layer_);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
