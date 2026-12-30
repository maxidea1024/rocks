// 지형 패널의 설정 줄(Docs/Design/Terrain 7.9.6절): 줄의 차례, 값 맞추기, component 붓 묶음. 새
// 지형의 칸은 TerrainPanelNewCells.cpp, Import/Export의 줄은 TerrainPanelTransferCells.cpp, Sculpt
// 탭과 Paint 탭의 줄은 TerrainPanelSculptRows.cpp, Splines의 줄은 TerrainPanelSplineCells.cpp다.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Mode/TerrainEditNotice.h"
#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTable.h"
#include "EditLayers/TerrainEditLayerCategory.h"
#include "EditLayers/TerrainEditLayerSection.h"
#include "ScriptBrush/TerrainScriptBrushCategory.h"
#include "ScriptBrush/TerrainScriptBrushSection.h"
#include "Layers/TerrainLayerFileRows.h"
#include "Layers/TerrainLayerSection.h"
#include "Layers/TerrainNewLayerRows.h"
#include "TerrainHeightDropperButton.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr StringView PanelNewCategory("New Terrain");
constexpr StringView PanelBrushCategory("Brush Settings");
constexpr StringView PanelScriptBrushToolCategory("Script Brush");
constexpr TextLiteral PanelScriptBrushToolCategoryText =
    Loc("TerrainEditor.Panel.Category.ScriptBrush", "Script Brush");
constexpr TextLiteral PanelNewCategoryText = Loc("TerrainEditor.Panel.Category.New", "New Terrain");
constexpr TextLiteral PanelBrushCategoryText =
    Loc("TerrainEditor.Panel.Category.Brush", "Brush Settings");

// 도구 설정의 모든 필드다. 보통 줄은 숨기고 배치가 차례를 정한다.
constexpr StringView PanelFields[] = {"quadsPerSection",
                                      "scriptBrush",
                                      "sectionsPerComponent",
                                      "newRegionGridSize",
                                      "componentCount",
                                      "location",
                                      "rotation",
                                      "scale",
                                      "material",
                                      "heightmapFile",
                                      "flipYAxis",
                                      "importTransform",
                                      "importPosition",
                                      "heightmapExportFile",
                                      "exportSingleFile",
                                      "exportEditLayer",
                                      "usesHeightmapFile",
                                      "layerFiles",
                                      "alphamapType",
                                      "newLayers",
                                      "brushComponentSize",
                                      "sculpt",
                                      "paint",
                                      "mirrorPoint",
                                      "mirror",
                                      "region",
                                      "regionLocation",
                                      "regionRotation",
                                      "regionSize",
                                      "regionHeightBase",
                                      "regionHeightScale",
                                      "regionHeightmapFile",
                                      "regionLayerFiles",
                                      "resizeQuadsPerSection",
                                      "resizeSectionsPerComponent",
                                      "resizeGridSize",
                                      "resizeMode",
                                      "applyWithoutMovingSculpt",
                                      "applyWithoutMovingPaint",
                                      "brushComponentIncludesBorder",
                                      "brushTexture",
                                      "brushImage",
                                      "usesLayerInfoFolder",
                                      "layerInfoFolder",
                                      "showsUnusedLayers"};

constexpr TextLiteral PanelSourceText = Loc("TerrainEditor.Panel.Source", "Source");
constexpr TextLiteral PanelFileText = Loc("TerrainEditor.Panel.File", "Heightmap File");
constexpr TextLiteral PanelFileTip =
    Loc("TerrainEditor.Panel.File.ToolTip", "The heightmap file to import.");
constexpr TextLiteral PanelFileSizeText =
    Loc("TerrainEditor.Panel.FileSize", "Heightmap Resolution");
constexpr TextLiteral PanelFileSizeTip =
    Loc("TerrainEditor.Panel.FileSize.ToolTip", "Possible resolutions for the selected file.");
constexpr TextLiteral PanelScaleText = Loc("TerrainEditor.Panel.Scale", "Scale");
constexpr TextLiteral PanelScaleTip =
    Loc("TerrainEditor.Panel.Scale.ToolTip",
        "The scale of the new terrain. This is the distance between each vertex on the terrain, "
        "defaulting to 100 units. X and Y are always the same.");
constexpr TextLiteral PanelSectionSizeText = Loc("TerrainEditor.Panel.SectionSize", "Section Size");
constexpr TextLiteral PanelSectionSizeTip =
    Loc("TerrainEditor.Panel.SectionSize.ToolTip",
        "Number of quads per terrain section. A section is the unit of level of detail, so bigger "
        "sections use less CPU time and smaller sections blend in smaller steps.");
constexpr TextLiteral PanelSectionCountText =
    Loc("TerrainEditor.Panel.SectionCount", "Sections Per Component");
constexpr TextLiteral PanelSectionCountTip =
    Loc("TerrainEditor.Panel.SectionCount.ToolTip",
        "Number of sections per terrain component. A component is the unit of drawing and "
        "culling.");
constexpr TextLiteral PanelCountText = Loc("TerrainEditor.Panel.Count", "Number of Components");
constexpr TextLiteral PanelCountTip =
    Loc("TerrainEditor.Panel.Count.ToolTip",
        "The number of components in the X and Y direction, determining the overall size of the "
        "terrain.");
constexpr TextLiteral PanelResolutionText =
    Loc("TerrainEditor.Panel.Resolution", "Overall Resolution");
constexpr TextLiteral PanelResolutionTip =
    Loc("TerrainEditor.Panel.Resolution.ToolTip",
        "Overall final resolution of the new terrain in vertices.");
constexpr TextLiteral PanelResolutionImportTip =
    Loc("TerrainEditor.Panel.Resolution.ImportToolTip",
        "Overall final resolution of the imported terrain in vertices.");
constexpr TextLiteral PanelTotalText = Loc("TerrainEditor.Panel.Total", "Total Components");
constexpr TextLiteral PanelTotalTip =
    Loc("TerrainEditor.Panel.Total.ToolTip",
        "The total number of components that will be created for this terrain.");
constexpr TextLiteral PanelActionsText = Loc("TerrainEditor.Panel.Actions", "Create or Import");
constexpr TextLiteral PanelCroppedText =
    Loc("TerrainEditor.Panel.Cropped",
        "The heightmap file ({FileWidth}\u00D7{FileHeight}) is bigger than the terrain "
        "({Width}\u00D7{Height}). Only the middle of the file is used.");
constexpr TextLiteral PanelSelectedText =
    Loc("TerrainEditor.Panel.Selected", "Selected Components");
constexpr TextLiteral PanelSelectedTip =
    Loc("TerrainEditor.Panel.Selected.ToolTip",
        "The number of selected components in the edited terrain.");
constexpr TextLiteral PanelClearText =
    Loc("TerrainEditor.Panel.ClearSelection", "Clear Component Selection");
constexpr TextLiteral PanelClearTip =
    Loc("TerrainEditor.Panel.ClearSelection.ToolTip", "Deselect all terrain components.");

} // namespace

TerrainPanelLayout::TerrainPanelLayout(Allocator& allocator) noexcept : allocator_(allocator) {
}

TerrainPanelLayout::~TerrainPanelLayout() = default;

Result<void> TerrainPanelLayout::Attach(TerrainEditMode& mode) noexcept {
    auto layers = SharedPtr<TerrainLayerSection>::TryMake(allocator_, allocator_);
    auto editLayers = SharedPtr<TerrainEditLayerSection>::TryMake(allocator_, allocator_);
    auto brushes = SharedPtr<TerrainScriptBrushSection>::TryMake(allocator_, allocator_);
    auto files = SharedPtr<TerrainLayerFileRows>::TryMake(allocator_, allocator_);
    auto newRows = SharedPtr<TerrainNewLayerRows>::TryMake(allocator_, allocator_);
    auto made = layers ? layers.Value()->Attach(mode) : Result<void>::Failure(layers.Error());
    if (made) {
        made = editLayers ? editLayers.Value()->Attach(mode)
                          : Result<void>::Failure(editLayers.Error());
    }

    if (made) {
        made = brushes ? brushes.Value()->Attach(mode) : Result<void>::Failure(brushes.Error());
    }

    if (made && (!files || !newRows)) {
        made = Result<void>::Failure(!files ? files.Error() : newRows.Error());
    }

    if (made) {
        const auto browse = [this]() noexcept {
            return Delegate<void(StringView)>::CreateWeak(SharedFromThis(),
                                                          &TerrainPanelLayout::PressBrowseLayer);
        };
        files.Value()->Attach(mode, layers.Value()->Commands());
        files.Value()->SetOnBrowse(browse());
        newRows.Value()->Attach(mode, layers.Value()->Commands());
        newRows.Value()->SetOnBrowse(browse());
        fileRows_ = Move(files.Value());
        newRows_ = Move(newRows.Value());
        layers_ = Move(layers.Value());
        editLayers_ = Move(editLayers.Value());
        scriptBrushes_ = Move(brushes.Value());
        mode_ = &mode;
    }

    return made;
}

void TerrainPanelLayout::Detach() noexcept {
    drag_.Reset();
    dragCell_ = {};
    // 모드가 없는 동안 창의 Esc를 먹지 않는다.
    if (const SharedPtr<TerrainHeightDropperButton> dropper = dropper_.Lock()) {
        dropper->SetPicking(false);
    }

    dropper_ = {};
    if (fileRows_) {
        fileRows_->Detach();
        fileRows_.Reset();
    }

    if (newRows_) {
        newRows_->Detach();
        newRows_.Reset();
    }

    if (scriptBrushes_) {
        scriptBrushes_->Detach();
        scriptBrushes_.Reset();
    }

    if (editLayers_) {
        editLayers_->Detach();
        editLayers_.Reset();
    }

    if (layers_) {
        layers_->Detach();
        layers_.Reset();
    }

    mode_ = nullptr;
    regionExport_.Clear();
    cells_.Clear();
}

void TerrainPanelLayout::PressBrowseLayer(StringView layer) noexcept {
    auto kept = browsedLayer_.TryAssign(layer);
    LogSync(kept);
    if (kept) {
        browseLayer_.ExecuteIfBound(browsedLayer_.View());
    }
}

void TerrainPanelLayout::ChooseLayerFile(StringView path) noexcept {
    if (mode_ != nullptr && !browsedLayer_.IsEmpty()) {
        mode_->ChooseLayerFile(browsedLayer_.View(), path);
    }
}

// --- 줄

Result<void> TerrainPanelLayout::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    cells_.Clear();
    if (auto hidden = HideFields(layout); !hidden || mode_ == nullptr) {
        return hidden;
    }

    shape_ = CurrentShape();
    if (shape_.tool == TerrainToolKind::New) {
        return AddNewRows(layout);
    }

    if (TerrainToolModeOf(shape_.tool) != TerrainToolMode::Manage) {
        return AddSculptRows(layout);
    }

    auto added = shape_.tool == TerrainToolKind::ImportExport  ? AddTransferRows(layout)
                 : shape_.tool == TerrainToolKind::Resize      ? AddResizeRows(layout)
                 : shape_.tool == TerrainToolKind::Splines     ? AddSplineRows(layout)
                 : shape_.tool == TerrainToolKind::ScriptBrush ? AddScriptBrushRows(layout)
                                                               : AddBrushRows(layout);
    return added ? AddEditLayerRows(layout) : Move(added);
}

Result<void> TerrainPanelLayout::AddEditLayerRows(editor::InspectorLayoutBuilder& layout) noexcept {
    if (!shape_.showsEditLayers) {
        return Result<void>::Success();
    }

    auto added =
        layout.EditCategory(PanelEditLayerCategory, editor::InspectorCategoryPriority::Default,
                            Text(PanelEditLayerCategoryText));
    if (added) {
        added = editLayers_->AddRows(layout, PanelEditLayerCategory);
    }

    if (added) {
        added = layout.EditCategory(PanelScriptBrushCategory,
                                    editor::InspectorCategoryPriority::Default,
                                    Text(PanelScriptBrushCategoryText));
    }

    return added ? scriptBrushes_->AddRows(layout, PanelScriptBrushCategory) : Move(added);
}

Result<void>
TerrainPanelLayout::AddScriptBrushRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(PanelScriptBrushToolCategory,
                                     editor::InspectorCategoryPriority::Default,
                                     Text(PanelScriptBrushToolCategoryText));
    if (!added) {
        return added;
    }

    editor::InspectorCustomRow row;
    row.tag = "scriptBrush";
    row.field = "scriptBrush";
    row.enabled = Delegate<bool()>::CreateLambda(
        [weak = WeakPtr<TerrainPanelLayout>(WeakFromThis())]() noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            return self && self->mode_ != nullptr && !self->shape_.blocksScriptBrush;
        });
    return layout.AddCustomRow(PanelScriptBrushToolCategory, Move(row));
}

Result<void> TerrainPanelLayout::HideFields(editor::InspectorLayoutBuilder& layout) noexcept {
    for (const StringView field : PanelFields) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    return Result<void>::Success();
}

editor::InspectorRowFactory TerrainPanelLayout::MakeFactory(
    ElementResult (TerrainPanelLayout::*make)(Allocator&) noexcept) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainPanelLayout>(WeakFromThis()),
         make](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            return self && self->mode_ != nullptr ? (self.Get()->*make)(allocator)
                                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
}

Result<void> TerrainPanelLayout::AddRow(editor::InspectorLayoutBuilder& layout, StringView category,
                                        Row&& row) noexcept {
    return layout.AddCustomRow(category, MakeRow(Move(row)));
}

editor::InspectorCustomRow TerrainPanelLayout::MakeRow(Row&& row) noexcept {
    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    editor::InspectorCustomRow custom;
    custom.tag = row.tag;
    custom.name = Move(row.name);
    custom.toolTip = Move(row.toolTip);
    (row.isWhole ? custom.makeWholeRow : custom.makeValue) = MakeFactory(row.make);
    if (row.makeName != nullptr) {
        custom.makeName = MakeFactory(row.makeName);
    }

    if (row.reset != nullptr) {
        custom.reset = Delegate<void()>::CreateLambda([weak, reset = row.reset]() noexcept {
            if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                self && self->mode_ != nullptr) {
                (self.Get()->*reset)();
            }
        });
        custom.resetVisible =
            Delegate<bool()>::CreateLambda([weak, isDefault = row.isDefault]() noexcept {
                bool isChanged = false;
                if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                    self && self->mode_ != nullptr) {
                    self->Read([&](const TerrainToolSettings& settings) noexcept {
                        isChanged = !isDefault(settings);
                    });
                }

                return isChanged;
            });
    }

    return custom;
}

Result<void> TerrainPanelLayout::AddField(editor::InspectorLayoutBuilder& layout,
                                          StringView category, StringView field) noexcept {
    editor::InspectorCustomRow row;
    row.tag = field;
    row.field = field;
    return layout.AddCustomRow(category, Move(row));
}

Result<void> TerrainPanelLayout::AddNewRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(PanelNewCategory, editor::InspectorCategoryPriority::Default,
                                     Text(PanelNewCategoryText));
    if (added) {
        added = AddRow(layout, PanelNewCategory,
                       {.tag = "Source",
                        .name = Text(PanelSourceText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeSourceSwitch,
                        .isWhole = true});
    }

    if (added && shape_.isImporting) {
        added = AddFileRow(layout, PanelNewCategory);
        if (added) {
            added = AddFileSizeRows(layout, PanelNewCategory);
        }
    }

    if (added) {
        added = AddNewLayerRows(layout);
    }

    for (const StringView field : {StringView("location"), StringView("rotation")}) {
        if (added) {
            added = AddField(layout, PanelNewCategory, field);
        }
    }

    if (added) {
        added = AddSizeRows(layout);
    }

    if (added) {
        added = AddRow(layout, PanelNewCategory,
                       {.tag = "Actions",
                        .name = Text(PanelActionsText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeNewButtons,
                        .isWhole = true});
    }

    return added;
}

Result<void> TerrainPanelLayout::AddNewLayerRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = AddField(layout, PanelNewCategory, "material");
    if (added && shape_.isImporting) {
        added = AddField(layout, PanelNewCategory, "alphamapType");
    }

    if (added) {
        added = layers_->AddFolderRow(layout, PanelNewCategory);
    }

    return added ? newRows_->AddRows(layout, PanelNewCategory) : Move(added);
}

Result<void> TerrainPanelLayout::AddFileRow(editor::InspectorLayoutBuilder& layout,
                                            StringView category) noexcept {
    return AddRow(layout, category,
                  {.tag = "HeightmapFile",
                   .name = Text(PanelFileText),
                   .toolTip = Text(PanelFileTip),
                   .make = &TerrainPanelLayout::MakeFileCell,
                   .makeName = shape_.tool == TerrainToolKind::ImportExport
                                   ? &TerrainPanelLayout::MakeHeightmapName
                                   : nullptr});
}

Result<void> TerrainPanelLayout::AddFileSizeRows(editor::InspectorLayoutBuilder& layout,
                                                 StringView category) noexcept {
    auto added = AddRow(layout, category,
                        {.tag = "HeightmapResolution",
                         .name = Text(PanelFileSizeText),
                         .toolTip = Text(PanelFileSizeTip),
                         .make = &TerrainPanelLayout::MakeFileSizeCell});
    return added && shape_.isTiled ? AddField(layout, category, "flipYAxis") : Move(added);
}

Result<void> TerrainPanelLayout::AddSizeRows(editor::InspectorLayoutBuilder& layout) noexcept {
    using Settings = TerrainToolSettings;
    Row rows[] = {
        {.tag = "Scale",
         .name = Text(PanelScaleText),
         .toolTip = Text(PanelScaleTip),
         .make = &TerrainPanelLayout::MakeScaleCell,
         .reset = &TerrainPanelLayout::ResetScale,
         .isDefault =
             [](const Settings& settings) noexcept {
                 constexpr double Default = Settings::DefaultScale;
                 return settings.scale == Vec3d(Default, Default, Default);
             }},
        {.tag = "SectionSize",
         .name = Text(PanelSectionSizeText),
         .toolTip = Text(PanelSectionSizeTip),
         .make = &TerrainPanelLayout::MakeSectionSizeCell,
         .reset = &TerrainPanelLayout::ResetSectionSize,
         .isDefault =
             [](const Settings& settings) noexcept {
                 return settings.quadsPerSection == TerrainSizing::DefaultSubsectionSizeQuads;
             }},
        {.tag = "SectionsPerComponent",
         .name = Text(PanelSectionCountText),
         .toolTip = Text(PanelSectionCountTip),
         .make = &TerrainPanelLayout::MakeSectionCountCell,
         .reset = &TerrainPanelLayout::ResetSectionCount,
         .isDefault =
             [](const Settings& settings) noexcept {
                 return settings.sectionsPerComponent == TerrainSizing::DefaultNumSubsections;
             }},
        {.tag = "NumberOfComponents",
         .name = Text(PanelCountText),
         .toolTip = Text(PanelCountTip),
         .make = &TerrainPanelLayout::MakeCountCell,
         .reset = &TerrainPanelLayout::ResetCount,
         .isDefault =
             [](const Settings& settings) noexcept {
                 constexpr int32 Default = TerrainSizing::DefaultComponentCount;
                 return settings.componentCount == IntVec2(Default, Default);
             }},
        {.tag = "newRegionGridSize", .name = {}, .toolTip = {}},
        {.tag = "OverallResolution",
         .name = Text(PanelResolutionText),
         .toolTip = Text(shape_.isImporting ? PanelResolutionImportTip : PanelResolutionTip),
         .make = &TerrainPanelLayout::MakeResolutionCell},
        {.tag = "TotalComponents",
         .name = Text(PanelTotalText),
         .toolTip = Text(PanelTotalTip),
         .make = &TerrainPanelLayout::MakeTotalCell},
    };
    for (Row& row : rows) {
        // null인 make는 region 격자 필드의 보통 줄이다.
        const bool isField = row.make == nullptr;
        if (isField && !shape_.hasRegionGrid) {
            continue;
        }

        if (auto added = isField ? AddField(layout, PanelNewCategory, row.tag)
                                 : AddRow(layout, PanelNewCategory, Move(row));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPanelLayout::AddBrushRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(PanelBrushCategory, editor::InspectorCategoryPriority::Default,
                                     Text(PanelBrushCategoryText));
    if (added) {
        added = AddField(layout, PanelBrushCategory, "brushComponentSize");
    }

    if (!added || shape_.tool == TerrainToolKind::Add) {
        return added;
    }

    added = AddRow(layout, PanelBrushCategory,
                   {.tag = "SelectedComponents",
                    .name = Text(PanelSelectedText),
                    .toolTip = Text(PanelSelectedTip),
                    .make = &TerrainPanelLayout::MakeSelectedCountCell});
    if (added) {
        added = AddRow(layout, PanelBrushCategory,
                       {.tag = "ClearSelection",
                        .name = Text(PanelClearText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeClearSelection,
                        .isWhole = true});
    }

    return added;
}

// --- 지금 상태

void TerrainPanelLayout::LogReadFailure(ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "The terrain panel could not read the tool settings: {Error}",
               ErrorCodeName(error));
}

TerrainSizing TerrainPanelLayout::Sizing() const noexcept {
    TerrainSizing sizing;
    Read([&](const TerrainToolSettings& settings) noexcept { sizing = settings.Sizing(); });
    return sizing;
}

TerrainPanelLayout::Shape TerrainPanelLayout::CurrentShape() const noexcept {
    Shape shape{.tool = mode_->Tool(), .showsEditLayers = mode_->ShowsEditLayers()};
    const bool isTransfer = shape.tool == TerrainToolKind::ImportExport;
    if (shape.tool != TerrainToolKind::New && !isTransfer) {
        const TerrainEditBlock block =
            shape.tool == TerrainToolKind::ScriptBrush ? mode_->Block() : TerrainEditBlock::None;
        shape.showsMask = IsTerrainMaskTool(shape.tool) ||
                          (ShowsTerrainRegionMask(shape.tool) && mode_->HasSelectedRegion());
        shape.hasHoleless =
            shape.tool == TerrainToolKind::Visibility && mode_->HasHolelessComponents();
        shape.brush = mode_->BrushKind();
        const bool isRestricted =
            shape.tool == TerrainToolKind::Visibility || TerrainPaintToolOf(shape.tool);
        bool limitsLayers = false;
        Read([&](const TerrainToolSettings& settings) noexcept {
            // layer 때문에 놓을 수 없어도 고른 클래스는 비울 수 있어야 한다. 비우지 못하면 지형을
            // 누를 때마다 까닭만 나온다.
            shape.blocksScriptBrush = block != TerrainEditBlock::None &&
                                      (settings.scriptBrush.IsNull() || !IsTerrainToolBlock(block));
            shape.isWorldPattern =
                shape.brush == TerrainBrushKind::Pattern && settings.brushImage.usesWorldSpace;
            limitsLayers = isRestricted &&
                           settings.paint.restriction == TerrainPaintingRestriction::LayerCount;
        });
        shape.lacksLayerLimit = limitsLayers && !mode_->HasPaintLayerLimit();
        shape.lacksSplineLayer =
            shape.tool == TerrainToolKind::Splines && mode_->LacksSplineLayer();
        return shape;
    }

    shape.isExporting = isTransfer && mode_->IsExporting();
    shape.isImporting = isTransfer ? !shape.isExporting : mode_->IsImporting();
    shape.isTiled = shape.isImporting && mode_->HasTiledImport();
    if (shape.isExporting) {
        const Optional<int32> gridSize = mode_->CurrentGridSize();
        shape.hasRegions = gridSize && *gridSize > 0;
        Read([&](const TerrainToolSettings& settings) noexcept {
            shape.splitsExport = shape.hasRegions && !settings.exportSingleFile;
        });
    }

    shape.hasRegionGrid = !isTransfer && mode_->IsStreamingLevel();
    return shape;
}

Optional<TerrainEditNotice> TerrainPanelLayout::CurrentNotice() const noexcept {
    using Notice = TerrainEditNotice;
    if (shape_.tool == TerrainToolKind::ImportExport) {
        return mode_->TransferNotice();
    }

    if (shape_.tool == TerrainToolKind::CopyPaste) {
        return mode_->RegionFileNotice();
    }

    if (shape_.tool == TerrainToolKind::Splines) {
        return mode_->SplineNotice();
    }

    if (shape_.tool == TerrainToolKind::Resize) {
        if (mode_->HasResizeFailed()) {
            return Notice{.kind = ui::NoticeKind::Error, .message = TerrainResizeFailedText()};
        }

        if (Text refusal = TerrainResizeRefusalText(mode_->ResizeRefusal()); !refusal.IsEmpty()) {
            return Notice{.kind = ui::NoticeKind::Warning, .message = Move(refusal)};
        }

        const Optional<int32> gridSize = mode_->CurrentGridSize();
        return gridSize && *gridSize == 0 && mode_->IsStreamingLevel()
                   ? Optional<Notice>(
                         Notice{.kind = ui::NoticeKind::Info, .message = TerrainNoRegionsText()})
                   : Optional<Notice>();
    }

    if (Optional<Notice> notice = mode_->NewNotice()) {
        return notice;
    }

    const TerrainHeightReading* reading = mode_->ImportReading();
    if (!mode_->IsImporting() || reading == nullptr || reading->report.IsError()) {
        // 읽지 못한 까닭은 파일 칸이 보인다.
        return {};
    }

    const TerrainSizing sizing = Sizing();
    if (reading->image.size.width <= sizing.VertexCountX() &&
        reading->image.size.height <= sizing.VertexCountY()) {
        return {};
    }

    return Notice{.kind = ui::NoticeKind::Info,
                  .message = PanelCroppedText.Format({{"FileWidth", reading->image.size.width},
                                                      {"FileHeight", reading->image.size.height},
                                                      {"Width", sizing.VertexCountX()},
                                                      {"Height", sizing.VertexCountY()}})};
}

// --- 칸

void TerrainPanelLayout::Refresh() noexcept {
    if (mode_ == nullptr) {
        return;
    }

    if (IsDragging() && !dragCell_.Lock()) {
        // 끌던 칸이 사라졌다. 놓는 알림은 오지 않는다.
        EndDrag();
    }

    const bool hasFileRows =
        shape_.tool == TerrainToolKind::ImportExport || shape_.tool == TerrainToolKind::CopyPaste;
    const bool isNew = shape_.tool == TerrainToolKind::New;
    if (!(CurrentShape() == shape_) || (hasFileRows && fileRows_->IsStale()) ||
        (isNew && newRows_->IsStale())) {
        refresh_.Request();
        return;
    }

    SyncCells();
    layers_->Refresh();
    editLayers_->Refresh();
    scriptBrushes_->Refresh();
    if (hasFileRows) {
        fileRows_->Refresh();
    } else if (isNew) {
        newRows_->Refresh();
    }
}

void TerrainPanelLayout::SyncCells() noexcept {
    const SharedPtr<ui::Element> dragged = dragCell_.Lock();
    Read([&](const TerrainToolSettings& settings) noexcept {
        for (usize index = cells_.Size(); index > 0; --index) {
            Cell& cell = cells_[index - 1];
            const SharedPtr<ui::Element> element = cell.element.Lock();
            if (!element) {
                (void)cells_.TryRemoveAt(index - 1);
            } else if (element.Get() != dragged.Get()) {
                cell.sync.Execute(settings);
            }
        }
    });
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::Keep(const SharedPtr<ui::Element>& element,
                         Delegate<void(const TerrainToolSettings&)>&& sync) noexcept {
    Read([&](const TerrainToolSettings& settings) noexcept { sync.Execute(settings); });
    if (auto kept = cells_.TryPushBack(Cell{.element = element, .sync = Move(sync)}); !kept) {
        return ElementResult::Failure(kept.Error());
    }

    return ElementResult::Success(element);
}

Result<void> TerrainPanelLayout::ShowNumber(ui::NumericEntryBox& box, double value) noexcept {
    const Optional<double> shown = box.Value();
    return shown && *shown == value ? Result<void>::Success() : box.SetValue(value);
}

void TerrainPanelLayout::LogSync(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogTerrainEditor, "A terrain panel value could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeTextCell(
    Allocator& allocator,
    Text (*text)(const TerrainPanelLayout&, const TerrainToolSettings&) noexcept) noexcept {
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, ui::BlankIfEmpty(Text()), rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    return Keep(label.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, text,
                     target = label.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        LogSync(ui::BindPlainLabel(*target, rowUi_.shaper, text(*this, settings),
                                                   rowUi_.fontSize));
                    }));
}

Result<SharedPtr<ui::Button>>
TerrainPanelLayout::MakeButton(Allocator& allocator, const Text& text, const Text& toolTip,
                               bool isPrimary,
                               void (TerrainPanelLayout::*press)() noexcept) noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, text, rowUi_.fontSize);
    if (!button || !label) {
        return Made::Failure(!button ? button.Error() : label.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    auto made = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([weak, press]() noexcept {
             if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                 self && self->mode_ != nullptr) {
                 (self.Get()->*press)();
             }
         })});
    if (made && isPrimary) {
        made = button.Value()->SetThemeStyle(ui::PrimaryButtonStyleName, &ui::PrimaryButtonStyle);
    }

    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator, rowUi_.shaper, toolTip);
    }

    return made ? Made::Success(button.Value()) : Made::Failure(made.Error());
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSelectedCountCell(Allocator& allocator) noexcept {
    return MakeTextCell(
        allocator, [](const TerrainPanelLayout& self, const TerrainToolSettings&) noexcept {
            return Text::Integer(static_cast<int64>(self.mode_->SelectedComponentCount()));
        });
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeClearSelection(Allocator& allocator) noexcept {
    return MakeWideButton(
        allocator, Text(PanelClearText), Text(PanelClearTip),
        &TerrainPanelLayout::PressClearSelection,
        [](const TerrainEditMode& mode) noexcept { return mode.SelectedComponentCount() > 0; });
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeWideButton(Allocator& allocator, const Text& text, const Text& toolTip,
                                   void (TerrainPanelLayout::*press)() noexcept,
                                   bool (*isEnabled)(const TerrainEditMode&) noexcept) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto button = MakeButton(allocator, text, toolTip, false, press);
    if (!row || !button) {
        return ElementResult::Failure(!row ? row.Error() : button.Error());
    }

    if (auto added = row.Value()->TryAddSlot(button.Value(), ui::Fill(1)); !added) {
        return ElementResult::Failure(added.Error());
    }

    return Keep(row.Value(), Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                                 [this, isEnabled, target = button.Value().Get()](
                                     const TerrainToolSettings&) noexcept {
                                     target->SetEnabled(isEnabled(*mode_));
                                 }));
}

void TerrainPanelLayout::PressClearSelection() noexcept {
    mode_->ClearComponentSelection();
}

// --- 끌기

void TerrainPanelLayout::BeginDrag(const SharedPtr<ui::Element>& cell, StringView title) noexcept {
    if (mode_ == nullptr || IsDragging()) {
        return;
    }

    auto made = UniquePtr<editor::TransactionScope>::TryMake(allocator_,
                                                             mode_->Settings().History(), title);
    if (!made || !made.Value()->IsOpen()) {
        // 끄는 동안 값이 바뀌지 않고, 놓을 때의 값만 들어간다.
        Log::Warning(LogTerrainEditor, "\"{Title}\" could not start", title);
        return;
    }

    drag_ = Move(made.Value());
    dragCell_ = cell;
}

void TerrainPanelLayout::EndDrag() noexcept {
    drag_.Reset();
    dragCell_ = {};
    if (mode_ != nullptr) {
        SyncCells();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
