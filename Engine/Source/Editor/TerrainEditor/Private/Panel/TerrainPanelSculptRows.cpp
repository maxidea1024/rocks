// 지형 패널의 Sculpt 도구 줄(Docs/Design/Terrain 8.9.3절): 도구마다 보이는 설정, 감쇠 모양 단추, 붓
// 크기 칸.
#include "TerrainPanelLayout.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Tools/TerrainToolTable.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainBrushShape.h>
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
constexpr usize SculptCategoryCount = 4;
constexpr StringView SculptCategoryOrder[SculptCategoryCount] = {
    SculptEditorCategory, SculptToolCategory, SculptBrushCategory, SculptMaskCategory};
constexpr TextLiteral SculptCategoryTexts[SculptCategoryCount] = {
    Loc("TerrainEditor.Panel.Category.Editor", "Terrain Editor"),
    Loc("TerrainEditor.Panel.Category.Tool", "Tool Settings"),
    Loc("TerrainEditor.Panel.Category.Brush", "Brush Settings"),
    Loc("TerrainEditor.Panel.Category.Mask", "Select Mask")};

constexpr TextLiteral SculptShapeText = Loc("TerrainEditor.Panel.BrushShape", "Brush Falloff");
constexpr TextLiteral SculptShapeTip = Loc("TerrainEditor.Panel.BrushShape.ToolTip",
                                           "Selects the profile shape of the brush falloff.");
constexpr TextLiteral SculptRadiusText = Loc("TerrainEditor.Panel.BrushRadius", "Brush Size");
constexpr TextLiteral SculptRadiusTip =
    Loc("TerrainEditor.Panel.BrushRadius.ToolTip",
        "Radius of the sculpt brush. The maximum slider and input values can be set in the Terrain "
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

constexpr StringView SculptShapeTitle("Change Brush Falloff Type");
constexpr StringView SculptRadiusTitle("Change Brush Size");

// 끌기에서 작은 크기에 자리를 더 준다(UE SliderExponent).
constexpr float SculptRadiusExponent = 3.0f;
constexpr int32 SculptRadiusMinDigits = 1;
constexpr int32 SculptRadiusMaxDigits = 2;

// 줄이 보이는 도구다.
constexpr uint32 SculptToolBit(TerrainSculptTool tool) noexcept {
    return 1u << static_cast<uint32>(tool);
}

constexpr uint32 SculptEveryTool = ~0u;
constexpr uint32 SculptFlattenOnly = SculptToolBit(TerrainSculptTool::Flatten);
constexpr uint32 SculptSmoothOnly = SculptToolBit(TerrainSculptTool::Smooth);
constexpr uint32 SculptNoiseOnly = SculptToolBit(TerrainSculptTool::Noise);

// 필드의 값 편집기 대신 쓰는 칸이다.
enum class SculptCell : uint8 {
    Default,
    FlattenHeight,
    TerraceInterval
};

struct SculptFieldRow {
    StringView tag;
    // TerrainToolSettings에서 시작하는 경로다.
    StringView field;
    uint32 tools = SculptEveryTool;
    bool isAdvanced = false;
    SculptCell cell = SculptCell::Default;
};

// 차례는 UE ULandscapeEditorObject의 선언 순서다.
constexpr SculptFieldRow SculptToolFields[] = {
    {.tag = "strength", .field = "sculpt.strength"},
    {.tag = "combinesLayers",
     .field = "sculpt.combinesLayers",
     .tools = SculptSmoothOnly | SculptFlattenOnly},
    {.tag = "flattenMode", .field = "sculpt.flattenMode", .tools = SculptFlattenOnly},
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
    {.tag = "smoothRadius", .field = "sculpt.smoothRadius", .tools = SculptSmoothOnly},
    {.tag = "detailScale", .field = "sculpt.detailScale", .tools = SculptSmoothOnly},
    {.tag = "noiseMode", .field = "sculpt.noiseMode", .tools = SculptNoiseOnly},
    {.tag = "noiseScale", .field = "sculpt.noiseScale", .tools = SculptNoiseOnly}};

constexpr SculptFieldRow SculptBrushFields[] = {
    {.tag = "brushFalloff", .field = "sculpt.brushFalloff"},
    {.tag = "usesClay",
     .field = "sculpt.usesClay",
     .tools = SculptToolBit(TerrainSculptTool::Sculpt)},
    {.tag = "applyWithoutMoving", .field = "applyWithoutMovingSculpt"}};

constexpr SculptFieldRow SculptMaskFields[] = {
    {.tag = "usesRegion", .field = "sculpt.usesRegion"},
    {.tag = "invertsRegion", .field = "sculpt.invertsRegion"}};

// makeCell(SculptCell)은 그 칸의 InspectorRowFactory를 준다. Default면 비어 있다.
template <typename MakeCell>
Result<void> AddSculptFields(editor::InspectorLayoutBuilder& layout, StringView category,
                             TerrainSculptTool tool, Span<const SculptFieldRow> fields,
                             const MakeCell& makeCell) noexcept {
    for (const SculptFieldRow& field : fields) {
        if ((field.tools & SculptToolBit(tool)) == 0) {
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

    if (added) {
        added = AddRow(layout, SculptEditorCategory,
                       {.tag = "BrushShape",
                        .name = Text(SculptShapeText),
                        .toolTip = Text(SculptShapeTip),
                        .make = &TerrainPanelLayout::MakeBrushShapeCell});
    }

    const TerrainSculptTool tool = *TerrainSculptToolOf(shape_.tool);
    const auto makeCell = [this](SculptCell cell) noexcept {
        switch (cell) {
        case SculptCell::FlattenHeight:
            return MakeFactory(&TerrainPanelLayout::MakeFlattenHeightCell);
        case SculptCell::TerraceInterval:
            return MakeFactory(&TerrainPanelLayout::MakeTerraceIntervalCell);
        case SculptCell::Default:
            break;
        }

        return editor::InspectorRowFactory();
    };
    if (added) {
        added = AddSculptFields(layout, SculptToolCategory, tool, SculptToolFields, makeCell);
    }

    if (added) {
        added = AddRow(layout, SculptBrushCategory,
                       {.tag = "BrushRadius",
                        .name = Text(SculptRadiusText),
                        .toolTip = Text(SculptRadiusTip),
                        .make = &TerrainPanelLayout::MakeBrushRadiusCell,
                        .reset = &TerrainPanelLayout::ResetBrushRadius,
                        .isDefault = [](const TerrainToolSettings& settings) noexcept {
                            return settings.sculpt.brushRadius == TerrainSculptValues{}.brushRadius;
                        }});
    }

    if (added) {
        added = AddSculptFields(layout, SculptBrushCategory, tool, SculptBrushFields, makeCell);
    }

    if (added && shape_.hasRegion) {
        added = AddSculptFields(layout, SculptMaskCategory, tool, SculptMaskFields, makeCell);
    }

    return added;
}

// --- 칸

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
        self.ChangeSculpt(SculptRadiusTitle, [value](TerrainSculptValues& values) noexcept {
            values.brushRadius = static_cast<float>(value);
        });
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
                            shown = ShowNumber(*target, settings.sculpt.brushRadius);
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
