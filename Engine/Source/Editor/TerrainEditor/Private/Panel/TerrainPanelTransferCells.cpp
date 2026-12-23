// 지형 패널의 Import/Export 줄(Docs/Design/Terrain 8.9.8절 TN7g3): 방식 전환, 내보낼 파일, 단추와
// 알림. 가져올 파일과 크기 후보의 칸은 New와 같다(TerrainPanelNewCells.cpp).
#include "TerrainPanelLayout.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

namespace {

constexpr float TransferCellGap = 4;

constexpr StringView TransferCategory("Import Export");
constexpr TextLiteral TransferCategoryText =
    Loc("TerrainEditor.Panel.Category.Transfer", "Import / Export");

constexpr TextLiteral TransferModeText = Loc("TerrainEditor.Panel.Transfer.Mode", "Mode");
constexpr TextLiteral TransferImportText = Loc("TerrainEditor.Panel.Transfer.Import", "Import");
constexpr TextLiteral TransferImportModeTip =
    Loc("TerrainEditor.Panel.Transfer.Import.ToolTip",
        "Import a heightmap file into the selected edit layer of the terrain.");
constexpr TextLiteral TransferExportText = Loc("TerrainEditor.Panel.Transfer.Export", "Export");
constexpr TextLiteral TransferExportModeTip =
    Loc("TerrainEditor.Panel.Transfer.Export.ToolTip",
        "Export the heights of the terrain to a heightmap file.");
constexpr TextLiteral TransferExportFileText =
    Loc("TerrainEditor.Panel.Transfer.ExportFile", "Heightmap Export File");
constexpr TextLiteral TransferExportFileTip =
    Loc("TerrainEditor.Panel.Transfer.ExportFile.ToolTip",
        "The file that the heights of the terrain are written to.");
constexpr TextLiteral TransferFileHint =
    Loc("TerrainEditor.Panel.Transfer.File.Hint", "(Please specify a file)");
constexpr TextLiteral TransferBrowseText = Invariant("...");
constexpr TextLiteral TransferBrowseTip =
    Loc("TerrainEditor.Panel.Transfer.ExportFile.Browse", "Choose where to save the heightmap.");
constexpr TextLiteral TransferActionText =
    Loc("TerrainEditor.Panel.Transfer.Action", "Import or Export");

} // namespace

// 차례는 UE FLandscapeEditorDetailCustomization_ImportExport와 같다. Import Position은 UE에 없다.
Result<void> TerrainPanelLayout::AddTransferRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(TransferCategory, editor::InspectorCategoryPriority::Default,
                                     Text(TransferCategoryText));
    if (added) {
        added = AddRow(layout, TransferCategory,
                       {.tag = "TransferMode",
                        .name = Text(TransferModeText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeTransferSwitch,
                        .isWhole = true});
    }

    if (added) {
        added = shape_.isExporting ? AddExportFields(layout, TransferCategory)
                                   : AddImportFields(layout, TransferCategory);
    }

    if (added) {
        added = AddRow(layout, TransferCategory,
                       {.tag = "TransferAction",
                        .name = Text(TransferActionText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeTransferButtons,
                        .isWhole = true});
    }

    return added;
}

Result<void> TerrainPanelLayout::AddImportFields(editor::InspectorLayoutBuilder& layout,
                                                 StringView category) noexcept {
    auto added = AddFileRow(layout, category);
    for (const StringView field : {StringView("importTransform"), StringView("importPosition")}) {
        if (added) {
            added = AddField(layout, category, field);
        }
    }

    return added ? AddFileSizeRows(layout, category) : Move(added);
}

Result<void> TerrainPanelLayout::AddExportFields(editor::InspectorLayoutBuilder& layout,
                                                 StringView category) noexcept {
    auto added = AddRow(layout, category,
                        {.tag = "HeightmapExportFile",
                         .name = Text(TransferExportFileText),
                         .toolTip = Text(TransferExportFileTip),
                         .make = &TerrainPanelLayout::MakeExportFileCell});
    return added ? AddField(layout, category, "exportEditLayer") : Move(added);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeTransferSwitch(Allocator& allocator) noexcept {
    const ui::SegmentOption options[] = {
        {.value = 0, .text = Text(TransferImportText), .toolTip = Text(TransferImportModeTip)},
        {.value = 1, .text = Text(TransferExportText), .toolTip = Text(TransferExportModeTip)}};
    return MakeModeSwitch(allocator, Span<const ui::SegmentOption>(options),
                          &TerrainEditMode::IsExporting, &TerrainEditMode::SetExporting);
}

// --- 내보낼 파일

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeExportFileCell(Allocator& allocator) noexcept {
    return MakePathCell(allocator, {.field = &TerrainToolSettings::heightmapExportFile,
                                    .shown = &TerrainPanelLayout::shownExportPath_,
                                    .browseTip = TransferBrowseTip,
                                    .browse = &TerrainPanelLayout::PressBrowseExport,
                                    .choose = &TerrainEditMode::ChooseExportFile});
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakePathCell(Allocator& allocator,
                                                                   const PathCell& cell) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform, false);
    auto browse =
        MakeButton(allocator, Text(TransferBrowseText), Text(cell.browseTip), false, cell.browse);
    if (!row || !box || !browse) {
        return ElementResult::Failure(!row ? row.Error() : !box ? box.Error() : browse.Error());
    }

    String& shown = this->*cell.shown;
    shown.Clear();
    auto made = Result<void>::Success();
    Read([&](const TerrainToolSettings& settings) noexcept {
        made = shown.TryAssign((settings.*cell.field).View());
    });
    if (made) {
        made = box.Value()->Initialize(shown.View(), rowUi_.fontSize);
    }

    if (made) {
        made = box.Value()->Editor().SetHintText(Text(TransferFileHint));
    }

    if (made) {
        made = SetPathToolTip(shown.View(), *box.Value());
    }

    if (made) {
        made = row.Value()->TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                     .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = row.Value()->TryAddSlot(
            browse.Value(), {.before = TransferCellGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, choose = cell.choose](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                if (self && self->mode_ != nullptr && reason != ui::TextCommitReason::Cleared) {
                    (self->mode_->*choose)(text);
                }
            }));
    return Keep(row.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, field = cell.field, shownPath = cell.shown,
                     target = box.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        SyncPath((settings.*field).View(), this->*shownPath, *target);
                    }));
}

Result<void> TerrainPanelLayout::SetPathToolTip(StringView path,
                                                ui::EditableTextBox& box) noexcept {
    // 좁은 칸에서도 경로 전체를 볼 수 있다.
    return ui::SetTextToolTip(box, allocator_, rowUi_.shaper,
                              path.IsEmpty() ? Text(TransferFileHint) : Text::FromValue(path));
}

void TerrainPanelLayout::SyncPath(StringView path, String& shown,
                                  ui::EditableTextBox& box) noexcept {
    // 고치는 중인 글을 덮지 않는다.
    if (path == shown.View()) {
        return;
    }

    auto synced = shown.TryAssign(path);
    if (synced) {
        synced = box.Editor().SetText(shown.View());
    }

    if (synced) {
        synced = SetPathToolTip(shown.View(), box);
    }

    LogSync(synced);
}

void TerrainPanelLayout::PressBrowseExport() noexcept {
    browseExport_.ExecuteIfBound();
}

// --- 단추

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeTransferButtons(Allocator& allocator) noexcept {
    const bool isExporting = shape_.isExporting;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto spacer = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    auto notice = MakeNotice(allocator);
    auto button = MakeButton(allocator, Text(isExporting ? TransferExportText : TransferImportText),
                             Text(isExporting ? TransferExportModeTip : TransferImportModeTip),
                             true, &TerrainPanelLayout::PressTransfer);
    if (!stack || !row || !spacer || !notice || !button) {
        return ElementResult::Failure(!stack    ? stack.Error()
                                      : !row    ? row.Error()
                                      : !spacer ? spacer.Error()
                                      : !notice ? notice.Error()
                                                : button.Error());
    }

    auto made = row.Value()->TryAddSlot(spacer.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(button.Value(), {});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(row.Value(), {});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(notice.Value(), {.before = TransferCellGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    transferButton_ = button.Value();
    return Keep(stack.Value(), Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                                   [this, isExporting, target = button.Value().Get()](
                                       const TerrainToolSettings&) noexcept {
                                       target->SetEnabled(isExporting ? mode_->CanExportHeights()
                                                                      : mode_->CanImportHeights());
                                   }));
}

void TerrainPanelLayout::PressTransfer() noexcept {
    if (mode_->IsExporting()) {
        mode_->ExportHeights();
    } else if (const SharedPtr<ui::Element> from = transferButton_.Lock()) {
        mode_->ImportHeights(*from);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
