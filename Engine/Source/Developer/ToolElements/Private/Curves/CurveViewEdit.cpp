#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveShapeRestore.h"
#include "CurveViewTrack.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 고른 키를 바꾸는 명령이다(Docs/Design/UiToolkit 53.12.4–53.12.5절). 명령 하나가 편집 묶음
// 하나이고, 여러 곡선 가운데 하나라도 실패하면 모두 되돌린다.

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveEdit{"ToolElements.Curves"};
// 시간 스냅이 없을 때 화살표 한 칸이 옮기는 보이는 폭의 비율이다.
constexpr double CurveNudgeFraction = 0.01;

constexpr TextLiteral CurveDeleteKeysText = Loc("ToolElements.CurveView.DeleteKeys", "Delete Keys",
                                                {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveNudgeKeysText = Loc("ToolElements.CurveView.NudgeKeys", "Nudge Keys",
                                               {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveAddKeysText =
    Loc("ToolElements.CurveView.AddKeys", "Add Keys", {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveSetTimeText = Loc("ToolElements.CurveView.SetKeyTime", "Set Key Time",
                                             {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveSetValueText = Loc("ToolElements.CurveView.SetKeyValue", "Set Key Value",
                                              {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveSetInterpText =
    Loc("ToolElements.CurveView.SetInterpolation", "Set Key Interpolation",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveToggleWeightsText =
    Loc("ToolElements.CurveView.ToggleWeights", "Toggle Weighted Tangents",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveFlattenText =
    Loc("ToolElements.CurveView.FlattenTangents", "Flatten Tangents",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveStraightenText =
    Loc("ToolElements.CurveView.StraightenTangents", "Straighten Tangents",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveExtrapolationText =
    Loc("ToolElements.CurveView.SetExtrapolation", "Set Curve Extrapolation",
        {.note = "Undo entry of the curve editor: how a curve continues outside its keys."});

} // namespace

void CurveView::BeginEdit(const Text& label) noexcept {
    editing_ = true;
    if (listener_ != nullptr) {
        listener_->BeginEdit(label);
    }
}

void CurveView::EndEdit(bool applied) noexcept {
    if (!editing_) {
        return;
    }

    editing_ = false;
    if (listener_ != nullptr) {
        listener_->EndEdit(applied);
    }
}

Result<void> CurveView::DeleteSelected() noexcept {
    return RemoveSelected(CurveDeleteKeysText);
}

Result<void> CurveView::RemoveSelected(const Text& label) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    struct Removal {
        CurveSource* source = nullptr;
        Array<CurveKeyHandle> keys;
    };
    Array<Removal> removals(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly()) {
            continue;
        }

        Removal removal{track->source, Array<CurveKeyHandle>(allocator_)};
        for (const CurveKeyView& key : track->keys) {
            if (!selection_.ContainsKey(track->id, key.handle)) {
                continue;
            }

            if (auto added = removal.keys.TryPushBack(key.handle); !added) {
                return added;
            }
        }

        if (removal.keys.IsEmpty()) {
            continue;
        }

        if (auto added = removals.TryPushBack(Move(removal)); !added) {
            return added;
        }
    }

    if (removals.IsEmpty()) {
        return Result<void>::Success();
    }

    BeginEdit(label);
    Result<void> removed = Result<void>::Success();
    usize applied = 0;
    for (; removed && applied < removals.Size(); ++applied) {
        removed = removals[applied].source->RemoveKeys(removals[applied].keys.View());
    }

    // 지운 키는 되살릴 수 없다. 하나라도 지웠으면 그 묶음을 기록에 남겨 되돌릴 수 있게 한다.
    EndEdit(removed || applied > 1);
    SyncAll();
    return removed;
}

template <typename MoveCurve>
Result<void> CurveView::MoveSelected(const Text& label, MoveCurve&& moveCurve) noexcept {
    BeginEdit(label);
    Result<void> moved = Result<void>::Success();
    for (usize i = 0; moved && i < drag_->CurveCount(); ++i) {
        moved = moveCurve(i);
    }

    if (moved) {
        // 시간 한계에 막혀 제자리면 바뀐 것 없는 되돌리기를 남기지 않는다.
        const bool changed = drag_->HasMoved();
        moved = drag_->RemoveOverlapped();
        EndEdit(changed);
    } else {
        if (auto restored = drag_->Cancel(); !restored) {
            Log::Error(LogCurveEdit, "The moved curve keys could not be restored: {Error}",
                       ErrorCodeName(restored.Error()));
        }

        EndEdit(false);
    }

    drag_->Clear();
    SyncAll();
    return moved;
}

Result<void> CurveView::NudgeSelected(int32 steps) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (steps == 0 || !BeginKeyDrag()) {
        return Result<void>::Success();
    }

    const double step = snap_.time > 0 ? snap_.time : space_.Time().Size() * CurveNudgeFraction;
    return MoveSelected(CurveNudgeKeysText, [this, step, steps](usize index) noexcept {
        return drag_->Move(index, step * steps, 0, snap_, EditChange::Final);
    });
}

Result<void> CurveView::SetSelectedTime(double time) noexcept {
    return SetSelectedPlace(time, {});
}

Result<void> CurveView::SetSelectedValue(double value) noexcept {
    return SetSelectedPlace({}, value);
}

Result<void> CurveView::SetSelectedPlace(Optional<double> time, Optional<double> value) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if ((time && !math::IsFinite(*time)) || (value && !math::IsFinite(*value))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SyncAll();
    const CurveSelectionInfo& info = SelectionInfo();
    if (time && !info.timeEditable) {
        return info.editable ? Result<void>::Failure(ErrorCode::Unsupported)
                             : Result<void>::Success();
    }

    // 이미 그 값이면 묶음을 열지 않는다.
    if ((time && info.time == time) || (value && info.value == value) || !BeginKeyDrag()) {
        return Result<void>::Success();
    }

    return MoveSelected(time ? CurveSetTimeText : CurveSetValueText,
                        [this, &time, &value](usize index) noexcept {
                            return drag_->MoveTo(index, time, value, EditChange::Final);
                        });
}

Result<void> CurveView::AddKeysAtCurrentTime() noexcept {
    return AddKeys(CurveId::None, currentTime_);
}

Result<void> CurveView::AddKey(CurveId curve, double time) noexcept {
    const Track* track = FindTrack(curve);
    if (track == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!math::IsFinite(time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return track->source->IsReadOnly() ? Result<void>::Failure(ErrorCode::Unsupported)
                                       : AddKeys(curve, time);
}

Result<void> CurveView::AddKeys(CurveId only, double at) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    struct Added {
        CurveSource* source = nullptr;
        CurveKeyRef ref;
    };
    Array<Added> added(allocator_);
    const double time = KeyTimeAt(at);
    Result<void> result = Result<void>::Success();
    for (const auto& track : tracks_) {
        if ((only != CurveId::None && track->id != only) || track->source->IsReadOnly() ||
            track->HasKeyAt(time)) {
            continue;
        }

        if (result = added.TryReserve(added.Size() + 1); !result) {
            break;
        }

        if (!editing_) {
            BeginEdit(CurveAddKeysText);
        }

        auto key = insertion_->Insert(*track->source, track->keys.View(), time,
                                      track->source->Evaluate(time), false);
        insertion_->Clear();
        if (!key) {
            result = Result<void>::Failure(key.Error());
            break;
        }

        (void)added.TryPushBack({track->source, {track->id, key.Value()}});
    }

    if (!result) {
        for (const Added& entry : added) {
            (void)entry.source->RemoveKeys({&entry.ref.key, 1});
        }

        EndEdit(false);
        SyncAll();
        return result;
    }

    EndEdit(true);
    SyncAll();
    if (added.IsEmpty()) {
        return result;
    }

    selection_.Clear();
    for (const Added& entry : added) {
        if (auto selected = selection_.Add(entry.ref); !selected) {
            result = Move(selected);
        }
    }

    SelectionChanged();
    return result;
}

const CurveSelectionInfo& CurveView::SelectionInfo() const noexcept {
    if (infoKnown_) {
        return info_;
    }

    infoKnown_ = true;
    info_ = {};
    bool weighted = true;
    bool sameInterp = true;
    bool sameMode = true;
    bool sameTime = true;
    bool sameValue = true;
    bool stackedTimes = false;
    for (const auto& track : tracks_) {
        const bool editable = !track->source->IsReadOnly();
        usize inCurve = 0;
        for (usize i = 0; !selection_.IsEmpty() && i < track->keys.Size(); ++i) {
            const CurveKeyView& key = track->keys[i];
            if (!selection_.ContainsKey(track->id, key.handle)) {
                continue;
            }

            if (info_.keyCount++ == 0) {
                info_.interp = key.shape.interp;
                info_.tangentMode = key.shape.tangentMode;
                info_.time = key.time;
                info_.value = key.value;
            }

            const bool cubic = key.shape.interp == CurveInterp::Cubic;
            sameInterp = sameInterp && key.shape.interp == *info_.interp;
            sameMode = sameMode && cubic && key.shape.tangentMode == *info_.tangentMode;
            sameTime = sameTime && key.time == *info_.time;
            sameValue = sameValue && key.value == *info_.value;
            if (!editable) {
                continue;
            }

            info_.editable = true;
            stackedTimes = stackedTimes || ++inCurve > 1;
            if (cubic) {
                info_.hasTangents = true;
                weighted = weighted && key.shape.tangentWeight != CurveTangentWeight::None;
            }
        }
    }

    info_.weighted = info_.hasTangents && weighted;
    info_.timeEditable = info_.editable && !stackedTimes;
    info_.interp = sameInterp ? info_.interp : Optional<CurveInterp>{};
    info_.tangentMode = sameMode ? info_.tangentMode : Optional<CurveTangentMode>{};
    info_.time = sameTime ? info_.time : Optional<double>{};
    info_.value = sameValue ? info_.value : Optional<double>{};
    return info_;
}

template <typename Make>
Result<void> CurveView::EditSelectedShapes(const Text& label, Make&& make) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    struct Change {
        explicit Change(Allocator& allocator) noexcept
            : before(allocator), first(allocator), second(allocator) {
        }

        CurveSource* source = nullptr;
        // 실패하면 돌아갈 모양이다.
        Array<CurveKeyView> before;
        Array<CurveKeyEdit> first;
        Array<CurveKeyEdit> second;
    };
    Array<Change> changes(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly()) {
            continue;
        }

        Change change(allocator_);
        change.source = track->source;
        for (const CurveKeyView& key : track->keys) {
            if (!selection_.ContainsKey(track->id, key.handle)) {
                continue;
            }

            CurveKeyEdit first{.handle = key.handle};
            CurveKeyEdit second{.handle = key.handle};
            if (!make(key.shape, first, second)) {
                continue;
            }

            auto added = change.before.TryPushBack(key);
            if (added) {
                added = change.first.TryPushBack(first);
            }

            if (added && second.tangentWeight) {
                added = change.second.TryPushBack(second);
            }

            if (!added) {
                return added;
            }
        }

        if (change.first.IsEmpty()) {
            continue;
        }

        if (auto added = changes.TryPushBack(Move(change)); !added) {
            return added;
        }
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    BeginEdit(label);
    Result<void> edited = Result<void>::Success();
    usize touched = 0;
    for (; edited && touched < changes.Size(); ++touched) {
        const Change& change = changes[touched];
        edited = change.source->EditKeys(change.first.View(), EditChange::Final);
        if (edited && !change.second.IsEmpty()) {
            edited = change.source->EditKeys(change.second.View(), EditChange::Final);
        }
    }

    for (usize i = 0; !edited && i < touched; ++i) {
        const Change& change = changes[i];
        if (auto restored = RestoreCurveShapes(allocator_, *change.source, change.before.View());
            !restored) {
            Log::Error(LogCurveEdit, "The curve key shapes could not be restored: {Error}",
                       ErrorCodeName(restored.Error()));
        }
    }

    EndEdit(static_cast<bool>(edited));
    SyncAll();
    return edited;
}

Result<void> CurveView::SetSelectedInterp(CurveInterp interp, CurveTangentMode mode) noexcept {
    return EditSelectedShapes(
        CurveSetInterpText,
        [interp, mode](const CurveKeyShape& shape, CurveKeyEdit& first, CurveKeyEdit&) noexcept {
            first.interp = interp;
            first.tangentMode = mode;
            return shape.interp != interp ||
                   (interp == CurveInterp::Cubic && shape.tangentMode != mode);
        });
}

Result<void> CurveView::ToggleSelectedWeights() noexcept {
    SyncAll();
    // 하나라도 가중치가 없으면 모두 켠다(UE).
    const CurveTangentWeight weight =
        SelectionInfo().weighted ? CurveTangentWeight::None : CurveTangentWeight::Both;
    return EditSelectedShapes(
        CurveToggleWeightsText,
        [weight](const CurveKeyShape& shape, CurveKeyEdit& first, CurveKeyEdit&) noexcept {
            first.tangentWeight = weight;
            return shape.interp == CurveInterp::Cubic && shape.tangentWeight != weight;
        });
}

Result<void> CurveView::FlattenSelected() noexcept {
    return EditSelectedShapes(CurveFlattenText, [](const CurveKeyShape& shape, CurveKeyEdit& first,
                                                   CurveKeyEdit& second) noexcept {
        first.arriveTangent = 0.0f;
        first.leaveTangent = 0.0f;
        if (shape.tangentWeight != CurveTangentWeight::None) {
            // 가중치를 껐다 켜 길이를 평평한 접선에 맞는 처음 값으로 되돌린다(UE).
            first.tangentWeight = CurveTangentWeight::None;
            second.tangentWeight = shape.tangentWeight;
        }

        return shape.interp == CurveInterp::Cubic;
    });
}

Result<void> CurveView::StraightenSelected() noexcept {
    return EditSelectedShapes(CurveStraightenText, [](const CurveKeyShape& shape,
                                                      CurveKeyEdit& first, CurveKeyEdit&) noexcept {
        const float middle = shape.arriveTangent * 0.5f + shape.leaveTangent * 0.5f;
        first.arriveTangent = middle;
        first.leaveTangent = middle;
        return shape.interp == CurveInterp::Cubic;
    });
}

bool CurveView::IsExtrapolationTarget(const Track& track, CurveId curve) const noexcept {
    if (curve != CurveId::None) {
        return track.id == curve;
    }

    if (selection_.IsEmpty()) {
        return tracks_.Size() == 1;
    }

    bool selected = false;
    selection_.ForEach(
        [&](const CurveKeyRef& ref) noexcept { selected = selected || ref.curve == track.id; });
    return selected;
}

bool CurveView::CanSetExtrapolation(CurveId curve) const noexcept {
    for (const auto& track : tracks_) {
        if (!track->source->IsReadOnly() && IsExtrapolationTarget(*track, curve)) {
            return true;
        }
    }

    return false;
}

bool CurveView::IsExtrapolation(CurveSide side, CurveExtrapolation value,
                                CurveId curve) const noexcept {
    bool any = false;
    for (const auto& track : tracks_) {
        if (!IsExtrapolationTarget(*track, curve)) {
            continue;
        }

        const CurveSource& source = *track->source;
        any = true;
        if ((side == CurveSide::Before ? source.ExtrapolationBefore()
                                       : source.ExtrapolationAfter()) != value) {
            return false;
        }
    }

    return any;
}

Result<void> CurveView::SetExtrapolation(CurveSide side, CurveExtrapolation value,
                                         CurveId curve) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (curve != CurveId::None && FindTrack(curve) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    struct Before {
        CurveSource* source = nullptr;
        CurveExtrapolation before = CurveExtrapolation::Constant;
        CurveExtrapolation after = CurveExtrapolation::Constant;
    };
    Array<Before> changes(allocator_);
    for (const auto& track : tracks_) {
        CurveSource& source = *track->source;
        const Before now{&source, source.ExtrapolationBefore(), source.ExtrapolationAfter()};
        if (source.IsReadOnly() || !IsExtrapolationTarget(*track, curve) ||
            (side == CurveSide::Before ? now.before : now.after) == value) {
            continue;
        }

        if (auto added = changes.TryPushBack(now); !added) {
            return added;
        }
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    BeginEdit(CurveExtrapolationText);
    Result<void> set = Result<void>::Success();
    usize touched = 0;
    for (; set && touched < changes.Size(); ++touched) {
        const Before& now = changes[touched];
        set = now.source->SetExtrapolation(side == CurveSide::Before ? value : now.before,
                                           side == CurveSide::After ? value : now.after);
    }

    for (usize i = 0; !set && i < touched; ++i) {
        if (auto restored =
                changes[i].source->SetExtrapolation(changes[i].before, changes[i].after);
            !restored) {
            Log::Error(LogCurveEdit, "The curve extrapolation could not be restored: {Error}",
                       ErrorCodeName(restored.Error()));
        }
    }

    EndEdit(static_cast<bool>(set));
    SyncAll();
    return set;
}

} // namespace rocks::ui
