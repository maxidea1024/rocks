// Target Layers의 줄 하나(Docs/Design/Terrain 8.10.5절): 고르기, 메뉴, 끌어서 옮기기.
#include "TerrainLayerRow.h"

#include <Base/Compiler.h>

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
#include <UiCore/DragOperation.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

TerrainLayerRow::TerrainLayerRow(Allocator& allocator, TerrainLayerListView& view,
                                 SharedPtr<TerrainLayerCommands> commands,
                                 TerrainLayerTarget target, Name layer) noexcept
    : TerrainLayerRowFrame(allocator), allocator_(allocator), view_(view),
      commands_(Move(commands)), target_(target), layer_(layer) {
    if (IsWeight()) {
        BindSelected(Delegate<bool()>::CreateLambda(
            [this]() noexcept { return commands_->IsSelected(layer_); }));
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

// --- 누름과 끌기

void TerrainLayerRow::OnRowClicked() noexcept {
    commands_->Select(layer_);
}

void TerrainLayerRow::OnRowMenu(const ui::PointerEvent& event) noexcept {
    view_.OpenMenu(target_, layer_, event);
}

SharedPtr<editor::EditorDragOperation> TerrainLayerRow::BeginRowDrag() noexcept {
    const TerrainEditMode* mode = commands_->Mode();
    if (mode == nullptr) {
        return {};
    }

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
    return drag.Value();
}

TerrainLayerRowFrame::DropPlace
TerrainLayerRow::FindDropPlace(const ui::DragOperation& drag) const noexcept {
    const auto* layer = ui::DragOperationCast<TerrainLayerDragOperation>(&drag);
    const TerrainEditMode* mode = commands_->Mode();
    if (layer == nullptr || mode == nullptr || !IsWeight() ||
        !(layer->TerrainGuid() == mode->TerrainGuid())) {
        return {};
    }

    // 제자리에 놓는 것도 받는다. 바뀌는 것이 없으므로 선은 보이지 않는다.
    return {.isAccepted = true,
            .isBelow = layer->Layer() == layer_
                           ? Optional<bool>()
                           : Optional<bool>(commands_->GoesBelow(layer->Layer(), layer_))};
}

void TerrainLayerRow::DropRow(const ui::DragOperation& drag) noexcept {
    if (const auto* layer = ui::DragOperationCast<TerrainLayerDragOperation>(&drag)) {
        commands_->Reorder(layer->Layer(), layer_);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
