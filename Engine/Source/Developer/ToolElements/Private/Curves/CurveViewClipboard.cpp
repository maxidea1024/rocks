#include "BufferedCurve.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyClipboard.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveKeyReplacement.h"
#include "CurveViewTrack.h"
#include "TangentCurveKeyView.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <ToolElements/Curves/FixedCurveSource.h>
#include <ToolElements/Time/TimeScale.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 키를 클립보드로 옮기는 명령과 곡선 보관이다(Docs/Design/UiToolkit 53.12.11절 규칙 1·7 — UE
// FCurveEditor의 CopySelection·PasteKeys·AddBufferedCurves·ApplyBufferedCurves).

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveClipboard{"ToolElements.Curves"};
// 짝이 없다는 번호다.
constexpr usize NoCurvePair = IndexNone;

constexpr TextLiteral CurveCutKeysText =
    Loc("ToolElements.CurveView.CutKeys", "Cut Keys", {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurvePasteKeysText = Loc("ToolElements.CurveView.PasteKeys", "Paste Keys",
                                               {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveApplyBufferedText =
    Loc("ToolElements.CurveView.ApplyBufferedCurves", "Apply Buffered Curves",
        {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveSwapBufferedText =
    Loc("ToolElements.CurveView.SwapBufferedCurves", "Swap Buffered Curves",
        {.note = "Undo entry of the curve editor."});

// 이름이 같은 것끼리 차례로 짝짓는다. pairs[i]는 대상 i의 짝이고 없으면 NoCurvePair다. 지은 짝의
// 수를 돌려준다.
template <typename TargetName, typename SourceName>
Result<usize> PairCurveNames(Array<usize>& pairs, Array<bool>& taken, usize targets, usize sources,
                             TargetName&& targetName, SourceName&& sourceName) noexcept {
    pairs.Clear();
    taken.Clear();
    auto ready = pairs.TryReserve(targets);
    if (ready) {
        ready = taken.TryReserve(sources);
    }

    if (!ready) {
        return Result<usize>::Failure(ready.Error());
    }

    for (usize i = 0; i < sources; ++i) {
        (void)taken.TryPushBack(false);
    }

    usize count = 0;
    for (usize target = 0; target < targets; ++target) {
        usize found = NoCurvePair;
        for (usize i = 0; found == NoCurvePair && i < sources; ++i) {
            if (!taken[i] && sourceName(i) == targetName(target)) {
                found = i;
                taken[i] = true;
                ++count;
            }
        }

        (void)pairs.TryPushBack(found);
    }

    return Result<usize>::Success(count);
}

// 짝이 없는 대상에 남은 것을 순서대로 짝짓는다.
void PairCurvesInOrder(Array<usize>& pairs, const Array<bool>& taken) noexcept {
    usize next = 0;
    for (usize& pair : pairs) {
        while (next < taken.Size() && taken[next]) {
            ++next;
        }

        if (pair == NoCurvePair && next < taken.Size()) {
            pair = next++;
        }
    }
}

} // namespace

Result<void> CurveView::ReadCurveName(const Track& track, String& out) const noexcept {
    out.Clear();
    auto named = ResolveDisplayText(track.source->Name(), out);
    // 풀지 못한 이름은 원문 패턴으로 남는다.
    return !named && named.Error() == ErrorCode::OutOfMemory ? Move(named)
                                                             : Result<void>::Success();
}

bool CurveView::CanCopy() const noexcept {
    if (!platform_.writeClipboardText) {
        return false;
    }

    for (const auto& track : tracks_) {
        if (!track->keys.IsEmpty()) {
            return true;
        }
    }

    return false;
}

bool CurveView::CanPaste() const noexcept {
    return platform_.readClipboardText && HasEditableCurve();
}

Result<void> CurveView::CopySelected() noexcept {
    if (!platform_.writeClipboardText) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SyncAll();
    CurveKeyClipboard copied(allocator_);
    copied.absolute = selection_.IsEmpty();
    for (const auto& track : tracks_) {
        CurveKeyList curve(allocator_);
        for (const CurveKeyView& key : track->keys) {
            if (!copied.absolute && !selection_.ContainsKey(track->id, key.handle)) {
                continue;
            }

            if (auto added = curve.keys.TryPushBack(key); !added) {
                return added;
            }
        }

        if (curve.keys.IsEmpty()) {
            continue;
        }

        auto added = ReadCurveName(*track, curve.name);
        if (added) {
            added = copied.curves.TryPushBack(Move(curve));
        }

        if (!added) {
            return added;
        }
    }

    if (copied.curves.IsEmpty()) {
        return Result<void>::Success();
    }

    StringBuilder<> text(allocator_);
    auto written = copied.Write(text);
    return written ? platform_.writeClipboardText(text.View()) : Move(written);
}

Result<void> CurveView::CutSelected() noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 고른 것이 없으면 곡선 전체를 담지 않는다. 지울 것이 없기 때문이다.
    if (selection_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto copied = CopySelected();
    return copied ? RemoveSelected(CurveCutKeysText) : Move(copied);
}

Result<void> CurveView::Paste(CurvePasteMode mode, CurveId curve) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!platform_.readClipboardText) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SyncAll();
    if (curve != CurveId::None) {
        const Track* track = FindTrack(curve);
        if (track == nullptr || track->source->IsReadOnly()) {
            return Result<void>::Failure(track ? ErrorCode::Unsupported : ErrorCode::NotFound);
        }
    }

    String text(allocator_);
    if (auto read = platform_.readClipboardText(text); !read) {
        return read;
    }

    CurveKeyClipboard copied(allocator_);
    if (auto found = copied.Read(text.View()); !found || !found.Value()) {
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    }

    // 첫 키를 현재 시간에 둔다.
    const Interval<double> range = *copied.TimeRange();
    double shift =
        !copied.absolute && (hasCurrentTime_ || timeScale_) ? currentTime_ - range.min : 0.0;
    if (keyTimeLimit_) {
        if (range.Size() > keyTimeLimit_->Size() + KeyOverlapTime) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        shift = math::Min(shift, keyTimeLimit_->max - range.max);
        shift = math::Max(shift, keyTimeLimit_->min - range.min);
    }

    Array<const Track*> targets(allocator_);
    Array<String> names(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly() ||
            (curve != CurveId::None ? track->id != curve : !IsSelectionTarget(*track))) {
            continue;
        }

        String name(allocator_);
        auto added = ReadCurveName(*track, name);
        if (added) {
            added = names.TryPushBack(Move(name));
        }

        if (added) {
            added = targets.TryPushBack(track.Get());
        }

        if (!added) {
            return added;
        }
    }

    // 하나를 복사했으면 모든 대상에 붙인다.
    Array<usize> pairs(allocator_);
    Array<bool> taken(allocator_);
    const bool single = copied.curves.Size() == 1;
    if (!single) {
        auto paired = PairCurveNames(
            pairs, taken, targets.Size(), copied.curves.Size(),
            [&names](usize i) noexcept { return names[i].View(); },
            [&copied](usize i) noexcept { return copied.curves[i].name.View(); });
        if (!paired) {
            return Result<void>::Failure(paired.Error());
        }

        PairCurvesInOrder(pairs, taken);
    }

    Array<CurveKeyReplacement> changes(allocator_);
    for (usize i = 0; i < targets.Size(); ++i) {
        const usize pair = single ? 0 : pairs[i];
        if (pair == NoCurvePair) {
            continue;
        }

        const Track& track = *targets[i];
        const Array<CurveKeyView>& keys = copied.curves[pair].keys;
        const double first = keys[0].time + shift;
        const double last = keys[keys.Size() - 1].time + shift;
        double lift = 0;
        if (mode == CurvePasteMode::Relative) {
            // 첫 키 자리나 그 앞의 가장 가까운 키다.
            const usize after = track.FirstKeyFrom(first + KeyOverlapTime);
            lift = (after > 0 ? track.keys[after - 1].value : track.source->Evaluate(first)) -
                   keys[0].value;
        }

        CurveKeyReplacement change(allocator_);
        change.curve = track.id;
        change.source = track.source;
        auto built = change.add.TryReserve(keys.Size());
        for (usize k = 0; built && k < keys.Size(); ++k) {
            CurveKeyView key = keys[k];
            key.time += shift;
            key.value += lift;
            (void)change.add.TryPushBack(key);
        }

        // 두 목록이 모두 시간 순서라 함께 나아간다.
        usize near = 0;
        for (const CurveKeyView& old : track.keys) {
            if (!built) {
                break;
            }

            while (near < change.add.Size() && change.add[near].time < old.time - KeyOverlapTime) {
                ++near;
            }

            const bool overlapped =
                near < change.add.Size() && change.add[near].time <= old.time + KeyOverlapTime;
            const bool covered =
                mode != CurvePasteMode::Merge && old.time >= first && old.time <= last;
            if (overlapped || covered) {
                built = change.remove.TryPushBack(old.handle);
            }
        }

        if (built) {
            built = changes.TryPushBack(Move(change));
        }

        if (!built) {
            return built;
        }
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto pasted = ReplaceKeys(CurvePasteKeysText, changes);
    Array<CurveKeyRef> selected(allocator_);
    for (const CurveKeyReplacement& change : changes) {
        for (const CurveKeyHandle key : change.added) {
            if (auto added = selected.TryPushBack({change.curve, key}); !added) {
                return added;
            }
        }
    }

    if (selected.IsEmpty()) {
        return pasted;
    }

    auto chosen = SelectOnly(selected.View());
    return pasted ? Move(chosen) : Move(pasted);
}

Result<void> CurveView::ReplaceKeys(const Text& label,
                                    Array<CurveKeyReplacement>& changes) noexcept {
    BeginEdit(label);
    Result<void> done = Result<void>::Success();
    usize count = 0;
    for (; done && count < changes.Size(); ++count) {
        done = changes[count].source->AddKeys(changes[count].add.View(), changes[count].added);
    }

    if (!done) {
        // 옛 키는 아직 그대로다.
        for (usize i = 0; i + 1 < count; ++i) {
            if (auto removed = changes[i].source->RemoveKeys(changes[i].added.View()); !removed) {
                Log::Error(LogCurveClipboard, "The added curve keys could not be removed: {Error}",
                           ErrorCodeName(removed.Error()));
            }

            changes[i].added.Clear();
        }

        EndEdit(false);
        SyncAll();
        return done;
    }

    for (usize i = 0; done && i < changes.Size(); ++i) {
        done = changes[i].source->RemoveKeys(changes[i].remove.View());
    }

    EndEdit(true);
    SyncAll();
    return done;
}

Result<UniquePtr<BufferedCurve>> CurveView::MakeBufferedCurve(const Track& track) const noexcept {
    using Made = Result<UniquePtr<BufferedCurve>>;
    auto made = UniquePtr<BufferedCurve>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    Array<TangentCurveKey> keys(allocator_);
    if (auto reserved = keys.TryReserve(track.keys.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    for (const CurveKeyView& key : track.keys) {
        TangentCurveKey stored;
        stored.time = static_cast<float>(key.time);
        stored.value = static_cast<float>(key.value);
        stored.interp = key.shape.interp;
        stored.tangentMode = key.shape.tangentMode;
        stored.tangentWeight = key.shape.tangentWeight;
        stored.arriveTangent = key.shape.arriveTangent;
        stored.leaveTangent = key.shape.leaveTangent;
        stored.arriveTangentWeight = key.shape.arriveWeight;
        stored.leaveTangentWeight = key.shape.leaveWeight;
        (void)keys.TryPushBack(stored);
    }

    BufferedCurve& out = *made.Value();
    out.curve.preExtrapolation = track.source->ExtrapolationBefore();
    out.curve.postExtrapolation = track.source->ExtrapolationAfter();
    auto filled = out.curve.TrySetKeys(keys.View());
    if (filled) {
        filled = ReadCurveName(track, out.name);
    }

    return filled ? Move(made) : Made::Failure(filled.Error());
}

Result<void> CurveView::BufferCurves() noexcept {
    SyncAll();
    Array<UniquePtr<BufferedCurve>> made(allocator_);
    for (const auto& track : tracks_) {
        if (!IsSelectionTarget(*track)) {
            continue;
        }

        auto curve = MakeBufferedCurve(*track);
        if (!curve) {
            return Result<void>::Failure(curve.Error());
        }

        if (auto added = made.TryPushBack(Move(curve.Value())); !added) {
            return added;
        }
    }

    // 이름이 같은 전의 보관만 버린다. 함께 보관하는 곡선끼리는 이름이 같아도 모두 남긴다.
    const usize fresh = made.Size();
    if (auto reserved = made.TryReserve(fresh + buffered_.Size()); !reserved) {
        return reserved;
    }

    for (UniquePtr<BufferedCurve>& old : buffered_) {
        bool replaced = false;
        for (usize i = 0; !replaced && i < fresh; ++i) {
            replaced = made[i]->name.View() == old->name.View();
        }

        if (!replaced) {
            (void)made.TryPushBack(Move(old));
        }
    }

    buffered_ = Move(made);
    bufferedDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> CurveView::ApplyBufferedCurves(bool swap) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (buffered_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SyncAll();
    Array<const Track*> targets(allocator_);
    // 바꾸기 전의 곡선이다. 이름으로 짝짓고, swap이면 대신 보관한다.
    Array<UniquePtr<BufferedCurve>> current(allocator_);
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly() || !IsSelectionTarget(*track)) {
            continue;
        }

        auto now = MakeBufferedCurve(*track);
        if (!now) {
            return Result<void>::Failure(now.Error());
        }

        auto added = current.TryPushBack(Move(now.Value()));
        if (added) {
            added = targets.TryPushBack(track.Get());
        }

        if (!added) {
            return added;
        }
    }

    Array<usize> pairs(allocator_);
    Array<bool> taken(allocator_);
    auto paired = PairCurveNames(
        pairs, taken, targets.Size(), buffered_.Size(),
        [&current](usize i) noexcept { return current[i]->name.View(); },
        [this](usize i) noexcept { return buffered_[i]->name.View(); });
    if (!paired) {
        return Result<void>::Failure(paired.Error());
    }

    if (paired.Value() == 0) {
        if (targets.Size() != buffered_.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        PairCurvesInOrder(pairs, taken);
    }

    Array<CurveKeyReplacement> changes(allocator_);
    for (usize i = 0; i < targets.Size(); ++i) {
        if (pairs[i] == NoCurvePair) {
            continue;
        }

        CurveKeyReplacement change(allocator_);
        change.curve = targets[i]->id;
        change.source = targets[i]->source;
        const Span<const TangentCurveKey> keys = buffered_[pairs[i]]->curve.Keys();
        auto built = change.add.TryReserve(keys.Size());
        if (built) {
            built = change.remove.TryReserve(targets[i]->keys.Size());
        }

        if (!built) {
            return built;
        }

        for (const TangentCurveKey& key : keys) {
            (void)change.add.TryPushBack(MakeCurveKeyView({}, key));
        }

        for (const CurveKeyView& key : targets[i]->keys) {
            (void)change.remove.TryPushBack(key.handle);
        }

        if (built = changes.TryPushBack(Move(change)); !built) {
            return built;
        }
    }

    auto applied = ReplaceKeys(swap ? CurveSwapBufferedText : CurveApplyBufferedText, changes);
    if (applied && swap) {
        for (usize i = 0; i < pairs.Size(); ++i) {
            if (pairs[i] != NoCurvePair) {
                buffered_[pairs[i]] = Move(current[i]);
            }
        }

        bufferedDirty_ = true;
        InvalidateArrangement();
        InvalidatePaint();
    }

    return applied;
}

usize CurveView::BufferedCurveCount() const noexcept {
    return buffered_.Size();
}

usize CurveView::TargetCurveCount() const noexcept {
    usize count = 0;
    for (const auto& track : tracks_) {
        count += IsSelectionTarget(*track) ? 1 : 0;
    }

    return count;
}

void CurveView::SetBufferedCurvesVisible(bool visible) noexcept {
    if (bufferedVisible_ != visible) {
        bufferedVisible_ = visible;
        InvalidatePaint();
    }
}

bool CurveView::AreBufferedCurvesVisible() const noexcept {
    return bufferedVisible_;
}

Result<void> CurveView::RebuildBuffered() noexcept {
    if (buffered_.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const auto& buffered : buffered_) {
        buffered->shownWith = CurveId::None;
        buffered->points.Clear();
    }

    String name(allocator_);
    Array<CurveKeyView> keys(allocator_);
    for (const auto& track : tracks_) {
        if (auto named = ReadCurveName(*track, name); !named) {
            return named;
        }

        for (const auto& entry : buffered_) {
            BufferedCurve& buffered = *entry;
            if (buffered.shownWith != CurveId::None || buffered.name.View() != name.View()) {
                continue;
            }

            buffered.shownWith = track->id;
            FixedCurveSource source(buffered.curve, Text(), track->source->Color());
            Interval<double> range = source.ValueRange().ValueOr(Interval<double>(0, 0));
            if (range.Size() <= CurveFlatRange) {
                const double middle = range.min + range.Size() * 0.5;
                range = {middle - 0.5, middle + 0.5};
            }

            auto sampled = source.ReadKeys(keys);
            if (sampled) {
                sampled = SampleCurve(source, keys.View(), MapSpace(range, LaneOf(*track)),
                                      buffered.points);
            }

            if (!sampled) {
                return sampled;
            }

            break;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
