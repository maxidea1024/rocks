// 지형 패널의 Import/Export 줄(Docs/Design/Terrain 8.9.8절 TN7g3, 8.10.6절 TN8e2): 방식 전환,
// 높이의 체크와 내보낼 파일, 단추와 알림. 가져올 파일과 크기 후보의 칸은 New와 같고
// (TerrainPanelNewCells.cpp), 칠 layer의 줄은 TerrainLayerFileRows가 만든다.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "Layers/TerrainLayerFileRows.h"
#include "TerrainPathCell.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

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
        "Import the checked files into the selected edit layer of the terrain.");
constexpr TextLiteral TransferExportText = Loc("TerrainEditor.Panel.Transfer.Export", "Export");
constexpr TextLiteral TransferExportModeTip =
    Loc("TerrainEditor.Panel.Transfer.Export.ToolTip",
        "Export the checked heightmap and layers of the terrain to files.");
constexpr TextLiteral TransferExportFileText =
    Loc("TerrainEditor.Panel.Transfer.ExportFile", "Heightmap Export File");
constexpr TextLiteral TransferExportFileTip =
    Loc("TerrainEditor.Panel.Transfer.ExportFile.ToolTip",
        "The file that the heights of the terrain are written to.");
constexpr TextLiteral TransferBrowseTip =
    Loc("TerrainEditor.Panel.Transfer.ExportFile.Browse", "Choose where to save the heightmap.");
constexpr TextLiteral TransferImportFileText = Loc("TerrainEditor.Panel.File", "Heightmap File");
constexpr TextLiteral TransferHeightmapTip =
    Loc("TerrainEditor.Panel.Transfer.Heightmap.ToolTip", "Import or export the heightmap.");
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
        added = fileRows_->AddRows(layout, TransferCategory);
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
                         .make = &TerrainPanelLayout::MakeExportFileCell,
                         .makeName = &TerrainPanelLayout::MakeHeightmapName});
    if (added && shape_.splitsExport) {
        added = AddField(layout, category, "flipYAxis");
    }

    if (added && shape_.hasRegions) {
        added = AddField(layout, category, "exportSingleFile");
    }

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

// --- 높이의 체크

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeHeightmapName(Allocator& allocator) noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(
        allocator, rowUi_.shaper,
        Text(shape_.isExporting ? TransferExportFileText : TransferImportFileText),
        rowUi_.fontSize);
    if (!line || !check || !label) {
        return ElementResult::Failure(!line    ? line.Error()
                                      : !check ? check.Error()
                                               : label.Error());
    }

    auto made =
        ui::SetTextToolTip(*check.Value(), allocator, rowUi_.shaper, Text(TransferHeightmapTip));
    if (made) {
        made = line.Value()->SetSpacing(TransferCellGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(check.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakPtr<TerrainPanelLayout>(WeakFromThis())](ui::CheckState state) noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                self->mode_->SetUsesHeightmapFile(state == ui::CheckState::Checked);
            }
        }));
    return Keep(line.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [target = check.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        LogSync(target->SetState(settings.usesHeightmapFile
                                                     ? ui::CheckState::Checked
                                                     : ui::CheckState::Unchecked));
                    }));
}

// --- 내보낼 파일

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeExportFileCell(Allocator& allocator) noexcept {
    return MakePathCell(allocator, {.field = &TerrainToolSettings::heightmapExportFile,
                                    .shown = &TerrainPanelLayout::shownExportPath_,
                                    .browseTip = TransferBrowseTip,
                                    .browse = &TerrainPanelLayout::PressBrowseExport,
                                    .enabledBy = &TerrainToolSettings::usesHeightmapFile,
                                    .choose = &TerrainEditMode::ChooseExportFile});
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakePathCell(Allocator& allocator,
                                                                   const PathCell& cell) noexcept {
    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    (this->*cell.shown).Clear();
    auto made = MakeTerrainPathCell(
        allocator, rowUi_,
        {.path = {},
         .browseTip = Text(cell.browseTip),
         .onBrowse = Delegate<void()>::CreateLambda([weak, browse = cell.browse]() noexcept {
             const SharedPtr<TerrainPanelLayout> self = weak.Lock();
             if (self && self->mode_ != nullptr) {
                 (self.Get()->*browse)();
             }
         })});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    made.Value().box->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, choose = cell.choose](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                if (self && self->mode_ != nullptr && reason != ui::TextCommitReason::Cleared) {
                    (self->mode_->*choose)(text);
                }
            }));
    const auto sync =
        [this, cell, box = made.Value().box.Get(),
         browse = made.Value().browse.Get()](const TerrainToolSettings& settings) noexcept {
            LogSync(ShowTerrainPath(allocator_, rowUi_.shaper, (settings.*cell.field).View(),
                                    this->*cell.shown, *box));
            const bool isEnabled = cell.enabledBy == nullptr || settings.*cell.enabledBy;
            box->SetEnabled(isEnabled);
            browse->SetEnabled(isEnabled);
        };
    auto kept = Delegate<void(const TerrainToolSettings&)>::TryCreateLambda(allocator_, sync);
    return kept ? Keep(made.Value().line, Move(kept.Value()))
                : ElementResult::Failure(kept.Error());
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
                                       target->SetEnabled(isExporting ? mode_->CanExportFiles()
                                                                      : mode_->CanImportFiles());
                                   }));
}

void TerrainPanelLayout::PressTransfer() noexcept {
    if (mode_->IsExporting()) {
        mode_->ExportFiles();
    } else if (const SharedPtr<ui::Element> from = transferButton_.Lock()) {
        mode_->ImportFiles(*from);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
