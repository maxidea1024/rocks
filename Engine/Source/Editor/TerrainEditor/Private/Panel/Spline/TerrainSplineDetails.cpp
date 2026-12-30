// spline 점과 segment의 Inspector 줄(Docs/Design/Terrain 8.12.6절).
#include "TerrainSplineDetails.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Mode/TerrainEditChoice.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Tools/Spline/TerrainSplineSelection.h"
#include "../../Tools/Spline/TerrainSplineStep.h"
#include "../Layers/TerrainLayerIconButton.h"
#include "TerrainSplineSocketChoices.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr StringView SplineDetailsOwner("TerrainEditor");
// 두 클래스의 필드가 있는 범주다(TerrainSplinePoint.h, TerrainSplineSegment.h).
constexpr StringView SplineDetailsCategory("Terrain Spline");
constexpr TextLiteral SplineDetailsCategoryText =
    Loc("TerrainEditor.SplineDetails.Category", "Terrain Spline");
constexpr TextLiteral SplineOwnerText = Loc("TerrainEditor.SplineDetails.Owner", "Owner: {Name}");
constexpr TextLiteral SplineOwnerName = Loc("TerrainEditor.SplineDetails.OwnerName", "Owner");
constexpr TextLiteral SplineFlipText =
    Loc("TerrainEditor.SplineDetails.Flip", "Flip Selected Segment(s)");
constexpr TextLiteral SplineStepsTexts[] = {
    Loc("TerrainEditor.SplineDetails.SelectPoints", "Select Spline Points"),
    Loc("TerrainEditor.SplineDetails.SelectSegments", "Select Spline Segments")};

// 단추 사이의 간격과, 구분선 양쪽의 간격, 구분선의 두께다(UE).
constexpr float SplineStepGap = 2;
constexpr float SplineDividerGap = 6;
constexpr float SplineDividerThickness = 2;
// 단추 여덟과 구분선이 모두 들어가는 값 칸의 너비다.
constexpr ui::PropertyGridValueWidth SplineStepsWidth{190.0f, 190.0f};

// 단추 하나다. toolTips는 점의 것과 segment의 것이다.
struct SplineButton {
    ui::VectorImageKey icon;
    TextLiteral toolTips[2];
};

// TerrainSplineStep의 차례다.
constexpr SplineButton SplineStepButtons[TerrainSplineStepCount] = {
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplineFirst"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.FirstPoint", "Select first spline point."),
                  Loc("TerrainEditor.SplineDetails.FirstSegment", "Select first spline segment.")}},
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplineAddPrevious"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.AddPreviousPoint",
                      "Add previous point to current selection."),
                  Loc("TerrainEditor.SplineDetails.AddPreviousSegment",
                      "Add previous segment to current selection.")}},
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplinePrevious"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.PreviousPoint", "Select previous point."),
                  Loc("TerrainEditor.SplineDetails.PreviousSegment", "Select previous segment.")}},
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplineNext"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.NextPoint", "Select next point."),
                  Loc("TerrainEditor.SplineDetails.NextSegment", "Select next segment.")}},
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplineAddNext"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.AddNextPoint",
                      "Add next point to current selection."),
                  Loc("TerrainEditor.SplineDetails.AddNextSegment",
                      "Add next segment to current selection.")}},
    {.icon = ui::VectorImageKey::FromPath("Terrain/SplineLast"),
     .toolTips = {Loc("TerrainEditor.SplineDetails.LastPoint", "Select last spline point."),
                  Loc("TerrainEditor.SplineDetails.LastSegment", "Select last spline segment.")}}};

constexpr SplineButton SplineAllButton{
    .icon = ui::VectorImageKey::FromPath("Terrain/SplineSelectAll"),
    .toolTips = {Loc("TerrainEditor.SplineDetails.AllPoints", "Select all points."),
                 Loc("TerrainEditor.SplineDetails.AllSegments", "Select all segments.")}};
constexpr TextLiteral SplineToSegmentsTip =
    Loc("TerrainEditor.SplineDetails.ToSegments", "Switch selected points to segments.");
constexpr TextLiteral SplineToPointsTip =
    Loc("TerrainEditor.SplineDetails.ToPoints", "Switch selected segments to points.");
constexpr ui::VectorImageKey SplineToSegmentsIcon =
    ui::VectorImageKey::FromPath("Terrain/SplineToSegments");
constexpr ui::VectorImageKey SplineToPointsIcon =
    ui::VectorImageKey::FromPath("Terrain/SplineToPoints");

} // namespace

// --- 등록

Result<void> TerrainSplineDetails::Register(editor::InspectorClassLayouts& layouts) noexcept {
    Unregister();
    layouts_ = &layouts;
    const TypeId types[] = {GeneratedType<TerrainSplinePoint>::Id(),
                            GeneratedType<TerrainSplineSegment>::Id()};
    for (const TypeId type : types) {
        auto added = layouts.Register(
            type, SplineDetailsOwner,
            editor::InspectorClassLayoutCall::CreateRaw(this, &TerrainSplineDetails::Customize));
        if (!added) {
            Unregister();
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainSplineDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(SplineDetailsOwner);
        layouts_ = nullptr;
    }
}

TerrainEditMode* TerrainSplineDetails::FindMode() const noexcept {
    return modes_.ActiveId() == TerrainEditMode::Id ? static_cast<TerrainEditMode*>(modes_.Active())
                                                    : nullptr;
}

// --- 배치

template <typename Make>
editor::InspectorRowFactory TerrainSplineDetails::MakeFactory(Make make) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainSplineDetails>(WeakFromThis()),
         make](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainSplineDetails> self = weak.Lock();
            return self ? make(*self, allocator) : ElementResult::Failure(ErrorCode::NotReady);
        });
}

Result<void> TerrainSplineDetails::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    const TerrainEditMode* const mode = FindMode();
    const TerrainSplineSelection* const selected =
        mode != nullptr ? mode->SelectedSplines() : nullptr;
    // 다른 객체의 묶음 안이면 이 단추들이 가리킬 것이 아니다.
    if (selected == nullptr || layout.Targets().IsEmpty() || !layout.Instance().IsEmpty()) {
        return Result<void>::Success();
    }

    const auto isOurs = selected->ContainsAll(layout.Targets());
    if (!isOurs || !isOurs.Value()) {
        return isOurs ? Result<void>::Success() : Result<void>::Failure(isOurs.Error());
    }

    rowUi_ = layout.RowUi();
    const bool isSegment = layout.BaseType().Id() == GeneratedType<TerrainSplineSegment>::Id();
    auto added =
        layout.EditCategory(SplineDetailsCategory, editor::InspectorCategoryPriority::Transform,
                            Text(SplineDetailsCategoryText));
    if (added) {
        editor::InspectorCustomRow owner;
        owner.tag = "Owner";
        owner.name = Text(SplineOwnerName);
        owner.makeWholeRow =
            MakeFactory([](TerrainSplineDetails& self, Allocator& allocator) noexcept {
                return self.MakeOwner(allocator);
            });
        added = layout.AddCustomRow(SplineDetailsCategory, Move(owner));
    }

    if (added) {
        editor::InspectorCustomRow steps;
        steps.tag = "SelectSplineElements";
        steps.name = Text(SplineStepsTexts[isSegment ? 1 : 0]);
        steps.valueWidth = SplineStepsWidth;
        steps.makeValue =
            MakeFactory([isSegment](TerrainSplineDetails& self, Allocator& allocator) noexcept {
                return self.MakeSteps(allocator, isSegment);
            });
        added = layout.AddCustomRow(SplineDetailsCategory, Move(steps));
    }

    if (added && isSegment) {
        editor::InspectorCustomRow flip;
        flip.tag = "FlipSegments";
        flip.name = Text(SplineFlipText);
        flip.makeWholeRow =
            MakeFactory([](TerrainSplineDetails& self, Allocator& allocator) noexcept {
                return self.MakeFlip(allocator);
            });
        added = layout.AddCustomRow(SplineDetailsCategory, Move(flip));
    }

    return added && isSegment ? AddSocketChoices(layout) : Move(added);
}

Result<void>
TerrainSplineDetails::AddSocketChoices(editor::InspectorLayoutBuilder& layout) noexcept {
    for (const bool isEnd : {false, true}) {
        auto made = SharedPtr<TerrainSplineSocketChoices>::TryMake(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const SharedPtr<TerrainSplineSocketChoices> choices = made.Value();
        choices->isEnd = isEnd;
        if (auto copied = choices->segments.TryAppend(layout.Targets()); !copied) {
            return copied;
        }

        editor::InspectorFieldOptions options;
        // 모드가 끝난 뒤에 남은 칸은 지금 이름만 보인다.
        options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
            [weak = WeakPtr<TerrainSplineDetails>(WeakFromThis()),
             choices](Array<String>& out) noexcept {
                const SharedPtr<TerrainSplineDetails> self = weak.Lock();
                const TerrainEditMode* const mode = self ? self->FindMode() : nullptr;
                return mode != nullptr ? mode->ReadSplineSockets(*choices, out)
                                       : Result<void>::Success();
            });
        options.label = editor::InspectorOptionLabeler::CreateLambda(
            [choices](StringView name, String& out) noexcept {
                return choices->Describe(name, out);
            });
        options.empty = editor::InspectorEmptyOption::Offered;
        if (auto set = layout.SetFieldOptions(isEnd ? "end.socketName" : "start.socketName",
                                              Move(options));
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// --- 칸

TerrainSplineDetails::ElementResult
TerrainSplineDetails::MakeOwner(Allocator& allocator) const noexcept {
    const TerrainEditMode* const mode = FindMode();
    Array<TerrainEditChoice> terrains(allocator_);
    if (auto read = mode != nullptr ? mode->CollectTerrains(terrains) : Result<void>::Success();
        !read) {
        return ElementResult::Failure(read.Error());
    }

    StringView name;
    for (const TerrainEditChoice& terrain : terrains) {
        if (terrain.terrainGuid == mode->TerrainGuid()) {
            name = terrain.label.View();
        }
    }

    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                    SplineOwnerText.Format({{"Name", Text::FromValue(name)}}),
                                    rowUi_.fontSize);
    return label ? ElementResult::Success(label.Value()) : ElementResult::Failure(label.Error());
}

TerrainSplineDetails::ElementResult TerrainSplineDetails::MakeSteps(Allocator& allocator,
                                                                    bool isSegment) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    const usize kind = isSegment ? 1 : 0;
    const WeakPtr<TerrainSplineDetails> weak = WeakFromThis();
    // press와 isEnabled는 켜진 모드를 받는다. 모드가 끝났으면 단추는 꺼진다.
    const auto add = [&](ui::VectorImageKey icon, const TextLiteral& toolTip, auto press,
                         auto isEnabled) noexcept -> Result<void> {
        auto button = MakeTerrainLayerIconButton(allocator, rowUi_.shaper, icon, Text(toolTip));
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda([weak, press]() noexcept {
            const SharedPtr<TerrainSplineDetails> self = weak.Lock();
            if (TerrainEditMode* const mode = self ? self->FindMode() : nullptr) {
                press(*mode);
            }
        }));
        auto made = button.Value()->BindEnabled(
            Delegate<bool()>::CreateLambda([weak, isEnabled]() noexcept {
                const SharedPtr<TerrainSplineDetails> self = weak.Lock();
                const TerrainEditMode* const mode = self ? self->FindMode() : nullptr;
                return mode != nullptr && isEnabled(*mode);
            }));
        return made ? row.Value()->TryAddSlot(
                          button.Value(),
                          {.after = SplineStepGap, .alignment = ui::StackAlignment::Center})
                    : Move(made);
    };
    const auto canSelect = [](const TerrainEditMode& mode) noexcept {
        return mode.CanSelectSplines();
    };
    for (usize index = 0; index < TerrainSplineStepCount; ++index) {
        const auto step = static_cast<TerrainSplineStep>(index);
        if (step == TerrainSplineStep::Next) {
            // 앞으로 가는 단추와 뒤로 가는 단추의 사이다(UE).
            if (auto added = add(
                    SplineAllButton.icon, SplineAllButton.toolTips[kind],
                    [](TerrainEditMode& mode) noexcept { mode.SelectConnectedSplines(); },
                    canSelect);
                !added) {
                return ElementResult::Failure(added.Error());
            }
        }

        const SplineButton& button = SplineStepButtons[index];
        if (auto added = add(
                button.icon, button.toolTips[kind],
                [step](TerrainEditMode& mode) noexcept { mode.StepSplines(step); },
                [step](const TerrainEditMode& mode) noexcept { return mode.CanStepSplines(step); });
            !added) {
            return ElementResult::Failure(added.Error());
        }
    }

    auto divider =
        SharedPtr<ui::Separator>::TryMake(allocator, allocator, ui::Orientation::Vertical);
    auto made = divider ? divider.Value()->SetThickness(SplineDividerThickness)
                        : Result<void>::Failure(divider.Error());
    if (made) {
        made = row.Value()->TryAddSlot(divider.Value(), {.before = SplineDividerGap,
                                                         .after = SplineDividerGap,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = add(
            isSegment ? SplineToPointsIcon : SplineToSegmentsIcon,
            isSegment ? SplineToPointsTip : SplineToSegmentsTip,
            [](TerrainEditMode& mode) noexcept { mode.SwitchSplineKind(); }, canSelect);
    }

    return made ? ElementResult::Success(row.Value()) : ElementResult::Failure(made.Error());
}

TerrainSplineDetails::ElementResult TerrainSplineDetails::MakeFlip(Allocator& allocator) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, Text(SplineFlipText), rowUi_.fontSize);
    if (!row || !button || !label) {
        return ElementResult::Failure(!row      ? row.Error()
                                      : !button ? button.Error()
                                                : label.Error());
    }

    // 고칠 수 없는 까닭의 창이 이 단추 위에 열린다. 단추는 자기 함수보다 오래 산다.
    const WeakPtr<TerrainSplineDetails> weak = WeakFromThis();
    auto made = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked =
             Delegate<void()>::CreateLambda([weak, from = button.Value().Get()]() noexcept {
                 const SharedPtr<TerrainSplineDetails> self = weak.Lock();
                 if (TerrainEditMode* const mode = self ? self->FindMode() : nullptr) {
                     mode->FlipSplineSegments(*from);
                 }
             })});
    if (made) {
        made = button.Value()->BindEnabled(Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<TerrainSplineDetails> self = weak.Lock();
            const TerrainEditMode* const mode = self ? self->FindMode() : nullptr;
            return mode != nullptr && mode->CanSelectSplines();
        }));
    }

    if (made) {
        made = row.Value()->TryAddSlot(button.Value(), ui::Fill(1));
    }

    return made ? ElementResult::Success(row.Value()) : ElementResult::Failure(made.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
