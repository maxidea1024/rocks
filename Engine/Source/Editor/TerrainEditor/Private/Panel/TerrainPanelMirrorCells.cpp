// 지형 패널의 Mirror 도구 줄(Docs/Design/Terrain 8.9.7절): 선의 자리와 방식, Recenter와 Apply 단추.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"

#include <Core/Error.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks {

namespace {

constexpr TextLiteral MirrorButtonsName = Loc("TerrainEditor.Panel.Mirror.Apply", "Apply Mirror");
constexpr TextLiteral MirrorRecenterText = Loc("TerrainEditor.Panel.Mirror.Recenter", "Recenter");
constexpr TextLiteral MirrorRecenterTip = Loc("TerrainEditor.Panel.Mirror.Recenter.ToolTip",
                                              "Center the mirror point on the current terrain");
constexpr TextLiteral MirrorApplyText = Loc("TerrainEditor.Panel.Mirror.ApplyButton", "Apply");
constexpr TextLiteral MirrorApplyTip =
    Loc("TerrainEditor.Panel.Mirror.ApplyButton.ToolTip",
        "Apply the mirror operation to the current terrain edit layer");

// 두 단추 사이의 틈이다(UE 3 + 3).
constexpr float MirrorButtonGap = 6.0f;

} // namespace

// 차례는 UE FLandscapeEditorDetailCustomization_MiscTools와 같다.
Result<void> TerrainPanelLayout::AddMirrorRows(editor::InspectorLayoutBuilder& layout,
                                               StringView category) noexcept {
    auto added = AddField(layout, category, "mirrorPoint");
    if (added) {
        added = AddField(layout, category, "mirror.operation");
    }

    if (added) {
        added = AddRow(layout, category,
                       {.tag = "MirrorButtons",
                        .name = Text(MirrorButtonsName),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeMirrorButtons,
                        .isWhole = true});
    }

    if (added) {
        added = AddField(layout, category, "mirror.smoothingWidth");
    }

    return added;
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeMirrorButtons(Allocator& allocator) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto recenter = MakeButton(allocator, Text(MirrorRecenterText), Text(MirrorRecenterTip), false,
                               &TerrainPanelLayout::PressRecenterMirror);
    auto apply = MakeButton(allocator, Text(MirrorApplyText), Text(MirrorApplyTip), false,
                            &TerrainPanelLayout::PressApplyMirror);
    if (!row || !recenter || !apply) {
        return ElementResult::Failure(!row        ? row.Error()
                                      : !recenter ? recenter.Error()
                                                  : apply.Error());
    }

    auto made = row.Value()->TryAddSlot(recenter.Value(), ui::Fill(1));
    if (made) {
        made = row.Value()->TryAddSlot(
            apply.Value(), {.rule = ui::StackSizeRule::Fill, .before = MirrorButtonGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    mirrorButton_ = apply.Value();
    return Keep(row.Value(),
                Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                    [this, target = apply.Value().Get()](const TerrainToolSettings&) noexcept {
                        target->SetEnabled(mode_->CanApplyMirror());
                    }));
}

void TerrainPanelLayout::PressRecenterMirror() noexcept {
    mode_->RecenterMirror();
}

void TerrainPanelLayout::PressApplyMirror() noexcept {
    // 까닭을 알리는 창이 이 단추 위에 열린다.
    if (const SharedPtr<ui::Element> button = mirrorButton_.Lock()) {
        mode_->ApplyMirror(*button);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
