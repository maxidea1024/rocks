#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/CurveViewCommands.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveCommands{"ToolElements.Curves"};

constexpr TextLiteral CurveCommandCategory =
    Loc("ToolElements.CurveCommands.Category", "Curve Editor",
        {.note = "Heading of the curve editor shortcuts in the shortcut list."});

struct CurveCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    KeyChord chord;
};

// 단축키는 UE와 같다. TangentCurve에 Smart Auto가 없어 0번은 비운다.
constexpr CurveCommandRow CurveCommandRows[] = {
    {CurveFitCommand,
     Loc("ToolElements.CurveCommands.Fit", "Fit"),
     Loc("ToolElements.CurveCommands.FitToolTip",
         "Fit the view to the selected keys, or to all curves."),
     {.key = input::Key::F}},
    {CurveFitTimeCommand,
     Loc("ToolElements.CurveCommands.FitTime", "Fit Horizontal"),
     Loc("ToolElements.CurveCommands.FitTimeToolTip",
         "Fit the time range to the selected keys, or to all curves."),
     {}},
    {CurveFitValueCommand,
     Loc("ToolElements.CurveCommands.FitValue", "Fit Vertical"),
     Loc("ToolElements.CurveCommands.FitValueToolTip",
         "Fit the value range to the selected keys, or to all curves."),
     {}},
    {CurveSelectAllCommand,
     Loc("ToolElements.CurveCommands.SelectAll", "Select All Keys"),
     Loc("ToolElements.CurveCommands.SelectAllToolTip", "Select every key of every curve."),
     {.key = input::Key::A, .control = true}},
    {CurveDeselectAllCommand,
     Loc("ToolElements.CurveCommands.DeselectAll", "Deselect All Keys"),
     Loc("ToolElements.CurveCommands.DeselectAllToolTip", "Clear the key selection."),
     {.key = input::Key::D, .control = true}},
    {CurveDeleteKeysCommand,
     CommonText::Delete,
     Loc("ToolElements.CurveCommands.DeleteToolTip", "Delete the selected keys."),
     {.key = input::Key::Delete}},
    {CurveAddKeysCommand,
     Loc("ToolElements.CurveCommands.AddKeys", "Add Key"),
     Loc("ToolElements.CurveCommands.AddKeysToolTip",
         "Add a key to every curve at the current time."),
     {.key = input::Key::Enter}},
    {CurveNudgeLeftCommand,
     Loc("ToolElements.CurveCommands.NudgeLeft", "Move Keys Left"),
     Loc("ToolElements.CurveCommands.NudgeLeftToolTip",
         "Move the selected keys one time step to the left."),
     {.key = input::Key::Left, .control = true}},
    {CurveNudgeRightCommand,
     Loc("ToolElements.CurveCommands.NudgeRight", "Move Keys Right"),
     Loc("ToolElements.CurveCommands.NudgeRightToolTip",
         "Move the selected keys one time step to the right."),
     {.key = input::Key::Right, .control = true}},
    {CurveInterpAutoCommand,
     Loc("ToolElements.CurveCommands.InterpAuto", "Auto"),
     Loc("ToolElements.CurveCommands.InterpAutoToolTip",
         "Cubic interpolation with automatic tangents."),
     {.key = input::Key::Digit1}},
    {CurveInterpUserCommand,
     Loc("ToolElements.CurveCommands.InterpUser", "User"),
     Loc("ToolElements.CurveCommands.InterpUserToolTip",
         "Cubic interpolation with tangents you set; both sides stay in line."),
     {.key = input::Key::Digit2}},
    {CurveInterpBreakCommand,
     Loc("ToolElements.CurveCommands.InterpBreak", "Break"),
     Loc("ToolElements.CurveCommands.InterpBreakToolTip",
         "Cubic interpolation with separate tangents on each side."),
     {.key = input::Key::Digit3}},
    {CurveInterpLinearCommand,
     Loc("ToolElements.CurveCommands.InterpLinear", "Linear"),
     Loc("ToolElements.CurveCommands.InterpLinearToolTip", "Linear interpolation to the next key."),
     {.key = input::Key::Digit4}},
    {CurveInterpConstantCommand,
     Loc("ToolElements.CurveCommands.InterpConstant", "Constant"),
     Loc("ToolElements.CurveCommands.InterpConstantToolTip",
         "Keep the value of this key until the next key."),
     {.key = input::Key::Digit5}},
    {CurveWeightedCommand,
     Loc("ToolElements.CurveCommands.Weighted", "Weighted Tangents"),
     Loc("ToolElements.CurveCommands.WeightedToolTip",
         "Let the length of a tangent handle change the curve."),
     {.key = input::Key::W, .control = true}},
    {CurveFlattenCommand,
     Loc("ToolElements.CurveCommands.Flatten", "Flatten"),
     Loc("ToolElements.CurveCommands.FlattenToolTip", "Make the selected tangents horizontal."),
     {.key = input::Key::Digit6}},
    {CurveStraightenCommand,
     Loc("ToolElements.CurveCommands.Straighten", "Straighten"),
     Loc("ToolElements.CurveCommands.StraightenToolTip",
         "Set both tangents of each selected key to their average."),
     {}},
    {CurveExtrapolateBeforeCycleCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeCycle", "Cycle"),
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeCycleToolTip",
         "Pre-Infinity: repeat the curve."),
     {}},
    {CurveExtrapolateBeforeCycleWithOffsetCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeCycleWithOffset", "Cycle with Offset"),
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeCycleWithOffsetToolTip",
         "Pre-Infinity: repeat the curve and add the change of each cycle, so the value does not "
         "jump."),
     {}},
    {CurveExtrapolateBeforeOscillateCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeOscillate", "Oscillate"),
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeOscillateToolTip",
         "Pre-Infinity: play the curve back and forth."),
     {}},
    {CurveExtrapolateBeforeLinearCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeLinear", "Linear"),
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeLinearToolTip",
         "Pre-Infinity: continue in a straight line."),
     {}},
    {CurveExtrapolateBeforeConstantCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeConstant", "Constant"),
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeConstantToolTip",
         "Pre-Infinity: keep the value of the end key."),
     {}},
    {CurveExtrapolateAfterCycleCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateAfterCycle", "Cycle"),
     Loc("ToolElements.CurveCommands.ExtrapolateAfterCycleToolTip",
         "Post-Infinity: repeat the curve."),
     {}},
    {CurveExtrapolateAfterCycleWithOffsetCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateAfterCycleWithOffset", "Cycle with Offset"),
     Loc("ToolElements.CurveCommands.ExtrapolateAfterCycleWithOffsetToolTip",
         "Post-Infinity: repeat the curve and add the change of each cycle, so the value does not "
         "jump."),
     {}},
    {CurveExtrapolateAfterOscillateCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateAfterOscillate", "Oscillate"),
     Loc("ToolElements.CurveCommands.ExtrapolateAfterOscillateToolTip",
         "Post-Infinity: play the curve back and forth."),
     {}},
    {CurveExtrapolateAfterLinearCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateAfterLinear", "Linear"),
     Loc("ToolElements.CurveCommands.ExtrapolateAfterLinearToolTip",
         "Post-Infinity: continue in a straight line."),
     {}},
    {CurveExtrapolateAfterConstantCommand,
     Loc("ToolElements.CurveCommands.ExtrapolateAfterConstant", "Constant"),
     Loc("ToolElements.CurveCommands.ExtrapolateAfterConstantToolTip",
         "Post-Infinity: keep the value of the end key."),
     {}},
    {CurveTangentsAllCommand,
     Loc("ToolElements.CurveCommands.TangentsAll", "All Tangents"),
     Loc("ToolElements.CurveCommands.TangentsAllToolTip", "Show the tangent handles of every key."),
     {}},
    {CurveTangentsUserCommand,
     Loc("ToolElements.CurveCommands.TangentsUser", "User Tangents"),
     Loc("ToolElements.CurveCommands.TangentsUserToolTip",
         "Show the tangent handles of keys whose tangents you set."),
     {}},
    {CurveTangentsSelectedCommand,
     Loc("ToolElements.CurveCommands.TangentsSelected", "Selected Keys"),
     Loc("ToolElements.CurveCommands.TangentsSelectedToolTip",
         "Show the tangent handles of the selected keys."),
     {}},
    {CurveTangentsNoneCommand,
     Loc("ToolElements.CurveCommands.TangentsNone", "No Tangents"),
     Loc("ToolElements.CurveCommands.TangentsNoneToolTip", "Hide all tangent handles."),
     {}},
    {CurveViewAbsoluteCommand,
     Loc("ToolElements.CurveCommands.ViewAbsolute", "Absolute View"),
     Loc("ToolElements.CurveCommands.ViewAbsoluteToolTip",
         "Show all curves on the same value axis."),
     {}},
    {CurveViewNormalizedCommand,
     Loc("ToolElements.CurveCommands.ViewNormalized", "Normalized View"),
     Loc("ToolElements.CurveCommands.ViewNormalizedToolTip",
         "Scale each curve to its own value range."),
     {}},
    {CurveViewStackedCommand,
     Loc("ToolElements.CurveCommands.ViewStacked", "Stacked View"),
     Loc("ToolElements.CurveCommands.ViewStackedToolTip", "Show each curve in its own lane."),
     {}},
};

void Report(const Result<void>& result) noexcept {
    if (!result) {
        Log::Warning(LogCurveCommands, "A curve command failed: {Error}",
                     ErrorCodeName(result.Error()));
    }
}

template <typename Execute>
Result<void> MapButton(CommandList& list, Guid id, Execute&& execute,
                       Delegate<bool()>&& canExecute = {}, bool repeat = false) noexcept {
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda(Forward<Execute>(execute)),
                         .canExecute = Move(canExecute),
                         .repeat = repeat});
}

template <typename Execute, typename Checked>
Result<void> MapChoice(CommandList& list, Guid id, Execute&& execute, Checked&& checked,
                       Delegate<bool()>&& canExecute = {}) noexcept {
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda(Forward<Execute>(execute)),
                         .canExecute = Move(canExecute),
                         .isChecked = Delegate<bool()>::CreateLambda(Forward<Checked>(checked))});
}

Result<void> MapViewCommands(CommandList& list, CurveView* view) noexcept {
    struct Tangents {
        Guid id;
        CurveTangentVisibility visibility;
    };
    struct Mode {
        Guid id;
        CurveViewMode mode;
    };
    constexpr Tangents tangents[] = {
        {CurveTangentsAllCommand, CurveTangentVisibility::All},
        {CurveTangentsUserCommand, CurveTangentVisibility::User},
        {CurveTangentsSelectedCommand, CurveTangentVisibility::Selected},
        {CurveTangentsNoneCommand, CurveTangentVisibility::None},
    };
    constexpr Mode modes[] = {
        {CurveViewAbsoluteCommand, CurveViewMode::Absolute},
        {CurveViewNormalizedCommand, CurveViewMode::Normalized},
        {CurveViewStackedCommand, CurveViewMode::Stacked},
    };
    auto mapped = MapButton(list, CurveFitCommand, [view]() noexcept { view->FitSelection(); });
    if (mapped) {
        mapped = MapButton(list, CurveFitTimeCommand, [view]() noexcept { view->FitTime(); });
    }

    if (mapped) {
        mapped = MapButton(list, CurveFitValueCommand, [view]() noexcept { view->FitValue(); });
    }

    for (const Tangents& entry : tangents) {
        const CurveTangentVisibility visibility = entry.visibility;
        if (mapped) {
            mapped = MapChoice(
                list, entry.id,
                [view, visibility]() noexcept { view->SetTangentVisibility(visibility); },
                [view, visibility]() noexcept { return view->TangentVisibility() == visibility; });
        }
    }

    for (const Mode& entry : modes) {
        const CurveViewMode mode = entry.mode;
        if (mapped) {
            mapped = MapChoice(
                list, entry.id, [view, mode]() noexcept { view->SetMode(mode); },
                [view, mode]() noexcept { return view->Mode() == mode; });
        }
    }

    return mapped;
}

Result<void> MapKeyCommands(CommandList& list, CurveView* view) noexcept {
    const auto canEdit = [view]() noexcept {
        return Delegate<bool()>::CreateLambda(
            [view]() noexcept { return view->SelectionInfo().editable; });
    };
    auto mapped =
        MapButton(list, CurveSelectAllCommand, [view]() noexcept { Report(view->SelectAll()); });
    if (mapped) {
        mapped = MapButton(
            list, CurveDeselectAllCommand, [view]() noexcept { view->ClearSelection(); },
            Delegate<bool()>::CreateLambda(
                [view]() noexcept { return !view->Selection().IsEmpty(); }));
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveDeleteKeysCommand, [view]() noexcept { Report(view->DeleteSelected()); },
            canEdit());
    }

    if (mapped) {
        mapped = MapButton(list, CurveAddKeysCommand,
                           [view]() noexcept { Report(view->AddKeysAtCurrentTime()); });
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveNudgeLeftCommand, [view]() noexcept { Report(view->NudgeSelected(-1)); },
            canEdit(), true);
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveNudgeRightCommand, [view]() noexcept { Report(view->NudgeSelected(1)); },
            canEdit(), true);
    }

    return mapped;
}

Result<void> MapShapeCommands(CommandList& list, CurveView* view) noexcept {
    struct Interp {
        Guid id;
        CurveInterp interp;
        CurveTangentMode mode;
    };
    constexpr Interp interps[] = {
        {CurveInterpAutoCommand, CurveInterp::Cubic, CurveTangentMode::Auto},
        {CurveInterpUserCommand, CurveInterp::Cubic, CurveTangentMode::User},
        {CurveInterpBreakCommand, CurveInterp::Cubic, CurveTangentMode::Break},
        {CurveInterpLinearCommand, CurveInterp::Linear, CurveTangentMode::Auto},
        {CurveInterpConstantCommand, CurveInterp::Constant, CurveTangentMode::Auto},
    };
    Result<void> mapped = Result<void>::Success();
    for (const Interp& entry : interps) {
        const CurveInterp interp = entry.interp;
        const CurveTangentMode mode = entry.mode;
        if (mapped) {
            mapped = MapChoice(
                list, entry.id,
                [view, interp, mode]() noexcept { Report(view->SetSelectedInterp(interp, mode)); },
                [view, interp, mode]() noexcept {
                    const CurveSelectionInfo& info = view->SelectionInfo();
                    return info.interp && *info.interp == interp &&
                           (interp != CurveInterp::Cubic ||
                            (info.tangentMode && *info.tangentMode == mode));
                },
                Delegate<bool()>::CreateLambda(
                    [view]() noexcept { return view->SelectionInfo().editable; }));
        }
    }

    const auto hasTangents = [view]() noexcept {
        return Delegate<bool()>::CreateLambda(
            [view]() noexcept { return view->SelectionInfo().hasTangents; });
    };
    if (mapped) {
        mapped = MapChoice(
            list, CurveWeightedCommand,
            [view]() noexcept { Report(view->ToggleSelectedWeights()); },
            [view]() noexcept { return view->SelectionInfo().weighted; }, hasTangents());
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveFlattenCommand, [view]() noexcept { Report(view->FlattenSelected()); },
            hasTangents());
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveStraightenCommand, [view]() noexcept { Report(view->StraightenSelected()); },
            hasTangents());
    }

    return mapped;
}

Result<void> MapExtrapolationCommands(CommandList& list, CurveView* view) noexcept {
    struct Extrapolation {
        Guid id;
        CurveSide side;
        CurveExtrapolation value;
    };
    constexpr Extrapolation entries[] = {
        {CurveExtrapolateBeforeCycleCommand, CurveSide::Before, CurveExtrapolation::Cycle},
        {CurveExtrapolateBeforeCycleWithOffsetCommand, CurveSide::Before,
         CurveExtrapolation::CycleWithOffset},
        {CurveExtrapolateBeforeOscillateCommand, CurveSide::Before, CurveExtrapolation::Oscillate},
        {CurveExtrapolateBeforeLinearCommand, CurveSide::Before, CurveExtrapolation::Linear},
        {CurveExtrapolateBeforeConstantCommand, CurveSide::Before, CurveExtrapolation::Constant},
        {CurveExtrapolateAfterCycleCommand, CurveSide::After, CurveExtrapolation::Cycle},
        {CurveExtrapolateAfterCycleWithOffsetCommand, CurveSide::After,
         CurveExtrapolation::CycleWithOffset},
        {CurveExtrapolateAfterOscillateCommand, CurveSide::After, CurveExtrapolation::Oscillate},
        {CurveExtrapolateAfterLinearCommand, CurveSide::After, CurveExtrapolation::Linear},
        {CurveExtrapolateAfterConstantCommand, CurveSide::After, CurveExtrapolation::Constant},
    };
    Result<void> mapped = Result<void>::Success();
    for (const Extrapolation& entry : entries) {
        const CurveSide side = entry.side;
        const CurveExtrapolation value = entry.value;
        if (mapped) {
            mapped = MapChoice(
                list, entry.id,
                [view, side, value]() noexcept { Report(view->SetExtrapolation(side, value)); },
                [view, side, value]() noexcept { return view->IsExtrapolation(side, value); },
                Delegate<bool()>::CreateLambda(
                    [view]() noexcept { return view->CanSetExtrapolation(); }));
        }
    }

    return mapped;
}

} // namespace

Result<void> DefineCurveViewCommands(CommandSet& set) noexcept {
    for (const CurveCommandRow& row : CurveCommandRows) {
        if (auto added = set.Add(row.id, row.label, row.description,
                                 {.primary = row.chord, .secondary = {}}, CurveCommandCategory);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MapCurveViewCommands(CommandList& list, CurveView& view) noexcept {
    auto mapped = MapViewCommands(list, &view);
    if (mapped) {
        mapped = MapKeyCommands(list, &view);
    }

    if (mapped) {
        mapped = MapShapeCommands(list, &view);
    }

    if (mapped) {
        mapped = MapExtrapolationCommands(list, &view);
    }

    if (!mapped) {
        UnmapCurveViewCommands(list);
    }

    return mapped;
}

void UnmapCurveViewCommands(CommandList& list) noexcept {
    for (const CurveCommandRow& row : CurveCommandRows) {
        (void)list.Unmap(row.id);
    }
}

} // namespace rocks::ui
