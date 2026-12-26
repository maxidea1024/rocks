// 지형 패널의 Paint 탭과 칠 layer 묶음의 칸(Docs/Design/Terrain 8.10.3절): 칠할 때의 Flatten 방식,
// 구멍을 보일 수 없다는 주의, layer 수에 제한이 없다는 안내.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>

namespace rocks {

namespace {

constexpr TextLiteral PaintHolelessText =
    Loc("TerrainEditor.Panel.Holeless",
        "Some areas cannot show holes because their component or terrain material has no Terrain "
        "Visibility Mask node.");
constexpr TextLiteral PaintNoLimitText =
    Loc("TerrainEditor.Panel.NoLayerLimit",
        "This terrain has no layer limit. Set Max Painted Layers Per Component on the Terrain "
        "actor to limit the layers.");
constexpr TextLiteral PaintBothText = Loc("TerrainEditor.Panel.PaintFlatten.Both", "Both");
constexpr TextLiteral PaintBothTip =
    Loc("TerrainEditor.Panel.PaintFlatten.Both.ToolTip", "Raise and lower the weights.");
constexpr TextLiteral PaintRaiseText = Loc("TerrainEditor.Panel.PaintFlatten.Raise", "Raise");
constexpr TextLiteral PaintRaiseTip =
    Loc("TerrainEditor.Panel.PaintFlatten.Raise.ToolTip", "Only raise lower weights.");
constexpr TextLiteral PaintLowerText = Loc("TerrainEditor.Panel.PaintFlatten.Lower", "Lower");
constexpr TextLiteral PaintLowerTip =
    Loc("TerrainEditor.Panel.PaintFlatten.Lower.ToolTip", "Only lower higher weights.");

constexpr StringView PaintFlattenTitle("Change Flatten Mode");

// 칠하기에서 mode가 하는 일이다. 높이만의 두 방식은 Both로 일한다(TerrainPaintStroke).
constexpr TerrainFlattenMode PaintFlattenShown(TerrainFlattenMode mode) noexcept {
    return mode == TerrainFlattenMode::Raise || mode == TerrainFlattenMode::Lower
               ? mode
               : TerrainFlattenMode::Both;
}

} // namespace

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeNoticeBox(Allocator& allocator,
                                                                    ui::NoticeKind kind,
                                                                    Text&& message) noexcept {
    auto box = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    auto made = box.Value()->Initialize(
        {.kind = kind, .message = Move(message), .fontSize = rowUi_.fontSize});
    return made ? ElementResult::Success(box.Value()) : ElementResult::Failure(made.Error());
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeHoleNotice(Allocator& allocator) noexcept {
    return MakeNoticeBox(allocator, ui::NoticeKind::Warning, Text(PaintHolelessText));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeNoLimitNotice(Allocator& allocator) noexcept {
    return MakeNoticeBox(allocator, ui::NoticeKind::Info, Text(PaintNoLimitText));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakePaintFlattenCell(Allocator& allocator) noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!control) {
        return ElementResult::Failure(control.Error());
    }

    const ui::SegmentOption options[] = {{.value = static_cast<uint64>(TerrainFlattenMode::Both),
                                          .text = Text(PaintBothText),
                                          .toolTip = Text(PaintBothTip)},
                                         {.value = static_cast<uint64>(TerrainFlattenMode::Raise),
                                          .text = Text(PaintRaiseText),
                                          .toolTip = Text(PaintRaiseTip)},
                                         {.value = static_cast<uint64>(TerrainFlattenMode::Lower),
                                          .text = Text(PaintLowerText),
                                          .toolTip = Text(PaintLowerTip)}};
    if (auto made = control.Value()->Initialize({.options = options, .fontSize = rowUi_.fontSize});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    control.Value()->SetOnValueChanged(
        ui::SegmentedControl::ValueHandler::CreateLambda([weak](uint64 value) noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                self->ChangeSculpt(PaintFlattenTitle,
                                   [value](TerrainSculptValues& values) noexcept {
                                       values.flattenMode = static_cast<TerrainFlattenMode>(value);
                                   });
            }
        }));
    return Keep(control.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [target = control.Value().Get()](const TerrainToolSettings& settings) noexcept {
                        const uint64 value =
                            static_cast<uint64>(PaintFlattenShown(settings.sculpt.flattenMode));
                        if (!target->HasValue(value)) {
                            LogSync(target->SetValues(Span<const uint64>(&value, 1)));
                        }
                    }));
}

void TerrainPanelLayout::ResetPaintRadius() noexcept {
    ChangePaint("Reset Brush Size", [](TerrainPaintValues& values) noexcept {
        values.brushRadius = TerrainPaintValues{}.brushRadius;
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
