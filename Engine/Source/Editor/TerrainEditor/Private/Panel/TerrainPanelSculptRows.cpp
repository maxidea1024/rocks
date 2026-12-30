// 지형 패널의 Sculpt 탭과 Paint 탭 줄(Docs/Design/Terrain 8.9.3–8.9.7절, 8.10.3절): 도구와 붓마다
// 보이는 설정, 붓 종류와 감쇠 모양 단추, 붓 크기 칸, 선택 영역을 비우는 단추.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Tools/TerrainToolTable.h"
#include "EditLayers/TerrainEditLayerCategory.h"
#include "ScriptBrush/TerrainScriptBrushCategory.h"
#include "Layers/TerrainLayerSection.h"
#include "Layers/TerrainLayerTarget.h"

#include <Core/Assert.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/Display/TerrainBrushShape.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SpinBox.h>

namespace rocks {

namespace {

constexpr StringView SculptEditorCategory("Terrain Editor");
constexpr StringView SculptToolCategory("Tool Settings");
constexpr StringView SculptBrushCategory("Brush Settings");
constexpr StringView SculptMaskCategory("Select Mask");
constexpr StringView SculptLayerCategory("Target Layers");
constexpr usize SculptCategoryCount = 7;
constexpr StringView SculptCategoryOrder[SculptCategoryCount] = {
    SculptEditorCategory,   SculptToolCategory,       SculptBrushCategory, SculptMaskCategory,
    PanelEditLayerCategory, PanelScriptBrushCategory, SculptLayerCategory};
constexpr TextLiteral SculptCategoryTexts[SculptCategoryCount] = {
    Loc("TerrainEditor.Panel.Category.Editor", "Terrain Editor"),
    Loc("TerrainEditor.Panel.Category.Tool", "Tool Settings"),
    Loc("TerrainEditor.Panel.Category.Brush", "Brush Settings"),
    Loc("TerrainEditor.Panel.Category.Mask", "Select Mask"),
    PanelEditLayerCategoryText,
    PanelScriptBrushCategoryText,
    Loc("TerrainEditor.Panel.Category.Layers", "Target Layers")};

constexpr TextLiteral SculptKindText = Loc("TerrainEditor.Panel.BrushKind", "Brush Type");
constexpr TextLiteral SculptKindTip =
    Loc("TerrainEditor.Panel.BrushKind.ToolTip", "Selects the type of brush to use.");
constexpr TextLiteral SculptCircleTip =
    Loc("TerrainEditor.Panel.BrushKind.Circle", "Simple circular brush");
constexpr TextLiteral SculptAlphaTip =
    Loc("TerrainEditor.Panel.BrushKind.Alpha",
        "Alpha brush, orients a mask image with the brush stroke");
constexpr TextLiteral SculptPatternTip =
    Loc("TerrainEditor.Panel.BrushKind.Pattern",
        "Pattern brush, tiles a mask image across the terrain");
constexpr TextLiteral SculptComponentTip =
    Loc("TerrainEditor.Panel.BrushKind.Component", "Work with entire terrain components");
constexpr TextLiteral SculptRegionTip =
    Loc("TerrainEditor.Panel.BrushKind.Region", "Paste into the entire region gizmo");

constexpr TextLiteral SculptShapeText = Loc("TerrainEditor.Panel.BrushShape", "Brush Falloff");
constexpr TextLiteral SculptShapeTip = Loc("TerrainEditor.Panel.BrushShape.ToolTip",
                                           "Selects the profile shape of the brush falloff.");
constexpr TextLiteral SculptRadiusText = Loc("TerrainEditor.Panel.BrushRadius", "Brush Size");
constexpr TextLiteral SculptRadiusTip =
    Loc("TerrainEditor.Panel.BrushRadius.ToolTip",
        "Radius of the brush. The maximum slider and input values can be set in the Terrain "
        "project settings.");
constexpr TextLiteral SculptSmoothTip =
    Loc("TerrainEditor.Panel.BrushShape.Smooth", "Smooth falloff");
constexpr TextLiteral SculptLinearTip =
    Loc("TerrainEditor.Panel.BrushShape.Linear", "Sharp, linear falloff");
constexpr TextLiteral SculptSphericalTip =
    Loc("TerrainEditor.Panel.BrushShape.Spherical",
        "Spherical falloff, smooth at the center and sharp at the edge");
constexpr TextLiteral SculptTipTip = Loc("TerrainEditor.Panel.BrushShape.Tip",
                                         "Tip falloff, sharp at the center and smooth at the edge");

constexpr TextLiteral SculptHolelessName =
    Loc("TerrainEditor.Panel.Holeless.Name", "Terrain Visibility Mask");
constexpr TextLiteral SculptNoLimitName =
    Loc("TerrainEditor.Panel.NoLayerLimit.Name", "Max Painted Layers Per Component");
constexpr TextLiteral SculptClearRegionText =
    Loc("TerrainEditor.Panel.ClearRegion", "Clear Region Selection");
constexpr TextLiteral SculptClearRegionTip =
    Loc("TerrainEditor.Panel.ClearRegion.ToolTip",
        "Removes all painted regions from the current selection");

constexpr StringView SculptShapeTitle("Change Brush Falloff Type");
constexpr StringView SculptRadiusTitle("Change Brush Size");

// 끌기에서 작은 크기에 자리를 더 준다(UE SliderExponent).
constexpr float SculptRadiusExponent = 3.0f;
constexpr int32 SculptRadiusMinDigits = 1;
constexpr int32 SculptRadiusMaxDigits = 2;

// 줄이 보이는 도구다.
constexpr uint32 SculptToolBit(TerrainToolKind tool) noexcept {
    return 1u << static_cast<uint32>(tool);
}

constexpr uint32 SculptRampOnly = SculptToolBit(TerrainToolKind::Ramp);
constexpr uint32 SculptEveryBrushTool = ~(SculptRampOnly | SculptToolBit(TerrainToolKind::Mirror));
// 구멍은 있거나 없으므로 정도와 되풀이를 정하는 줄이 없다.
constexpr uint32 SculptRepeatingTool =
    SculptEveryBrushTool & ~SculptToolBit(TerrainToolKind::Visibility);
constexpr uint32 SculptPaintSmooth = SculptToolBit(TerrainToolKind::PaintSmooth);
constexpr uint32 SculptPaintFlatten = SculptToolBit(TerrainToolKind::PaintFlatten);
constexpr uint32 SculptPaintNoise = SculptToolBit(TerrainToolKind::PaintNoise);
constexpr uint32 SculptPaintOnly = SculptToolBit(TerrainToolKind::Paint);
// 칠 layer의 weight를 고치는 도구와, 그것에 영역을 칠하는 도구를 더한 Paint 탭 전체다.
constexpr uint32 SculptWeightTool =
    SculptPaintOnly | SculptPaintSmooth | SculptPaintFlatten | SculptPaintNoise;
constexpr uint32 SculptPaintTab = SculptWeightTool | SculptToolBit(TerrainToolKind::PaintMask);
constexpr uint32 SculptFlattenOnly = SculptToolBit(TerrainToolKind::Flatten);
constexpr uint32 SculptSmoothOnly = SculptToolBit(TerrainToolKind::Smooth);
constexpr uint32 SculptErosionOnly = SculptToolBit(TerrainToolKind::Erosion);
constexpr uint32 SculptHydroOnly = SculptToolBit(TerrainToolKind::HydroErosion);
constexpr uint32 SculptNoiseOnly = SculptToolBit(TerrainToolKind::Noise);
constexpr uint32 SculptPasteOnly = SculptToolBit(TerrainToolKind::CopyPaste);

// 줄이 보이는 붓이다. Pattern은 그림이 지형에 붙었는지 World 자리인지에 따라 줄이 다르다.
constexpr uint32 SculptCircle = 1u << 0;
constexpr uint32 SculptAlpha = 1u << 1;
constexpr uint32 SculptAttachedPattern = 1u << 2;
constexpr uint32 SculptWorldPattern = 1u << 3;
constexpr uint32 SculptComponent = 1u << 4;
constexpr uint32 SculptRegion = 1u << 5;
constexpr uint32 SculptPattern = SculptAttachedPattern | SculptWorldPattern;
constexpr uint32 SculptRound = SculptCircle | SculptAlpha | SculptPattern;
constexpr uint32 SculptEveryBrush = SculptRound | SculptComponent | SculptRegion;

constexpr uint32 SculptBrushBit(TerrainBrushKind brush, bool isWorldPattern) noexcept {
    switch (brush) {
    case TerrainBrushKind::Circle:
        return SculptCircle;
    case TerrainBrushKind::Alpha:
        return SculptAlpha;
    case TerrainBrushKind::Pattern:
        return isWorldPattern ? SculptWorldPattern : SculptAttachedPattern;
    case TerrainBrushKind::Component:
        return SculptComponent;
    case TerrainBrushKind::Region:
        break;
    }

    return SculptRegion;
}

struct SculptKindButton {
    TerrainBrushKind kind;
    StringView icon;
    TextLiteral toolTip;
};

constexpr SculptKindButton SculptKindButtons[] = {
    {TerrainBrushKind::Circle, "Terrain/BrushCircle", SculptCircleTip},
    {TerrainBrushKind::Alpha, "Terrain/BrushAlpha", SculptAlphaTip},
    {TerrainBrushKind::Pattern, "Terrain/BrushPattern", SculptPatternTip},
    {TerrainBrushKind::Component, "Terrain/BrushComponent", SculptComponentTip},
    {TerrainBrushKind::Region, "Terrain/BrushRegion", SculptRegionTip}};
static_assert(sizeof(SculptKindButtons) / sizeof(SculptKindButtons[0]) == TerrainBrushKindCount);

// 필드의 값 편집기 대신 쓰는 칸이다.
enum class SculptCell : uint8 {
    Default,
    FlattenHeight,
    TerraceInterval,
    PaintFlatten,
    RegionSnap
};

struct SculptFieldRow {
    StringView tag;
    // TerrainToolSettings에서 시작하는 경로다.
    StringView field;
    uint32 tools = SculptEveryBrushTool;
    uint32 brushes = SculptEveryBrush;
    bool isAdvanced = false;
    SculptCell cell = SculptCell::Default;
};

// 차례는 UE ULandscapeEditorObject의 선언 순서다.
constexpr SculptFieldRow SculptToolFields[] = {
    {.tag = "strength",
     .field = "sculpt.strength",
     .tools = SculptRepeatingTool & ~SculptPaintTab,
     .brushes = SculptEveryBrush & ~SculptRegion},
    {.tag = "paintStrength", .field = "paint.strength", .tools = SculptPaintTab},
    {.tag = "targetValue",
     .field = "paint.targetValue",
     .tools = SculptPaintOnly | SculptPaintNoise},
    {.tag = "combinesLayers",
     .field = "sculpt.combinesLayers",
     .tools = SculptSmoothOnly | SculptFlattenOnly | SculptErosionOnly | SculptHydroOnly |
              SculptRampOnly},
    {.tag = "flattenMode", .field = "sculpt.flattenMode", .tools = SculptFlattenOnly},
    {.tag = "paintFlattenMode",
     .field = "sculpt.flattenMode",
     .tools = SculptPaintFlatten,
     .cell = SculptCell::PaintFlatten},
    {.tag = "followsSlope", .field = "sculpt.followsSlope", .tools = SculptFlattenOnly},
    {.tag = "picksEachTime", .field = "sculpt.picksEachTime", .tools = SculptFlattenOnly},
    {.tag = "flattenHeight",
     .field = "sculpt.flattenHeight",
     .tools = SculptFlattenOnly,
     .cell = SculptCell::FlattenHeight},
    {.tag = "showsFlattenPreview",
     .field = "sculpt.showsFlattenPreview",
     .tools = SculptFlattenOnly,
     .isAdvanced = true},
    {.tag = "terraceInterval",
     .field = "sculpt.terraceInterval",
     .tools = SculptFlattenOnly,
     .isAdvanced = true,
     .cell = SculptCell::TerraceInterval},
    {.tag = "terraceSmoothness",
     .field = "sculpt.terraceSmoothness",
     .tools = SculptFlattenOnly,
     .isAdvanced = true},
    {.tag = "rampWidth", .field = "sculpt.rampWidth", .tools = SculptRampOnly},
    {.tag = "rampSideFalloff", .field = "sculpt.rampSideFalloff", .tools = SculptRampOnly},
    {.tag = "smoothRadius",
     .field = "sculpt.smoothRadius",
     .tools = SculptSmoothOnly | SculptPaintSmooth},
    {.tag = "detailScale",
     .field = "sculpt.detailScale",
     .tools = SculptSmoothOnly | SculptPaintSmooth},
    {.tag = "erosionThreshold", .field = "sculpt.erosionThreshold", .tools = SculptErosionOnly},
    {.tag = "erosionIterations", .field = "sculpt.erosionIterations", .tools = SculptErosionOnly},
    {.tag = "erosionNoiseMode", .field = "sculpt.erosionNoiseMode", .tools = SculptErosionOnly},
    {.tag = "erosionNoiseScale", .field = "sculpt.erosionNoiseScale", .tools = SculptErosionOnly},
    {.tag = "usesLayerHardness", .field = "sculpt.usesLayerHardness", .tools = SculptErosionOnly},
    {.tag = "rainAmount", .field = "sculpt.rainAmount", .tools = SculptHydroOnly},
    {.tag = "sedimentCapacity", .field = "sculpt.sedimentCapacity", .tools = SculptHydroOnly},
    {.tag = "hydroIterations", .field = "sculpt.hydroIterations", .tools = SculptHydroOnly},
    {.tag = "rainMode", .field = "sculpt.rainMode", .tools = SculptHydroOnly},
    {.tag = "rainScale", .field = "sculpt.rainScale", .tools = SculptHydroOnly},
    {.tag = "hydroDetailScale", .field = "sculpt.hydroDetailScale", .tools = SculptHydroOnly},
    {.tag = "noiseMode", .field = "sculpt.noiseMode", .tools = SculptNoiseOnly | SculptPaintNoise},
    {.tag = "noiseScale",
     .field = "sculpt.noiseScale",
     .tools = SculptNoiseOnly | SculptPaintNoise},
    {.tag = "pasteMode", .field = "region.pasteMode", .tools = SculptPasteOnly},
    {.tag = "copiesAllLayers", .field = "region.copiesAllLayers", .tools = SculptPasteOnly},
    {.tag = "regionLocation", .field = "regionLocation", .tools = SculptPasteOnly},
    {.tag = "regionRotation", .field = "regionRotation", .tools = SculptPasteOnly},
    {.tag = "regionSize", .field = "regionSize", .tools = SculptPasteOnly},
    {.tag = "snap",
     .field = "region.snap",
     .tools = SculptPasteOnly,
     .cell = SculptCell::RegionSnap},
    {.tag = "smoothsEdge", .field = "region.smoothsEdge", .tools = SculptPasteOnly}};

constexpr SculptFieldRow SculptBrushFields[] = {
    {.tag = "brushComponentSize", .field = "brushComponentSize", .brushes = SculptComponent},
    {.tag = "includesBorder", .field = "brushComponentIncludesBorder", .brushes = SculptComponent},
    {.tag = "brushFalloff",
     .field = "sculpt.brushFalloff",
     .tools = SculptEveryBrushTool & ~SculptPaintTab,
     .brushes = SculptCircle | SculptPattern | SculptRegion},
    {.tag = "paintFalloff",
     .field = "paint.brushFalloff",
     .tools = SculptPaintTab,
     .brushes = SculptCircle | SculptPattern},
    {.tag = "usesClay",
     .field = "sculpt.usesClay",
     .tools = SculptToolBit(TerrainToolKind::Sculpt),
     .brushes = SculptRound},
    {.tag = "applyWithoutMoving",
     .field = "applyWithoutMovingSculpt",
     .tools = SculptRepeatingTool & ~SculptPaintTab,
     .brushes = SculptEveryBrush & ~SculptRegion},
    {.tag = "paintWithoutMoving", .field = "applyWithoutMovingPaint", .tools = SculptPaintTab},
    // 그림 설정의 차례는 UE FLandscapeEditorDetailCustomization_AlphaBrush와 같다.
    {.tag = "brushTexture", .field = "brushTexture", .brushes = SculptAlpha | SculptPattern},
    {.tag = "channel", .field = "brushImage.channel", .brushes = SculptAlpha | SculptPattern},
    {.tag = "followsStroke", .field = "brushImage.followsStroke", .brushes = SculptAlpha},
    {.tag = "usesWorldSpace", .field = "brushImage.usesWorldSpace", .brushes = SculptPattern},
    {.tag = "scale", .field = "brushImage.scale", .brushes = SculptAttachedPattern},
    {.tag = "rotation",
     .field = "brushImage.rotation",
     .brushes = SculptAlpha | SculptAttachedPattern},
    {.tag = "panU", .field = "brushImage.panU", .brushes = SculptAttachedPattern},
    {.tag = "panV", .field = "brushImage.panV", .brushes = SculptAttachedPattern},
    {.tag = "origin", .field = "brushImage.origin", .brushes = SculptWorldPattern},
    {.tag = "worldRotation", .field = "brushImage.worldRotation", .brushes = SculptWorldPattern},
    {.tag = "centersOnOrigin",
     .field = "brushImage.centersOnOrigin",
     .brushes = SculptWorldPattern},
    {.tag = "repeatSize", .field = "brushImage.repeatSize", .brushes = SculptWorldPattern}};

constexpr SculptFieldRow SculptMaskFields[] = {
    {.tag = "usesRegion", .field = "sculpt.usesRegion"},
    {.tag = "invertsRegion", .field = "sculpt.invertsRegion"}};

constexpr SculptFieldRow SculptLayerFields[] = {
    {.tag = "restriction",
     .field = "paint.restriction",
     .tools = SculptWeightTool | SculptToolBit(TerrainToolKind::Visibility)},
    {.tag = "exclusiveMode", .field = "paint.exclusiveMode", .tools = SculptPaintOnly}};

bool SculptIsBrushRadiusDefault(const TerrainToolSettings& settings) noexcept {
    return settings.sculpt.brushRadius == TerrainSculptValues{}.brushRadius;
}

bool SculptIsPaintRadiusDefault(const TerrainToolSettings& settings) noexcept {
    return settings.paint.brushRadius == TerrainPaintValues{}.brushRadius;
}

// tool과 brush의 bit가 모두 켜진 줄만 더한다. makeCell(SculptCell)은 그 칸의 InspectorRowFactory를
// 준다. Default면 비어 있다.
template <typename MakeCell>
Result<void> AddSculptFields(editor::InspectorLayoutBuilder& layout, StringView category,
                             TerrainToolKind tool, uint32 brush, Span<const SculptFieldRow> fields,
                             const MakeCell& makeCell) noexcept {
    for (const SculptFieldRow& field : fields) {
        if ((field.tools & SculptToolBit(tool)) == 0 || (field.brushes & brush) == 0) {
            continue;
        }

        editor::InspectorCustomRow row;
        row.tag = field.tag;
        row.field = field.field;
        row.advanced = field.isAdvanced;
        row.makeValue = makeCell(field.cell);
        if (auto added = layout.AddCustomRow(category, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

// --- 줄

Result<void> TerrainPanelLayout::AddSculptRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = Result<void>::Success();
    for (usize index = 0; added && index < SculptCategoryCount; ++index) {
        added = layout.EditCategory(SculptCategoryOrder[index],
                                    editor::InspectorCategoryPriority::Default,
                                    Text(SculptCategoryTexts[index]));
    }

    if (added) {
        added = layout.SortCategories(SculptCategoryOrder);
    }

    // 쓸 수 있는 붓이 하나면 고를 것이 없다(UE GetBrushSelectorIsVisible).
    if (added && TerrainBrushesOf(shape_.tool).Size() > 1) {
        added = AddRow(layout, SculptEditorCategory,
                       {.tag = "BrushKind",
                        .name = Text(SculptKindText),
                        .toolTip = Text(SculptKindTip),
                        .make = &TerrainPanelLayout::MakeBrushKindCell});
    }

    const TerrainToolKind tool = shape_.tool;
    const bool hasBrush = !TerrainBrushesOf(tool).IsEmpty();
    const uint32 brush = SculptBrushBit(shape_.brush, shape_.isWorldPattern);
    if (added && hasBrush && brush == SculptCircle) {
        added = AddRow(layout, SculptEditorCategory,
                       {.tag = "BrushShape",
                        .name = Text(SculptShapeText),
                        .toolTip = Text(SculptShapeTip),
                        .make = &TerrainPanelLayout::MakeBrushShapeCell});
    }

    if (added && tool == TerrainToolKind::Ramp) {
        added = AddRampRows(layout, SculptToolCategory);
    }

    if (added && tool == TerrainToolKind::Mirror) {
        added = AddMirrorRows(layout, SculptToolCategory);
    }

    if (added && tool == TerrainToolKind::CopyPaste) {
        added = AddRegionButtons(layout, SculptToolCategory);
        if (added) {
            added = AddRegionFiles(layout, SculptToolCategory);
        }
    }

    const auto makeCell = [this](SculptCell cell) noexcept {
        switch (cell) {
        case SculptCell::FlattenHeight:
            return MakeFactory(&TerrainPanelLayout::MakeFlattenHeightCell);
        case SculptCell::TerraceInterval:
            return MakeFactory(&TerrainPanelLayout::MakeTerraceIntervalCell);
        case SculptCell::PaintFlatten:
            return MakeFactory(&TerrainPanelLayout::MakePaintFlattenCell);
        case SculptCell::RegionSnap:
            return MakeFactory(&TerrainPanelLayout::MakeRegionSnapCell);
        case SculptCell::Default:
            break;
        }

        return editor::InspectorRowFactory();
    };
    if (added) {
        added =
            AddSculptFields(layout, SculptToolCategory, tool, brush, SculptToolFields, makeCell);
    }

    if (added && hasBrush && (brush & SculptRound) != 0) {
        const bool isPaint = IsPaintTab();
        added = AddRow(
            layout, SculptBrushCategory,
            {.tag = "BrushRadius",
             .name = Text(SculptRadiusText),
             .toolTip = Text(SculptRadiusTip),
             .make = &TerrainPanelLayout::MakeBrushRadiusCell,
             .reset = isPaint ? &TerrainPanelLayout::ResetPaintRadius
                              : &TerrainPanelLayout::ResetBrushRadius,
             .isDefault = isPaint ? &SculptIsPaintRadiusDefault : &SculptIsBrushRadiusDefault});
    }

    if (added) {
        added =
            AddSculptFields(layout, SculptBrushCategory, tool, brush, SculptBrushFields, makeCell);
    }

    if (added && shape_.showsMask) {
        added = AddRow(layout, SculptMaskCategory,
                       {.tag = "ClearRegion",
                        .name = Text(SculptClearRegionText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeClearRegion,
                        .isWhole = true});
    }

    if (added && shape_.showsMask) {
        added =
            AddSculptFields(layout, SculptMaskCategory, tool, brush, SculptMaskFields, makeCell);
    }

    if (added) {
        added = AddEditLayerRows(layout);
    }

    if (added) {
        added =
            AddSculptFields(layout, SculptLayerCategory, tool, brush, SculptLayerFields, makeCell);
    }

    return added ? AddLayerRows(layout, SculptLayerCategory) : Move(added);
}

Result<void> TerrainPanelLayout::AddLayerRows(editor::InspectorLayoutBuilder& layout,
                                              StringView category) noexcept {
    auto added = Result<void>::Success();
    if (shape_.lacksLayerLimit) {
        added = AddRow(layout, category,
                       {.tag = "NoLimitNotice",
                        .name = Text(SculptNoLimitName),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeNoLimitNotice,
                        .isWhole = true});
    }

    const Optional<TerrainLayerTarget> target = TerrainLayerSection::TargetOf(shape_.tool);
    if (added && target == TerrainLayerTarget::Weight) {
        added = layers_->AddFolderRow(layout, category);
    }

    if (added && shape_.hasHoleless) {
        added = AddRow(layout, category,
                       {.tag = "HoleNotice",
                        .name = Text(SculptHolelessName),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeHoleNotice,
                        .isWhole = true});
    }

    return added && target ? layers_->AddListRows(layout, category, *target) : Move(added);
}

// --- 칸

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeClearRegion(Allocator& allocator) noexcept {
    return MakeWideButton(
        allocator, Text(SculptClearRegionText), Text(SculptClearRegionTip),
        &TerrainPanelLayout::PressClearRegion,
        [](const TerrainEditMode& mode) noexcept { return mode.HasSelectedRegion(); });
}

void TerrainPanelLayout::PressClearRegion() noexcept {
    mode_->ClearSelectedRegion();
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeBrushKindCell(Allocator& allocator) noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!control) {
        return ElementResult::Failure(control.Error());
    }

    ui::SegmentOption options[TerrainBrushKindCount];
    const Span<const TerrainBrushKind> brushes = TerrainBrushesOf(shape_.tool);
    for (usize index = 0; index < brushes.Size(); ++index) {
        const SculptKindButton& button = SculptKindButtons[static_cast<usize>(brushes[index])];
        ROCKS_ASSERT(button.kind == brushes[index]);
        options[index].value = static_cast<uint64>(button.kind);
        options[index].icon = ui::VectorImageKey::FromPath(button.icon);
        options[index].toolTip = Text(button.toolTip);
    }

    if (auto made = control.Value()->Initialize(
            {.options = Span<const ui::SegmentOption>(options, brushes.Size()),
             .fontSize = rowUi_.fontSize});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    control.Value()->SetOnValueChanged(
        ui::SegmentedControl::ValueHandler::CreateLambda([weak](uint64 value) noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                (void)self->mode_->SetBrushKind(static_cast<TerrainBrushKind>(value));
            }
        }));
    return Keep(control.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = control.Value().Get()](const TerrainToolSettings&) noexcept {
                        const uint64 value = static_cast<uint64>(mode_->BrushKind());
                        if (!target->HasValue(value)) {
                            LogSync(target->SetValues(Span<const uint64>(&value, 1)));
                        }
                    }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeBrushShapeCell(Allocator& allocator) noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!control) {
        return ElementResult::Failure(control.Error());
    }

    const ui::SegmentOption options[] = {
        {.value = static_cast<uint64>(TerrainBrushShape::Smooth),
         .icon = ui::VectorImageKey::FromPath("Terrain/FalloffSmooth"),
         .toolTip = Text(SculptSmoothTip)},
        {.value = static_cast<uint64>(TerrainBrushShape::Linear),
         .icon = ui::VectorImageKey::FromPath("Terrain/FalloffLinear"),
         .toolTip = Text(SculptLinearTip)},
        {.value = static_cast<uint64>(TerrainBrushShape::Spherical),
         .icon = ui::VectorImageKey::FromPath("Terrain/FalloffSpherical"),
         .toolTip = Text(SculptSphericalTip)},
        {.value = static_cast<uint64>(TerrainBrushShape::Tip),
         .icon = ui::VectorImageKey::FromPath("Terrain/FalloffTip"),
         .toolTip = Text(SculptTipTip)}};
    if (auto made = control.Value()->Initialize({.options = options, .fontSize = rowUi_.fontSize});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    control.Value()->SetOnValueChanged(
        ui::SegmentedControl::ValueHandler::CreateLambda([weak](uint64 value) noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                self->ChangeSculpt(SculptShapeTitle, [value](TerrainSculptValues& values) noexcept {
                    values.brushShape = static_cast<TerrainBrushShape>(value);
                });
            }
        }));
    return Keep(control.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [target = control.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        const uint64 value = static_cast<uint64>(settings.sculpt.brushShape);
                        if (!target->HasValue(value)) {
                            LogSync(target->SetValues(Span<const uint64>(&value, 1)));
                        }
                    }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeBrushRadiusCell(Allocator& allocator) noexcept {
    auto box = MakeLengthEntry(allocator);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.SetFractionalDigits(SculptRadiusMinDigits, SculptRadiusMaxDigits);
    if (made) {
        made = entry.Spin()->SetSliderExponent(SculptRadiusExponent);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    HookNumber(box.Value(), SculptRadiusTitle, [](TerrainPanelLayout& self, double value) noexcept {
        const auto change = [value](auto& values) noexcept {
            values.brushRadius = static_cast<float>(value);
        };
        self.IsPaintTab() ? self.ChangePaint(SculptRadiusTitle, change)
                          : self.ChangeSculpt(SculptRadiusTitle, change);
    });
    return Keep(box.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = &entry](const TerrainToolSettings& settings) noexcept {
                        // 프로젝트 설정은 패널이 열린 동안에도 바뀐다.
                        constexpr double Least = TerrainSculptValues::MinBrushRadius;
                        const TerrainToolPreferences& limits = mode_->Preferences();
                        const double most = limits.BrushSizeClampMax();
                        auto shown = target->SetValueRange(Least, most);
                        if (shown) {
                            shown = target->SetSliderRange(
                                Least, math::Clamp(static_cast<double>(limits.BrushSizeUiMax()),
                                                   Least, most));
                        }

                        if (shown) {
                            shown = ShowNumber(*target, IsPaintTab() ? settings.paint.brushRadius
                                                                     : settings.sculpt.brushRadius);
                        }

                        LogSync(shown);
                    }));
}

void TerrainPanelLayout::ResetBrushRadius() noexcept {
    ChangeSculpt("Reset Brush Size", [](TerrainSculptValues& values) noexcept {
        values.brushRadius = TerrainSculptValues{}.brushRadius;
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
