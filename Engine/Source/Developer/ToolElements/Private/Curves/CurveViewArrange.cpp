#include "BufferedCurve.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyChange.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveShapeRestore.h"
#include "CurveViewTrack.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TimeScale.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 선택을 넓히고, 스냅을 켜고 끄고, 곡선 전체를 정리하는 명령이다(Docs/Design/UiToolkit
// 53.12.11절 규칙 2–6·8 — UE FCurveEditor).

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveArrange{"ToolElements.Curves"};
// 프레임을 모르는 화면에서 시간 스냅을 켰을 때의 간격이다(UE InputSnapRate 10 fps).
constexpr double CurveDefaultTimeSnap = 0.1;

constexpr TextLiteral CurveSmartSnapText = Loc("ToolElements.CurveView.SmartSnap", "Smart Snap",
                                               {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveMatchTangentsText =
    Loc("ToolElements.CurveView.MatchTangents", "Match Tangents",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveFlipText = Loc("ToolElements.CurveView.FlipCurve", "Flip Curve",
                                          {.note = "Undo entry of the curve editor."});

CurveTangentWeight SwappedSides(CurveTangentWeight weight) noexcept {
    switch (weight) {
    case CurveTangentWeight::Arrive:
        return CurveTangentWeight::Leave;
    case CurveTangentWeight::Leave:
        return CurveTangentWeight::Arrive;
    case CurveTangentWeight::None:
    case CurveTangentWeight::Both:
        break;
    }

    return weight;
}

} // namespace

bool CurveView::HasSelectedKey(const Track& track) const noexcept {
    bool selected = false;
    selection_.ForEach(
        [&](const CurveKeyRef& ref) noexcept { selected = selected || ref.curve == track.id; });
    return selected;
}

bool CurveView::IsSelectionTarget(const Track& track) const noexcept {
    return selection_.IsEmpty() || HasSelectedKey(track);
}

bool CurveView::HasEditableCurve() const noexcept {
    for (const auto& track : tracks_) {
        if (!track->source->IsReadOnly()) {
            return true;
        }
    }

    return false;
}

void CurveView::SetTimeSnapEnabled(bool enabled) noexcept {
    if (enabled == IsTimeSnapEnabled()) {
        return;
    }

    if (!enabled) {
        snap_.time = 0;
        timeSnapOff_ = true;
        return;
    }

    const TimeFormat& format = timeScale_ ? timeScale_->Format() : timeFormat_;
    SetTimeSnap(timeSnapInterval_ > 0 ? timeSnapInterval_
                : format.rate         ? format.rate->AsInterval()
                                      : CurveDefaultTimeSnap);
}

bool CurveView::IsTimeSnapEnabled() const noexcept {
    return snap_.time > 0;
}

void CurveView::SetValueSnapEnabled(bool enabled) noexcept {
    snap_.value = enabled ? valueSnapInterval_ : 0;
    valueSnapToGrid_ = enabled && !(valueSnapInterval_ > 0);
}

bool CurveView::IsValueSnapEnabled() const noexcept {
    return snap_.value > 0 || valueSnapToGrid_;
}

void CurveView::SetAxisLock(CurveAxisLock lock) noexcept {
    axisLock_ = lock;
}

CurveAxisLock CurveView::AxisLock() const noexcept {
    return axisLock_;
}

Result<void> CurveView::SelectOnly(Span<const CurveKeyRef> refs) noexcept {
    selection_.Clear();
    Result<void> selected = Result<void>::Success();
    for (const CurveKeyRef& ref : refs) {
        if (selected) {
            selected = selection_.Add(ref);
        }
    }

    SelectionChanged();
    return selected;
}

Result<void> CurveView::InvertSelection() noexcept {
    if (selection_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<CurveKeyRef> refs(allocator_);
    for (const auto& track : tracks_) {
        if (!HasSelectedKey(*track)) {
            continue;
        }

        for (const CurveKeyView& key : track->keys) {
            if (selection_.ContainsKey(track->id, key.handle)) {
                continue;
            }

            if (auto added = refs.TryPushBack({track->id, key.handle}); !added) {
                return added;
            }
        }
    }

    return SelectOnly(refs.View());
}

Result<void> CurveView::SelectFromCurrentTime(CurveSide side) noexcept {
    Array<CurveKeyRef> refs(allocator_);
    for (const auto& track : tracks_) {
        for (const CurveKeyView& key : track->keys) {
            const bool inside = side == CurveSide::Before
                                    ? key.time <= currentTime_ + KeyOverlapTime
                                    : key.time >= currentTime_ - KeyOverlapTime;
            if (!inside) {
                continue;
            }

            if (auto added = refs.TryPushBack({track->id, key.handle}); !added) {
                return added;
            }
        }
    }

    return SelectOnly(refs.View());
}

Result<void> CurveView::ApplyKeyChanges(const Text& label,
                                        Span<const CurveKeyChange> changes) noexcept {
    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    BeginEdit(label);
    Result<void> done = Result<void>::Success();
    usize touched = 0;
    for (; done && touched < changes.Size(); ++touched) {
        const CurveKeyChange& change = changes[touched];
        if (!change.moves.IsEmpty()) {
            done = change.source->MoveKeys(change.moves.View(), EditChange::Final);
        }

        if (done && !change.shapes.IsEmpty()) {
            done = RestoreCurveShapes(allocator_, *change.source, change.shapes.View());
        }
    }

    if (!done) {
        Array<CurveKeyMove> back(allocator_);
        for (usize i = 0; i < touched; ++i) {
            const CurveKeyChange& change = changes[i];
            back.Clear();
            auto restored = back.TryReserve(change.before.Size());
            for (usize k = 0; restored && k < change.before.Size(); ++k) {
                const CurveKeyView& key = change.before[k];
                (void)back.TryPushBack({key.handle, key.time, key.value});
            }

            if (restored) {
                restored = change.source->MoveKeys(back.View(), EditChange::Final);
            }

            if (restored) {
                restored = RestoreCurveShapes(allocator_, *change.source, change.before.View());
            }

            if (!restored) {
                Log::Error(LogCurveArrange, "The changed curve keys could not be restored: {Error}",
                           ErrorCodeName(restored.Error()));
            }
        }

        EndEdit(false);
        SyncAll();
        return done;
    }

    for (const CurveKeyChange& change : changes) {
        if (done && !change.remove.IsEmpty()) {
            done = change.source->RemoveKeys(change.remove.View());
        }
    }

    EndEdit(true);
    SyncAll();
    return done;
}

double CurveView::FrameInterval() const noexcept {
    const TimeFormat& format = timeScale_ ? timeScale_->Format() : timeFormat_;
    return format.rate ? format.rate->AsInterval() : timeSnapInterval_;
}

bool CurveView::CanSnapSelectedToFrames() const noexcept {
    return FrameInterval() > 0 && SelectionInfo().editable;
}

Result<void> CurveView::SnapSelectedToFrames() noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    const double interval = FrameInterval();
    if (!(interval > 0)) {
        return Result<void>::Success();
    }

    Array<CurveKeyChange> changes(allocator_);
    Array<CurveKeyRef> kept(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly()) {
            continue;
        }

        CurveKeyChange change(allocator_, *track->source);
        Result<void> built = Result<void>::Success();
        // 키가 시간 순서라 프레임도 순서대로 나온다. 같은 프레임의 것 가운데 가장 가까운 키를 둔다.
        double frame = 0;
        bool any = false;
        for (const CurveKeyView& key : track->keys) {
            if (!built || !selection_.Contains({track->id, key.handle})) {
                continue;
            }

            const double at = math::Round(key.time / interval);
            if (any && at == frame) {
                CurveKeyView& nearest = change.before[change.before.Size() - 1];
                const bool closer =
                    math::Abs(key.time - at * interval) < math::Abs(nearest.time - at * interval);
                built = change.remove.TryPushBack(closer ? nearest.handle : key.handle);
                nearest = closer ? key : nearest;
                continue;
            }

            any = true;
            frame = at;
            built = change.before.TryPushBack(key);
        }

        bool moved = false;
        for (usize i = 0; built && i < change.before.Size(); ++i) {
            const CurveKeyView& key = change.before[i];
            double time = math::Round(key.time / interval) * interval;
            if (keyTimeLimit_ && keyTimeLimit_->Contains(key.time)) {
                time = keyTimeLimit_->Clamp(time);
            }

            moved = moved || math::Abs(time - key.time) > KeyOverlapTime;
            built = change.moves.TryPushBack({key.handle, time, track->source->Evaluate(time)});
            if (built) {
                built = kept.TryPushBack({track->id, key.handle});
            }
        }

        // 옮긴 자리에 있던 고르지 않은 키는 겹치므로 지운다.
        for (const CurveKeyView& key : track->keys) {
            if (!built || selection_.Contains({track->id, key.handle})) {
                continue;
            }

            for (const CurveKeyMove& move : change.moves) {
                if (math::Abs(move.time - key.time) <= KeyOverlapTime) {
                    built = change.remove.TryPushBack(key.handle);
                    break;
                }
            }
        }

        if (built && (moved || !change.remove.IsEmpty())) {
            built = changes.TryPushBack(Move(change));
        }

        if (!built) {
            return built;
        }
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto snapped = ApplyKeyChanges(CurveSmartSnapText, changes.View());
    return snapped ? SelectOnly(kept.View()) : Move(snapped);
}

Result<void> CurveView::MatchEndTangents(CurveSide from) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    Array<CurveKeyChange> changes(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly() || track->keys.Size() < 2) {
            continue;
        }

        const CurveKeyView& first = track->keys[0];
        const CurveKeyView& last = track->keys[track->keys.Size() - 1];
        const CurveKeyView& model = from == CurveSide::Before ? first : last;
        CurveKeyView target = from == CurveSide::Before ? last : first;
        if (target.shape == model.shape) {
            continue;
        }

        CurveKeyChange change(allocator_, *track->source);
        auto built = change.before.TryPushBack(target);
        target.shape = model.shape;
        if (built) {
            built = change.shapes.TryPushBack(target);
        }

        if (built) {
            built = changes.TryPushBack(Move(change));
        }

        if (!built) {
            return built;
        }
    }

    return ApplyKeyChanges(CurveMatchTangentsText, changes.View());
}

Result<void> CurveView::FlipCurves(CurveFlipDirection direction) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    const bool horizontal = direction == CurveFlipDirection::Horizontal;
    Array<CurveKeyChange> changes(allocator_);
    for (const auto& track : tracks_) {
        const Array<CurveKeyView>& keys = track->keys;
        if (track->source->IsReadOnly() || keys.IsEmpty()) {
            continue;
        }

        const Interval<double> range =
            horizontal ? Interval<double>(keys[0].time, keys[keys.Size() - 1].time)
                       : track->source->ValueRange().ValueOr(
                             Interval<double>(keys[0].value, keys[0].value));
        if (!(range.Size() > 0)) {
            continue;
        }

        CurveKeyChange change(allocator_, *track->source);
        auto built = change.before.TryAppend(keys.View());
        if (built) {
            built = change.shapes.TryReserve(keys.Size());
        }

        if (built) {
            built = change.moves.TryReserve(keys.Size());
        }

        for (usize i = 0; built && i < keys.Size(); ++i) {
            const CurveKeyView& key = keys[i];
            CurveKeyView flipped = key;
            CurveKeyShape& shape = flipped.shape;
            if (horizontal) {
                flipped.time = range.max - key.time + range.min;
                shape.arriveTangent = -key.shape.leaveTangent;
                shape.leaveTangent = -key.shape.arriveTangent;
                shape.arriveWeight = key.shape.leaveWeight;
                shape.leaveWeight = key.shape.arriveWeight;
                shape.tangentWeight = SwappedSides(key.shape.tangentWeight);
                // 구간의 보간은 그 앞 키가 정한다. 뒤집으면 뒤 키가 앞이 된다.
                shape.interp = i > 0 ? keys[i - 1].shape.interp : key.shape.interp;
            } else {
                flipped.value = range.max - key.value + range.min;
                shape.arriveTangent = -key.shape.arriveTangent;
                shape.leaveTangent = -key.shape.leaveTangent;
            }

            (void)change.shapes.TryPushBack(flipped);
            (void)change.moves.TryPushBack({key.handle, flipped.time, flipped.value});
        }

        if (built) {
            built = changes.TryPushBack(Move(change));
        }

        if (!built) {
            return built;
        }
    }

    return ApplyKeyChanges(CurveFlipText, changes.View());
}

} // namespace rocks::ui
