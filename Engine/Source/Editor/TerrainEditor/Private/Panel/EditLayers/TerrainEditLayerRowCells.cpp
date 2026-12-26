// Edit Layers의 줄에 있는 칸(Docs/Design/Terrain 8.11.3절): 손잡이와 종류, 잠금과 보임, 이름, 알파,
// 보기와 지우기.
#include "TerrainEditLayerRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../Layers/TerrainLayerIconButton.h"
#include "TerrainEditLayerCommands.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral EditRowLockTip =
    Loc("TerrainEditor.EditLayers.Lock.ToolTip", "Locks the current layer");
constexpr TextLiteral EditRowInspectTip = Loc("TerrainEditor.EditLayers.Inspect.ToolTip",
                                              "Inspect the edit layer in the Inspector panel");
constexpr TextLiteral EditRowAlphaText = Loc("TerrainEditor.EditLayers.Alpha", "Alpha");

constexpr Vec4 EditRowPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr float EditRowCellGap = 4.0f;
constexpr Vec2 EditRowHandleSize{8.0f, 16.0f};
constexpr Vec2 EditRowIconSize{16.0f, 16.0f};
constexpr float EditRowAlphaWidth = 60.0f;
constexpr double EditRowAlphaStep = 0.01;
constexpr int32 EditRowAlphaMinDigits = 1;
constexpr int32 EditRowAlphaMaxDigits = 3;
constexpr ui::StackSlot EditRowCentered{.alignment = ui::StackAlignment::Center};
constexpr ui::StackSlot EditRowFill{.rule = ui::StackSizeRule::Fill,
                                    .alignment = ui::StackAlignment::Center};

// 줄의 layer로 command를 부르는 함수다. 칸은 줄보다 오래 남을 수 있으므로 줄을 잡지 않는다.
template <typename Command>
Delegate<void()> EditRowCall(const SharedPtr<TerrainEditLayerCommands>& commands, const Guid& layer,
                             const Command&) noexcept {
    return Delegate<void()>::CreateLambda(
        [commands, layer]() noexcept { Command{}(*commands, layer); });
}

} // namespace

Result<void> TerrainEditLayerRow::Initialize(const TerrainEditLayerEntry& entry) noexcept {
    if (delete_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto cells = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    auto made = cells.Value()->SetSpacing(EditRowCellGap);
    if (made) {
        made = MakeKindCells(*cells.Value(), entry);
    }

    if (made) {
        made = MakeStateButtons(*cells.Value());
    }

    if (made) {
        made = MakeNameCell(*cells.Value());
    }

    if (made) {
        made = MakeAlphaCell(*cells.Value());
    }

    if (made) {
        made = MakeEndButtons(*cells.Value());
    }

    if (made) {
        made = SetPadding(EditRowPadding);
    }

    return made ? TryAddChild(cells.Value()) : Move(made);
}

Result<void> TerrainEditLayerRow::MakeKindCells(ui::HorizontalStack& cells,
                                                const TerrainEditLayerEntry& entry) noexcept {
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!handle || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    handle.Value()->SetDesiredSize(EditRowHandleSize);
    icon.Value()->SetDesiredSize(EditRowIconSize);
    auto made = handle.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(
        ui::VectorImageKey::FromPath("Terrain/DragHandle"), EditRowHandleSize));
    if (made) {
        made = icon.Value()->SetStyleBrush(
            ui::StyleBrush::SvgForeground(commands_->KindIcon(entry.kind), EditRowIconSize));
    }

    if (made) {
        made = ui::SetTextToolTip(*icon.Value(), allocator_, commands_->RowUi().shaper,
                                  commands_->KindHelp(entry.kind));
    }

    if (made) {
        made = cells.TryAddSlot(handle.Value(), EditRowCentered);
    }

    return made ? cells.TryAddSlot(icon.Value(), EditRowCentered) : Move(made);
}

Result<void> TerrainEditLayerRow::MakeStateButtons(ui::HorizontalStack& cells) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = commands_->RowUi().shaper;
    auto lock =
        MakeTerrainLayerIconButton(allocator_, shaper, ui::icons::Unlock, Text(EditRowLockTip));
    auto eye = MakeTerrainLayerIconButton(allocator_, shaper,
                                          ui::VectorImageKey::FromPath("Common/Visible"), Text());
    if (!lock || !eye) {
        return Result<void>::Failure(!lock ? lock.Error() : eye.Error());
    }

    lock.Value()->SetOnClicked(EditRowCall(
        commands_, layer_, [](TerrainEditLayerCommands& commands, const Guid& layer) noexcept {
            commands.ToggleLocked(layer);
        }));
    eye.Value()->SetOnClicked(EditRowCall(
        commands_, layer_, [](TerrainEditLayerCommands& commands, const Guid& layer) noexcept {
            commands.ToggleVisible(layer);
        }));
    auto made = cells.TryAddSlot(lock.Value(), EditRowCentered);
    if (made) {
        made = cells.TryAddSlot(eye.Value(), EditRowCentered);
    }

    if (made) {
        lock_ = lock.Value();
        eye_ = eye.Value();
    }

    return made;
}

Result<void> TerrainEditLayerRow::MakeNameCell(ui::HorizontalStack& cells) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto name = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, row.shaper,
                                                           row.platform);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const SharedPtr<TerrainEditLayerCommands> commands = commands_;
    const Guid layer = layer_;
    auto made = name.Value()->Initialize(
        {.text = {},
         .fontSize = row.fontSize,
         .isSelected = Delegate<bool()>::CreateLambda(
             [commands, layer]() noexcept { return commands->IsSelected(layer); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [commands, layer](StringView text, Text& problem) noexcept {
                 return commands->CheckName(layer, text, problem);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [commands, layer](StringView text, ui::TextCommitReason reason) noexcept {
                 if (reason != ui::TextCommitReason::Cleared) {
                     commands->Rename(layer, text);
                 }
             })});
    if (made) {
        made = cells.TryAddSlot(name.Value(), EditRowFill);
    }

    if (made) {
        // 좁으면 알파 칸을 덮지 않게 자른다.
        name.Value()->SetClipping(ui::ElementClipping::OnDemand);
        name_ = name.Value();
    }

    return made;
}

Result<void> TerrainEditLayerRow::MakeAlphaCell(ui::HorizontalStack& cells) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, row.shaper, Text(EditRowAlphaText), row.fontSize);
    auto box =
        SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, row.shaper, row.platform);
    if (!line || !label || !box) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(row.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Float);
    }

    if (made) {
        made = entry.SetDelta(EditRowAlphaStep);
    }

    if (made) {
        made = entry.SetFractionalDigits(EditRowAlphaMinDigits, EditRowAlphaMaxDigits);
    }

    if (made) {
        made = entry.Spin()->SetMinDesiredWidth(EditRowAlphaWidth);
    }

    if (made) {
        made = line.Value()->SetSpacing(EditRowCellGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), EditRowCentered);
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), EditRowCentered);
    }

    if (made) {
        made = cells.TryAddSlot(line.Value(), EditRowCentered);
    }

    if (made) {
        alphaCell_ = line.Value();
        alpha_ = box.Value();
        HookAlpha();
    }

    return made;
}

void TerrainEditLayerRow::HookAlpha() noexcept {
    const SharedPtr<TerrainEditLayerCommands> commands = commands_;
    const Guid layer = layer_;
    // 단추와 같이 칸은 자기를 강하게 잡지 않는다.
    alpha_->SetOnDragBegin(Delegate<void()>::CreateLambda(
        [commands, layer, cell = WeakPtr<ui::Element>(alpha_)]() noexcept {
            commands->BeginAlpha(layer, cell);
        }));
    alpha_->SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [commands](double value) noexcept { commands->DragAlpha(value); }));
    alpha_->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [commands, layer](double value, ui::SpinCommitReason) noexcept {
            commands->CommitAlpha(layer, value);
        }));
    alpha_->SetOnDragEnd(Delegate<void(double)>::CreateLambda(
        [commands](double) noexcept { commands->EndAlpha(); }));
}

Result<void> TerrainEditLayerRow::MakeEndButtons(ui::HorizontalStack& cells) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = commands_->RowUi().shaper;
    auto inspect =
        MakeTerrainLayerIconButton(allocator_, shaper, ui::icons::Search, Text(EditRowInspectTip));
    auto erase = MakeTerrainLayerIconButton(allocator_, shaper, ui::icons::Delete, Text());
    if (!inspect || !erase) {
        return Result<void>::Failure(!inspect ? inspect.Error() : erase.Error());
    }

    inspect.Value()->SetOnClicked(EditRowCall(
        commands_, layer_, [](TerrainEditLayerCommands& commands, const Guid& layer) noexcept {
            commands.Inspect(layer);
        }));
    // 단추는 자기 함수보다 오래 산다.
    erase.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
        [commands = commands_, layer = layer_, from = erase.Value().Get()]() noexcept {
            commands->AskDelete(layer, *from);
        }));
    auto made = cells.TryAddSlot(inspect.Value(), EditRowCentered);
    if (made) {
        made = cells.TryAddSlot(erase.Value(), EditRowCentered);
    }

    if (made) {
        inspect_ = inspect.Value();
        delete_ = erase.Value();
    }

    return made;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
