// 지형 패널의 경사로 도구 칸(Docs/Design/Terrain 8.9.5절): 안내, Reset과 Add Ramp 단추.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"

#include <Core/Error.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr TextLiteral RampHintText =
    Loc("TerrainEditor.Panel.Ramp.Hint", "Click to add ramp points, then press \"Add Ramp\".");
constexpr TextLiteral RampHintName = Loc("TerrainEditor.Panel.Ramp", "Ramp");
constexpr TextLiteral RampButtonsName = Loc("TerrainEditor.Panel.Ramp.Apply", "Apply Ramp");
constexpr TextLiteral RampResetText = Loc("TerrainEditor.Panel.Ramp.Reset", "Reset");
constexpr TextLiteral RampResetTip =
    Loc("TerrainEditor.Panel.Ramp.Reset.ToolTip", "Clear the added ramp points");
constexpr TextLiteral RampAddText = Loc("TerrainEditor.Panel.Ramp.Add", "Add Ramp");
constexpr TextLiteral RampAddTip =
    Loc("TerrainEditor.Panel.Ramp.Add.ToolTip",
        "Applies the current ramp to the height map of the currently selected edit layer");

// 두 단추 사이의 틈이다(UE 3 + 3).
constexpr float RampButtonGap = 6.0f;

} // namespace

Result<void> TerrainPanelLayout::AddRampRows(editor::InspectorLayoutBuilder& layout,
                                             StringView category) noexcept {
    auto added = AddRow(layout, category,
                        {.tag = "RampHint",
                         .name = Text(RampHintName),
                         .toolTip = {},
                         .make = &TerrainPanelLayout::MakeRampHint,
                         .isWhole = true});
    if (added) {
        added = AddRow(layout, category,
                       {.tag = "RampButtons",
                        .name = Text(RampButtonsName),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeRampButtons,
                        .isWhole = true});
    }

    return added;
}

TerrainPanelLayout::ElementResult TerrainPanelLayout::MakeRampHint(Allocator& allocator) noexcept {
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(RampHintText), rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    // 좁은 패널에서 줄을 바꾼다.
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
    return wrapped ? ElementResult::Success(label.Value())
                   : ElementResult::Failure(wrapped.Error());
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeRampButtons(Allocator& allocator) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto reset = MakeButton(allocator, Text(RampResetText), Text(RampResetTip), false,
                            &TerrainPanelLayout::PressResetRamp);
    auto add = MakeButton(allocator, Text(RampAddText), Text(RampAddTip), false,
                          &TerrainPanelLayout::PressAddRamp);
    if (!row || !reset || !add) {
        return ElementResult::Failure(!row ? row.Error() : !reset ? reset.Error() : add.Error());
    }

    auto made = row.Value()->TryAddSlot(reset.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(add.Value(),
                                       {.rule = ui::StackSizeRule::Fill, .before = RampButtonGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    rampButton_ = add.Value();
    return Keep(row.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = add.Value().Get()](const TerrainToolSettings&) noexcept {
                        target->SetEnabled(mode_->CanApplyRamp());
                    }));
}

void TerrainPanelLayout::PressResetRamp() noexcept {
    mode_->ResetRamp();
}

void TerrainPanelLayout::PressAddRamp() noexcept {
    // 까닭을 알리는 창이 이 단추 위에 열린다.
    if (const SharedPtr<ui::Element> button = rampButton_.Lock()) {
        mode_->ApplyRamp(*button);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
