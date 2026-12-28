// 스크립트 brush 목록의 줄 하나(Docs/Design/Terrain 18.10.2절): 칸, 값 맞추기, 고르기, 끌기.
#include "TerrainScriptBrushRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Mode/TerrainEditMode.h"
#include "../../ScriptBrush/TerrainScriptBrushEntry.h"
#include "../../ScriptBrush/TerrainScriptBrushList.h"
#include "../../ScriptBrush/TerrainScriptBrushText.h"
#include "../../TerrainEditorLog.h"
#include "../Layers/TerrainLayerIconButton.h"
#include "TerrainScriptBrushCommands.h"
#include "TerrainScriptBrushDragOperation.h"
#include "TerrainScriptBrushListView.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral BrushRowEyeTip =
    Loc("TerrainEditor.ScriptBrush.Row.Visible", "Toggle whether this brush changes the terrain.");

constexpr Vec4 BrushRowPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr float BrushRowCellGap = 4.0f;
constexpr Vec2 BrushRowHandleSize{8.0f, 16.0f};
constexpr Vec2 BrushRowIconSize{16.0f, 16.0f};
// 꺼진 토글의 그림이다.
constexpr float BrushRowOffOpacity = 0.3f;
constexpr ui::StackSlot BrushRowCentered{.alignment = ui::StackAlignment::Center};
constexpr ui::StackSlot BrushRowFill{.rule = ui::StackSizeRule::Fill,
                                     .alignment = ui::StackAlignment::Center};

// 줄의 토글 하나다. 차례가 TerrainBrushTarget이다.
struct BrushRowToggle {
    ui::VectorImageKey icon;
    TextLiteral toolTip;
};

constexpr BrushRowToggle BrushRowToggles[] = {
    {ui::VectorImageKey::FromPath("Terrain/TargetHeight"),
     Loc("TerrainEditor.ScriptBrush.Row.Height", "Toggle whether this brush affects the height.")},
    {ui::VectorImageKey::FromPath("Terrain/TargetWeight"),
     Loc("TerrainEditor.ScriptBrush.Row.Weights",
         "Toggle whether this brush affects the paint layers in Affected Layers.")},
    {ui::VectorImageKey::FromPath("Terrain/Visibility"),
     Loc("TerrainEditor.ScriptBrush.Row.Visibility",
         "Toggle whether this brush affects the visibility (holes).")}};

ui::VectorImageKey BrushStateIcon(TerrainScriptBrushState state) noexcept {
    switch (state) {
    case TerrainScriptBrushState::Updating:
        return ui::VectorImageKey::FromPath("Common/Refresh");
    case TerrainScriptBrushState::Failed:
        return ui::VectorImageKey::FromPath("Common/Error");
    case TerrainScriptBrushState::None:
    case TerrainScriptBrushState::Blocked:
    case TerrainScriptBrushState::PaintLayerMissing:
        break;
    }

    return ui::VectorImageKey::FromPath("Common/Warning");
}

} // namespace

TerrainScriptBrushRow::TerrainScriptBrushRow(Allocator& allocator, TerrainScriptBrushListView& view,
                                             SharedPtr<TerrainScriptBrushCommands> commands,
                                             ObjectHandle brush) noexcept
    : TerrainLayerRowFrame(allocator), allocator_(allocator), view_(view),
      commands_(Move(commands)), brush_(brush) {
    BindSelected(Delegate<bool()>::CreateLambda(
        [this]() noexcept { return commands_->IsSelected(brush_); }));
}

TerrainScriptBrushRow::~TerrainScriptBrushRow() noexcept = default;

// --- 칸

Result<void> TerrainScriptBrushRow::Initialize() noexcept {
    if (eye_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto cells = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    auto made = cells.Value()->SetSpacing(BrushRowCellGap);
    if (made) {
        made = MakeStartCells(*cells.Value());
    }

    if (made) {
        made = MakeNameCell(*cells.Value());
    }

    if (made) {
        made = MakeAffectsButtons(*cells.Value());
    }

    if (made) {
        made = SetPadding(BrushRowPadding);
    }

    return made ? TryAddChild(cells.Value()) : Move(made);
}

Result<void> TerrainScriptBrushRow::MakeStartCells(ui::HorizontalStack& cells) noexcept {
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto eye = MakeTerrainLayerIconButton(allocator_, commands_->RowUi().shaper,
                                          ui::VectorImageKey::FromPath("Common/Visible"),
                                          Text(BrushRowEyeTip));
    if (!handle || !eye) {
        return Result<void>::Failure(!handle ? handle.Error() : eye.Error());
    }

    // 칸은 줄보다 오래 남을 수 있으므로 줄을 잡지 않는다.
    eye.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
        [commands = commands_, brush = brush_]() noexcept { commands->ToggleVisible(brush); }));
    handle.Value()->SetDesiredSize(BrushRowHandleSize);
    auto made = handle.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(
        ui::VectorImageKey::FromPath("Terrain/DragHandle"), BrushRowHandleSize));
    if (made) {
        made = cells.TryAddSlot(handle.Value(), BrushRowCentered);
    }

    if (made) {
        made = cells.TryAddSlot(eye.Value(), BrushRowCentered);
    }

    if (made) {
        eye_ = eye.Value();
    }

    return made;
}

Result<void> TerrainScriptBrushRow::MakeNameCell(ui::HorizontalStack& cells) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto name =
        ui::MakePlainLabel(allocator_, row.shaper, Text::FromValue(StringView()), row.fontSize);
    auto state = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!name || !state) {
        return Result<void>::Failure(!name ? name.Error() : state.Error());
    }

    // 좁으면 뒤의 칸을 덮지 않게 자른다.
    name.Value()->SetClipping(ui::ElementClipping::OnDemand);
    state.Value()->SetDesiredSize(BrushRowIconSize);
    state.Value()->SetVisibility(ui::Visibility::Collapsed);
    auto made = cells.TryAddSlot(name.Value(), BrushRowFill);
    if (made) {
        made = cells.TryAddSlot(state.Value(), BrushRowCentered);
    }

    if (made) {
        name_ = name.Value();
        state_ = state.Value();
    }

    return made;
}

Result<void> TerrainScriptBrushRow::MakeAffectsButtons(ui::HorizontalStack& cells) noexcept {
    for (usize index = 0; index < TargetCount; ++index) {
        const BrushRowToggle& toggle = BrushRowToggles[index];
        auto button = MakeTerrainLayerIconButton(allocator_, commands_->RowUi().shaper, toggle.icon,
                                                 Text(toggle.toolTip));
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [commands = commands_, brush = brush_,
             target = static_cast<TerrainBrushTarget>(index)]() noexcept {
                commands->ToggleAffects(brush, target);
            }));
        if (auto added = cells.TryAddSlot(button.Value(), BrushRowCentered); !added) {
            return added;
        }

        affects_[index] = button.Value();
    }

    return Result<void>::Success();
}

// --- 값 맞추기

Result<void> TerrainScriptBrushRow::Sync(const TerrainScriptBrushEntry& entry) noexcept {
    if (!eye_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const editor::InspectorRowUi& row = commands_->RowUi();
    auto synced = SetTerrainLayerButtonIcon(
        *eye_, ui::VectorImageKey::FromPath(entry.isVisible ? "Common/Visible" : "Common/Hidden"));
    if (synced) {
        synced = ui::BindPlainLabel(*name_, row.shaper, Text::FromValue(entry.label.View()),
                                    row.fontSize);
    }

    for (usize index = 0; synced && index < TargetCount; ++index) {
        const bool isOn = entry.Affects(static_cast<TerrainBrushTarget>(index));
        synced = SetTerrainLayerButtonIcon(*affects_[index], BrushRowToggles[index].icon,
                                           isOn ? 1.0f : BrushRowOffOpacity);
    }

    return synced ? SyncState(entry) : Move(synced);
}

Result<void> TerrainScriptBrushRow::SyncState(const TerrainScriptBrushEntry& entry) noexcept {
    const bool isShown = entry.state != TerrainScriptBrushState::None;
    state_->SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!isShown) {
        return Result<void>::Success();
    }

    auto synced = state_->SetStyleBrush(
        ui::StyleBrush::SvgForeground(BrushStateIcon(entry.state), BrushRowIconSize));
    return synced ? commands_->SyncToolTip(*state_, stateTip_,
                                           TerrainScriptBrushStateText(entry.state, entry.reason))
                  : Move(synced);
}

// --- 누름과 끌기

void TerrainScriptBrushRow::OnRowClicked() noexcept {
    commands_->Select(brush_);
}

void TerrainScriptBrushRow::OnRowMenu(const ui::PointerEvent& event) noexcept {
    view_.OpenMenu(brush_, event);
}

bool TerrainScriptBrushRow::CanDragRow() const noexcept {
    return commands_->CanMove();
}

SharedPtr<editor::EditorDragOperation> TerrainScriptBrushRow::BeginRowDrag() noexcept {
    TerrainEditMode* const mode = commands_->Mode();
    const TerrainScriptBrushEntry* const entry = commands_->Find(brush_);
    if (entry == nullptr) {
        return {};
    }

    auto drag = SharedPtr<TerrainScriptBrushDragOperation>::TryMake(
        allocator_, commands_->RowUi().shaper, mode->TerrainGuid(), mode->ScriptBrushList().Layer(),
        brush_);
    if (!drag) {
        Log::Warning(LogTerrainEditor, "The script brush could not be dragged: {Error}",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(Text::FromValue(entry->label.View()));
    return drag.Value();
}

TerrainLayerRowFrame::DropPlace
TerrainScriptBrushRow::FindDropPlace(const ui::DragOperation& drag) const noexcept {
    const auto* const brush = ui::DragOperationCast<TerrainScriptBrushDragOperation>(&drag);
    // 끄는 동안 다른 지형이나 layer를 고르면 이 목록의 줄이 아니다.
    if (brush == nullptr || commands_->Find(brush->Brush()) == nullptr || !commands_->CanMove()) {
        return {};
    }

    // 제자리에 놓는 것도 받는다. 바뀌는 것이 없으므로 선은 보이지 않는다.
    return {.isAccepted = true,
            .isBelow = brush->Brush() == brush_
                           ? Optional<bool>()
                           : Optional<bool>(commands_->GoesBelow(brush->Brush(), brush_))};
}

void TerrainScriptBrushRow::DropRow(const ui::DragOperation& drag) noexcept {
    if (const auto* const brush = ui::DragOperationCast<TerrainScriptBrushDragOperation>(&drag)) {
        commands_->MoveTo(brush->Brush(), brush_);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
