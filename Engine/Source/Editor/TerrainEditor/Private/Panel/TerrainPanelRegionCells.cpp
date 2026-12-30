// 지형 패널의 Copy/Paste 도구 줄(Docs/Design/Terrain 8.9.7절): 복사, 맞추기, 비우기 단추, 상자의
// 파일(8.9.8절, 8.10.6절), 상자를 맞추는 간격.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "Layers/TerrainLayerFileRows.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks {

namespace {

constexpr TextLiteral RegionCopyText = Loc("TerrainEditor.Panel.Region.Copy", "Copy Data to Gizmo");
constexpr TextLiteral RegionCopyTip =
    Loc("TerrainEditor.Panel.Region.Copy.ToolTip",
        "Copies the data within the gizmo bounds to the gizmo taking into account any masking "
        "from selected regions.");
constexpr TextLiteral RegionFitText =
    Loc("TerrainEditor.Panel.Region.Fit", "Fit Gizmo to Selected Regions");
constexpr TextLiteral RegionFitTip =
    Loc("TerrainEditor.Panel.Region.Fit.ToolTip",
        "Positions and resizes the gizmo so that it completely encompasses all region selections, "
        "or the selected components when no region is selected.");
constexpr TextLiteral RegionFitHeightsText =
    Loc("TerrainEditor.Panel.Region.FitHeights", "Fit Height Values to Gizmo Size");
constexpr TextLiteral RegionFitHeightsTip =
    Loc("TerrainEditor.Panel.Region.FitHeights.ToolTip",
        "Scales the data in the gizmo to fit the gizmo's Z size");
constexpr TextLiteral RegionClearText = Loc("TerrainEditor.Panel.Region.Clear", "Clear Gizmo Data");
constexpr TextLiteral RegionClearTip =
    Loc("TerrainEditor.Panel.Region.Clear.ToolTip", "Clears the gizmo of any copied data.");

constexpr float RegionFileGap = 4;
constexpr TextLiteral RegionFilesText =
    Loc("TerrainEditor.Panel.Region.Files", "Gizmo Import / Export");
constexpr TextLiteral RegionFileText =
    Loc("TerrainEditor.Panel.Region.File", "Gizmo Heightmap File");
constexpr TextLiteral RegionFileTip =
    Loc("TerrainEditor.Panel.Region.File.ToolTip",
        "The heightmap file to import into the gizmo. It is fitted to the size of the gizmo.");
constexpr TextLiteral RegionFileBrowseTip =
    Loc("TerrainEditor.Panel.Region.File.Browse", "Choose the heightmap file to import.");
constexpr TextLiteral RegionImportText = Loc("TerrainEditor.Panel.Region.Import", "Import");
constexpr TextLiteral RegionImportTip =
    Loc("TerrainEditor.Panel.Region.Import.ToolTip",
        "Imports the heightmap file and the checked layer files into the gizmo. This replaces the "
        "copied data.");
constexpr TextLiteral RegionExportText = Loc("TerrainEditor.Panel.Region.Export", "Export");
constexpr TextLiteral RegionExportTip =
    Loc("TerrainEditor.Panel.Region.Export.ToolTip",
        "Exports the copied heights and painted layers from the gizmo. Each is written to its own "
        "file.");
constexpr TextLiteral RegionFileActionsText =
    Loc("TerrainEditor.Panel.Region.FileActions", "Import or Export Gizmo");

constexpr TextLiteral RegionSnapTexts[] = {
    Loc("TerrainEditor.Panel.Region.Snap.None", "None"),
    Loc("TerrainEditor.Panel.Region.Snap.Component", "Component"),
    Loc("TerrainEditor.Panel.Region.Snap.Vertex", "Vertex")};
// 항목을 가르는 글이다. 화면 글은 위의 것이다. 차례는 TerrainRegionSnap의 값과 같다.
constexpr StringView RegionSnapKeys[] = {"None", "Component", "Vertex"};

} // namespace

// 차례는 UE FLandscapeEditorDetailCustomization_CopyPaste와 같다.
Result<void> TerrainPanelLayout::AddRegionButtons(editor::InspectorLayoutBuilder& layout,
                                                  StringView category) noexcept {
    struct Button {
        StringView tag;
        TextLiteral name;
        ElementResult (TerrainPanelLayout::*make)(Allocator&) noexcept;
    };

    const Button buttons[] = {
        {"RegionCopy", RegionCopyText, &TerrainPanelLayout::MakeRegionCopy},
        {"RegionFit", RegionFitText, &TerrainPanelLayout::MakeRegionFit},
        {"RegionFitHeights", RegionFitHeightsText, &TerrainPanelLayout::MakeRegionFitHeights},
        {"RegionClear", RegionClearText, &TerrainPanelLayout::MakeRegionClear}};
    for (const Button& button : buttons) {
        auto added = AddRow(layout, category,
                            {.tag = button.tag,
                             .name = Text(button.name),
                             .toolTip = {},
                             .make = button.make,
                             .isWhole = true});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionCopy(Allocator& allocator) noexcept {
    return MakeWideButton(allocator, Text(RegionCopyText), Text(RegionCopyTip),
                          &TerrainPanelLayout::PressRegionCopy,
                          [](const TerrainEditMode&) noexcept { return true; });
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeRegionFit(Allocator& allocator) noexcept {
    return MakeWideButton(allocator, Text(RegionFitText), Text(RegionFitTip),
                          &TerrainPanelLayout::PressRegionFit,
                          [](const TerrainEditMode& mode) noexcept { return mode.CanFitRegion(); });
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionFitHeights(Allocator& allocator) noexcept {
    return MakeWideButton(
        allocator, Text(RegionFitHeightsText), Text(RegionFitHeightsTip),
        &TerrainPanelLayout::PressRegionFitHeights,
        [](const TerrainEditMode& mode) noexcept { return mode.HasCopiedRegion(); });
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionClear(Allocator& allocator) noexcept {
    return MakeWideButton(
        allocator, Text(RegionClearText), Text(RegionClearTip),
        &TerrainPanelLayout::PressRegionClear,
        [](const TerrainEditMode& mode) noexcept { return mode.HasCopiedRegion(); });
}

void TerrainPanelLayout::PressRegionCopy() noexcept {
    mode_->CopyRegion(false);
}

void TerrainPanelLayout::PressRegionFit() noexcept {
    mode_->FitRegion();
}

void TerrainPanelLayout::PressRegionFitHeights() noexcept {
    mode_->FitRegionHeights();
}

void TerrainPanelLayout::PressRegionClear() noexcept {
    mode_->ClearCopiedRegion();
}

// --- 상자의 파일

Result<void> TerrainPanelLayout::AddRegionFiles(editor::InspectorLayoutBuilder& layout,
                                                StringView category) noexcept {
    Array<editor::InspectorCustomRow> rows(allocator_);
    auto made = rows.TryPushBack(MakeRow({.tag = "RegionFile",
                                          .name = Text(RegionFileText),
                                          .toolTip = Text(RegionFileTip),
                                          .make = &TerrainPanelLayout::MakeRegionFileCell}));
    if (made) {
        made = fileRows_->MakeRows(rowUi_, rows);
    }

    if (made) {
        made = rows.TryPushBack(MakeRow({.tag = "RegionFileActions",
                                         .name = Text(RegionFileActionsText),
                                         .toolTip = {},
                                         .make = &TerrainPanelLayout::MakeRegionFileButtons,
                                         .isWhole = true}));
    }

    if (!made) {
        return made;
    }

    editor::InspectorCustomGroup group;
    group.tag = "RegionFiles";
    group.name = Text(RegionFilesText);
    group.advanced = true;
    group.rows = rows.View();
    return layout.AddCustomGroup(category, Move(group));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionFileCell(Allocator& allocator) noexcept {
    return MakePathCell(allocator, {.field = &TerrainToolSettings::regionHeightmapFile,
                                    .shown = &TerrainPanelLayout::shownRegionPath_,
                                    .browseTip = RegionFileBrowseTip,
                                    .browse = &TerrainPanelLayout::PressBrowseRegion,
                                    .choose = &TerrainEditMode::ChooseRegionFile});
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionFileButtons(Allocator& allocator) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto import = MakeWideButton(
        allocator, Text(RegionImportText), Text(RegionImportTip),
        &TerrainPanelLayout::PressRegionImport,
        [](const TerrainEditMode& mode) noexcept { return mode.CanImportRegionFile(); });
    auto save = MakeWideButton(
        allocator, Text(RegionExportText), Text(RegionExportTip),
        &TerrainPanelLayout::PressRegionExport,
        [](const TerrainEditMode& mode) noexcept { return mode.CanExportRegionFile(); });
    auto notice = MakeNotice(allocator);
    if (!stack || !import || !save || !notice) {
        return ElementResult::Failure(!stack    ? stack.Error()
                                      : !import ? import.Error()
                                      : !save   ? save.Error()
                                                : notice.Error());
    }

    auto made = stack.Value()->TryAddSlot(import.Value(), {});
    if (made) {
        made = stack.Value()->TryAddSlot(save.Value(), {.before = RegionFileGap});
    }

    if (made) {
        made = stack.Value()->TryAddSlot(notice.Value(), {.before = RegionFileGap});
    }

    return made ? ElementResult::Success(stack.Value()) : ElementResult::Failure(made.Error());
}

void TerrainPanelLayout::PressBrowseRegion() noexcept {
    browseRegion_.ExecuteIfBound();
}

void TerrainPanelLayout::PressRegionImport() noexcept {
    mode_->ImportRegionFile();
}

void TerrainPanelLayout::PressRegionExport() noexcept {
    if (isSavingRegion_.IsBound() && isSavingRegion_.Execute()) {
        return;
    }

    regionExport_.Start(*mode_);
    ContinueRegionExport();
}

void TerrainPanelLayout::ExportRegion(StringView path) noexcept {
    if (mode_ != nullptr) {
        regionExport_.Take(path);
        ContinueRegionExport();
    }
}

void TerrainPanelLayout::ContinueRegionExport() noexcept {
    // 이미 쓸 수 없게 된 것을 더 묻지 않는다.
    if (!mode_->CheckRegionExport(regionExport_.Files())) {
        regionExport_.Clear();
        return;
    }

    if (const TerrainRegionExport::Item* item = regionExport_.Current()) {
        const auto previous = Path::Directory(regionExport_.Previous());
        const bool hasPrevious = previous && !previous.Value().IsEmpty();
        saveRegion_.ExecuteIfBound(hasPrevious ? previous.Value() : mode_->ImportFolder(), *item);
        return;
    }

    if (regionExport_.IsDone()) {
        mode_->ExportRegionFiles(regionExport_.Files());
    }

    regionExport_.Clear();
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRegionSnapCell(Allocator& allocator) noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    // 보통 값 편집기로는 간격만 바뀐다. 상자도 바로 맞춘다(UE).
    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    auto made = combo.Value()->Initialize(
        {.options = Span<const StringView>(RegionSnapKeys),
         .fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [weak](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                 if (self && self->mode_ != nullptr && index >= 0 &&
                     cause != ui::SelectionCause::Direct) {
                     self->mode_->SetRegionSnap(static_cast<TerrainRegionSnap>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [](usize index) noexcept { return Text(RegionSnapTexts[index]); })});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    return Keep(combo.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [target = combo.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        const int32 selected = static_cast<int32>(settings.region.snap);
                        if (target->SelectedIndex() != selected) {
                            LogSync(target->Select(selected));
                        }
                    }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
