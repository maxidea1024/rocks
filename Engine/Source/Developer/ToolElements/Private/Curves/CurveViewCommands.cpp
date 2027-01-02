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
     Loc("ToolElements.CurveCommands.NudgeLeft", "Translate Selected Keys Left"),
     Loc("ToolElements.CurveCommands.NudgeLeftToolTip",
         "Move the selected keys one time step to the left."),
     {.key = input::Key::Left, .control = true}},
    {CurveNudgeRightCommand,
     Loc("ToolElements.CurveCommands.NudgeRight", "Translate Selected Keys Right"),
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
     Loc("ToolElements.CurveCommands.ExtrapolateBeforeOscillate", "Oscillate (Ping Pong)"),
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
     Loc("ToolElements.CurveCommands.ExtrapolateAfterOscillate", "Oscillate (Ping Pong)"),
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
     Loc("ToolElements.CurveCommands.ViewAbsolute", "Absolute View Mode"),
     Loc("ToolElements.CurveCommands.ViewAbsoluteToolTip",
         "Show all curves on the same value axis."),
     {}},
    {CurveViewNormalizedCommand,
     Loc("ToolElements.CurveCommands.ViewNormalized", "Normalized View Mode"),
     Loc("ToolElements.CurveCommands.ViewNormalizedToolTip",
         "Scale each curve to its own value range."),
     {}},
    {CurveViewStackedCommand,
     Loc("ToolElements.CurveCommands.ViewStacked", "Stacked View Mode"),
     Loc("ToolElements.CurveCommands.ViewStackedToolTip", "Show each curve in its own lane."),
     {}},
    {CurveCutCommand,
     CommonText::Cut,
     Loc("ToolElements.CurveCommands.CutToolTip",
         "Copy the selected keys to the clipboard and delete them."),
     {.key = input::Key::X, .control = true}},
    {CurveCopyCommand,
     CommonText::Copy,
     Loc("ToolElements.CurveCommands.CopyToolTip",
         "Copy the selected keys, or all curves when no key is selected."),
     {.key = input::Key::C, .control = true}},
    {CurvePasteCommand,
     CommonText::Paste,
     Loc("ToolElements.CurveCommands.PasteToolTip",
         "Paste the keys from the clipboard and replace the keys between the first and last pasted "
         "key."),
     {.key = input::Key::V, .control = true}},
    {CurvePasteMergeCommand,
     Loc("ToolElements.CurveCommands.PasteMerge", "Paste & Merge"),
     Loc("ToolElements.CurveCommands.PasteMergeToolTip",
         "Paste the keys from the clipboard and keep the keys between them."),
     {.key = input::Key::V, .shift = true, .control = true}},
    {CurvePasteRelativeCommand,
     Loc("ToolElements.CurveCommands.PasteRelative", "Paste Relative"),
     Loc("ToolElements.CurveCommands.PasteRelativeToolTip",
         "Paste the keys from the clipboard and align them to the nearest key to the left of the "
         "current time."),
     {.key = input::Key::V, .alt = true}},
    {CurveInvertSelectionCommand,
     Loc("ToolElements.CurveCommands.InvertSelection", "Invert Selection"),
     Loc("ToolElements.CurveCommands.InvertSelectionToolTip",
         "Invert the selection of keys on curves with selected keys."),
     {.key = input::Key::I, .control = true}},
    {CurveSelectForwardCommand,
     Loc("ToolElements.CurveCommands.SelectForward", "Select All Keys Forward"),
     Loc("ToolElements.CurveCommands.SelectForwardToolTip",
         "Select all keys forward from the current time."),
     {.key = input::Key::RightBracket, .control = true}},
    {CurveSelectBackwardCommand,
     Loc("ToolElements.CurveCommands.SelectBackward", "Select All Keys Backward"),
     Loc("ToolElements.CurveCommands.SelectBackwardToolTip",
         "Select all keys backward from the current time."),
     {.key = input::Key::LeftBracket, .control = true}},
    {CurveToggleTimeSnapCommand,
     Loc("ToolElements.CurveCommands.ToggleTimeSnap", "Input Snapping"),
     Loc("ToolElements.CurveCommands.ToggleTimeSnapToolTip", "Toggle Time Snapping"),
     {}},
    {CurveToggleValueSnapCommand,
     Loc("ToolElements.CurveCommands.ToggleValueSnap", "Output Snapping"),
     Loc("ToolElements.CurveCommands.ToggleValueSnapToolTip", "Toggle Value Snapping"),
     {}},
    {CurveSmartSnapCommand,
     Loc("ToolElements.CurveCommands.SmartSnap", "Smart Snap"),
     Loc("ToolElements.CurveCommands.SmartSnapToolTip",
         "Snap the selected keys to the closest whole frame. Each key is placed where the curve "
         "crosses that frame."),
     {.key = input::Key::H, .control = true}},
    {CurveMatchLastToFirstCommand,
     Loc("ToolElements.CurveCommands.MatchLastToFirst", "Match Last Tangent To First"),
     Loc("ToolElements.CurveCommands.MatchLastToFirstToolTip",
         "Match the tangents of the last key to those of the first key."),
     {}},
    {CurveMatchFirstToLastCommand,
     Loc("ToolElements.CurveCommands.MatchFirstToLast", "Match First Tangent To Last"),
     Loc("ToolElements.CurveCommands.MatchFirstToLastToolTip",
         "Match the tangents of the first key to those of the last key."),
     {}},
    {CurveFlipHorizontalCommand,
     Loc("ToolElements.CurveCommands.FlipHorizontal", "Flip Curve Horizontal"),
     Loc("ToolElements.CurveCommands.FlipHorizontalToolTip",
         "Flip every curve horizontally within its keys."),
     {}},
    {CurveFlipVerticalCommand,
     Loc("ToolElements.CurveCommands.FlipVertical", "Flip Curve Vertical"),
     Loc("ToolElements.CurveCommands.FlipVerticalToolTip",
         "Flip every curve vertically within its values."),
     {}},
    {CurveBufferCommand,
     Loc("ToolElements.CurveCommands.Buffer", "Buffer Curves"),
     Loc("ToolElements.CurveCommands.BufferToolTip",
         "Store a copy of the selected curves which can be applied back onto themselves."),
     {}},
    {CurveSwapBufferedCommand,
     Loc("ToolElements.CurveCommands.SwapBuffered", "Swap Buffered Curves"),
     Loc("ToolElements.CurveCommands.SwapBufferedToolTip",
         "Apply the buffered curves to the curves they were stored from and store the current "
         "curves in the buffer."),
     {}},
    {CurveApplyBufferedCommand,
     Loc("ToolElements.CurveCommands.ApplyBuffered", "Apply Buffered Curves"),
     Loc("ToolElements.CurveCommands.ApplyBufferedToolTip",
         "Apply the buffered curves to the curves they were stored from."),
     {}},
    {CurveShowBufferedCommand,
     Loc("ToolElements.CurveCommands.ShowBuffered", "Buffered Curves"),
     Loc("ToolElements.CurveCommands.ShowBufferedToolTip",
         "Show buffered curves for the selected curves."),
     {}},
    {CurveAxisBothCommand,
     Loc("ToolElements.CurveCommands.AxisBoth", "Both"),
     Loc("ToolElements.CurveCommands.AxisBothToolTip", "Move keys in both the X and Y directions."),
     {}},
    {CurveAxisTimeCommand,
     Loc("ToolElements.CurveCommands.AxisTime", "X Only"),
     Loc("ToolElements.CurveCommands.AxisTimeToolTip", "Move keys only in the X direction."),
     {}},
    {CurveAxisValueCommand,
     Loc("ToolElements.CurveCommands.AxisValue", "Y Only"),
     Loc("ToolElements.CurveCommands.AxisValueToolTip", "Move keys only in the Y direction."),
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

Result<void> MapClipboardCommands(CommandList& list, CurveView* view) noexcept {
    struct Paste {
        Guid id;
        CurvePasteMode mode;
    };
    constexpr Paste pastes[] = {
        {CurvePasteCommand, CurvePasteMode::Overwrite},
        {CurvePasteMergeCommand, CurvePasteMode::Merge},
        {CurvePasteRelativeCommand, CurvePasteMode::Relative},
    };
    auto mapped = MapButton(
        list, CurveCutCommand, [view]() noexcept { Report(view->CutSelected()); },
        Delegate<bool()>::CreateLambda(
            [view]() noexcept { return view->CanCopy() && view->SelectionInfo().editable; }));
    if (mapped) {
        mapped = MapButton(
            list, CurveCopyCommand, [view]() noexcept { Report(view->CopySelected()); },
            Delegate<bool()>::CreateLambda([view]() noexcept { return view->CanCopy(); }));
    }

    for (const Paste& entry : pastes) {
        const CurvePasteMode mode = entry.mode;
        if (mapped) {
            mapped = MapButton(
                list, entry.id, [view, mode]() noexcept { Report(view->Paste(mode)); },
                Delegate<bool()>::CreateLambda([view]() noexcept { return view->CanPaste(); }));
        }
    }

    const auto hasTarget = [view]() noexcept { return view->TargetCurveCount() > 0; };
    const auto canApply = [view]() noexcept {
        return view->BufferedCurveCount() > 0 && view->HasEditableCurve();
    };
    if (mapped) {
        mapped = MapButton(
            list, CurveBufferCommand, [view]() noexcept { Report(view->BufferCurves()); },
            Delegate<bool()>::CreateLambda(hasTarget));
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveSwapBufferedCommand,
            [view]() noexcept { Report(view->ApplyBufferedCurves(true)); },
            Delegate<bool()>::CreateLambda(canApply));
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveApplyBufferedCommand,
            [view]() noexcept { Report(view->ApplyBufferedCurves()); },
            Delegate<bool()>::CreateLambda(canApply));
    }

    if (mapped) {
        mapped = MapChoice(
            list, CurveShowBufferedCommand,
            [view]() noexcept {
                view->SetBufferedCurvesVisible(!view->AreBufferedCurvesVisible());
            },
            [view]() noexcept { return view->AreBufferedCurvesVisible(); });
    }

    return mapped;
}

Result<void> MapArrangeCommands(CommandList& list, CurveView* view) noexcept {
    struct Axis {
        Guid id;
        CurveAxisLock lock;
    };
    constexpr Axis axes[] = {
        {CurveAxisBothCommand, CurveAxisLock::None},
        {CurveAxisTimeCommand, CurveAxisLock::Time},
        {CurveAxisValueCommand, CurveAxisLock::Value},
    };
    const auto canEdit = [view]() noexcept {
        return Delegate<bool()>::CreateLambda(
            [view]() noexcept { return view->HasEditableCurve(); });
    };
    auto mapped = MapButton(
        list, CurveInvertSelectionCommand, [view]() noexcept { Report(view->InvertSelection()); },
        Delegate<bool()>::CreateLambda([view]() noexcept { return !view->Selection().IsEmpty(); }));
    if (mapped) {
        mapped = MapButton(list, CurveSelectForwardCommand, [view]() noexcept {
            Report(view->SelectFromCurrentTime(CurveSide::After));
        });
    }

    if (mapped) {
        mapped = MapButton(list, CurveSelectBackwardCommand, [view]() noexcept {
            Report(view->SelectFromCurrentTime(CurveSide::Before));
        });
    }

    if (mapped) {
        mapped = MapChoice(
            list, CurveToggleTimeSnapCommand,
            [view]() noexcept { view->SetTimeSnapEnabled(!view->IsTimeSnapEnabled()); },
            [view]() noexcept { return view->IsTimeSnapEnabled(); });
    }

    if (mapped) {
        mapped = MapChoice(
            list, CurveToggleValueSnapCommand,
            [view]() noexcept { view->SetValueSnapEnabled(!view->IsValueSnapEnabled()); },
            [view]() noexcept { return view->IsValueSnapEnabled(); });
    }

    for (const Axis& entry : axes) {
        const CurveAxisLock lock = entry.lock;
        if (mapped) {
            mapped = MapChoice(
                list, entry.id, [view, lock]() noexcept { view->SetAxisLock(lock); },
                [view, lock]() noexcept { return view->AxisLock() == lock; });
        }
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveSmartSnapCommand,
            [view]() noexcept { Report(view->SnapSelectedToFrames()); },
            Delegate<bool()>::CreateLambda(
                [view]() noexcept { return view->CanSnapSelectedToFrames(); }));
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveMatchLastToFirstCommand,
            [view]() noexcept { Report(view->MatchEndTangents(CurveSide::Before)); }, canEdit());
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveMatchFirstToLastCommand,
            [view]() noexcept { Report(view->MatchEndTangents(CurveSide::After)); }, canEdit());
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveFlipHorizontalCommand,
            [view]() noexcept { Report(view->FlipCurves(CurveFlipDirection::Horizontal)); },
            canEdit());
    }

    if (mapped) {
        mapped = MapButton(
            list, CurveFlipVerticalCommand,
            [view]() noexcept { Report(view->FlipCurves(CurveFlipDirection::Vertical)); },
            canEdit());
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
        mapped = MapClipboardCommands(list, &view);
    }

    if (mapped) {
        mapped = MapArrangeCommands(list, &view);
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
