// 지형 패널의 Splines 줄(Docs/Design/Terrain 8.12.6절): 모두 고르기, 자동 회전의 두 설정, spline
// layer의 안내와 만드는 단추.
#include "TerrainPanelLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Tools/Spline/TerrainSplineOptions.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks {

namespace {

constexpr StringView SplineCategory("Splines");
constexpr TextLiteral SplineCategoryText = Loc("TerrainEditor.Panel.Category.Splines", "Splines");
constexpr TextLiteral SplineSelectAllText =
    Loc("TerrainEditor.Panel.Splines.SelectAll", "Select all");
constexpr TextLiteral SplinePointsText = Loc("TerrainEditor.Panel.Splines.Points", "Points");
constexpr TextLiteral SplinePointsTip =
    Loc("TerrainEditor.Panel.Splines.Points.ToolTip", "Select all spline points of this terrain.");
constexpr TextLiteral SplineSegmentsText = Loc("TerrainEditor.Panel.Splines.Segments", "Segments");
constexpr TextLiteral SplineSegmentsTip = Loc("TerrainEditor.Panel.Splines.Segments.ToolTip",
                                              "Select all spline segments of this terrain.");
constexpr TextLiteral SplineRotateText =
    Loc("TerrainEditor.Panel.Splines.AutoRotate", "Use Auto Rotate Point");
constexpr TextLiteral SplineRotateTip =
    Loc("TerrainEditor.Panel.Splines.AutoRotate.ToolTip",
        "If enabled, the spline point auto-rotates to maintain a smooth spline after releasing the "
        "mouse button.");
constexpr TextLiteral SplineForwardText =
    Loc("TerrainEditor.Panel.Splines.AutoRotateForward", "Auto-Rotate Always Forward");
constexpr TextLiteral SplineForwardTip =
    Loc("TerrainEditor.Panel.Splines.AutoRotateForward.ToolTip",
        "If enabled, the spline point auto-rotates in a forward direction to maintain a consistent "
        "orientation after releasing the mouse button.");
constexpr TextLiteral SplineNoticeText = Loc("TerrainEditor.Panel.Splines.Notice", "Splines Layer");
constexpr TextLiteral SplineCreateText =
    Loc("TerrainEditor.Panel.Splines.CreateLayer", "Create Splines Layer");
constexpr TextLiteral SplineCreateTip =
    Loc("TerrainEditor.Panel.Splines.CreateLayer.ToolTip",
        "Add an edit layer that receives the heights and paint of the splines.");

} // namespace

// 차례는 UE FLandscapeEditorDetailCustomization_MiscTools와 같고, 안내가 맨 아래다.
Result<void> TerrainPanelLayout::AddSplineRows(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = layout.EditCategory(SplineCategory, editor::InspectorCategoryPriority::Default,
                                     Text(SplineCategoryText));
    Row rows[] = {{.tag = "SplineSelectAll",
                   .name = Text(SplineSelectAllText),
                   .toolTip = {},
                   .make = &TerrainPanelLayout::MakeSplineSelectAll},
                  {.tag = "SplineAutoRotate",
                   .name = Text(SplineRotateText),
                   .toolTip = Text(SplineRotateTip),
                   .make = &TerrainPanelLayout::MakeSplineRotate},
                  {.tag = "SplineAutoRotateForward",
                   .name = Text(SplineForwardText),
                   .toolTip = Text(SplineForwardTip),
                   .make = &TerrainPanelLayout::MakeSplineForward},
                  {.tag = "SplineNotice",
                   .name = Text(SplineNoticeText),
                   .toolTip = {},
                   .make = &TerrainPanelLayout::MakeNotice,
                   .isWhole = true}};
    for (Row& row : rows) {
        if (added) {
            added = AddRow(layout, SplineCategory, Move(row));
        }
    }

    if (added && shape_.lacksSplineLayer) {
        added = AddRow(layout, SplineCategory,
                       {.tag = "SplineCreateLayer",
                        .name = Text(SplineCreateText),
                        .toolTip = {},
                        .make = &TerrainPanelLayout::MakeSplineLayerButton,
                        .isWhole = true});
    }

    return added;
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSplineSelectAll(Allocator& allocator) noexcept {
    const auto isEnabled = [](const TerrainEditMode& mode) noexcept {
        return mode.CanSelectSplines();
    };
    return MakeHalves(allocator,
                      MakeWideButton(allocator, Text(SplinePointsText), Text(SplinePointsTip),
                                     &TerrainPanelLayout::PressSelectSplinePoints, isEnabled),
                      MakeWideButton(allocator, Text(SplineSegmentsText), Text(SplineSegmentsTip),
                                     &TerrainPanelLayout::PressSelectSplineSegments, isEnabled));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSplineRotate(Allocator& allocator) noexcept {
    return MakeSplineCheck(allocator, &TerrainSplineOptions::autoRotates);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSplineForward(Allocator& allocator) noexcept {
    return MakeSplineCheck(allocator, &TerrainSplineOptions::rotatesForward);
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSplineCheck(Allocator& allocator,
                                    bool TerrainSplineOptions::* option) noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!line || !check) {
        return ElementResult::Failure(!line ? line.Error() : check.Error());
    }

    if (auto added =
            line.Value()->TryAddSlot(check.Value(), {.alignment = ui::StackAlignment::Center});
        !added) {
        return ElementResult::Failure(added.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakPtr<TerrainPanelLayout>(WeakFromThis()),
         option](ui::CheckState state) noexcept {
            const SharedPtr<TerrainPanelLayout> self = weak.Lock();
            if (self && self->mode_ != nullptr) {
                TerrainSplineOptions options = self->mode_->SplineOptions();
                options.*option = state == ui::CheckState::Checked;
                self->mode_->SetSplineOptions(options);
            }
        }));
    return Keep(line.Value(), Delegate<void(const TerrainToolSettings&)>::CreateLambda(
                                  [this, option, target = check.Value().Get()](
                                      const TerrainToolSettings&) noexcept {
                                      LogSync(target->SetState(mode_->SplineOptions().*option
                                                                   ? ui::CheckState::Checked
                                                                   : ui::CheckState::Unchecked));
                                  }));
}

TerrainPanelLayout::ElementResult
TerrainPanelLayout::MakeSplineLayerButton(Allocator& allocator) noexcept {
    auto made = MakeWideButton(
        allocator, Text(SplineCreateText), Text(SplineCreateTip),
        &TerrainPanelLayout::PressCreateSplineLayer,
        [](const TerrainEditMode& mode) noexcept { return mode.CanSelectSplines(); });
    if (made) {
        splineLayerButton_ = made.Value();
    }

    return made;
}

void TerrainPanelLayout::PressSelectSplinePoints() noexcept {
    mode_->SelectAllSplines(false);
}

void TerrainPanelLayout::PressSelectSplineSegments() noexcept {
    mode_->SelectAllSplines(true);
}

void TerrainPanelLayout::PressCreateSplineLayer() noexcept {
    // 만들 수 없는 까닭과 자리를 묻는 창이 이 단추 위에 열린다.
    if (const SharedPtr<ui::Element> button = splineLayerButton_.Lock()) {
        mode_->CreateSplineLayer(*button);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
