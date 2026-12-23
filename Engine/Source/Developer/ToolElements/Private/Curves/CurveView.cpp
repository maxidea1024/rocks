#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Curves/CurveGridLines.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveView{"ToolElements.Curves"};
// 값 격자는 높이의 1/5마다(UE), 시간 격자는 글자가 겹치지 않는 간격이다.
constexpr double CurveValueGridDivisions = 5;
constexpr double CurveTimeGridSpacing = 100;
// 축 글자와 선·가장자리 사이다.
constexpr float CurveLabelGap = 3;
// 맞춤 여백은 높이의 절반을 넘지 않고, 이 길이보다 짧지 않다(UE).
constexpr double CurveFitMaximumPadding = 0.5;
constexpr double CurveFitMinimumPadding = 1.0e-5;
// 시간 스냅이 없을 때 화살표 한 칸이 옮기는 보이는 폭의 비율이다.
constexpr double CurveNudgeFraction = 0.01;

constexpr TextLiteral CurveDeleteKeysText = Loc("ToolElements.CurveView.DeleteKeys", "Delete Keys",
                                                {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveNudgeKeysText = Loc("ToolElements.CurveView.NudgeKeys", "Nudge Keys",
                                               {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveAddKeysText =
    Loc("ToolElements.CurveView.AddKeys", "Add Keys", {.note = "Undo entry of the curve editor."});
constexpr TextLiteral CurveSummaryText =
    Loc("ToolElements.CurveView.Summary",
        "{Curves, plural, one {# curve} other {# curves}}, "
        "{Keys, plural, one {# key selected} other {# keys selected}}",
        {.note = "Screen reader summary of a curve editor view."});

// 맞춤 범위에 여백을 더한다(UE AdjustHorizontalBounds). 길이가 0이면 배율을 두고 가운데로 옮긴다.
Interval<double> PaddedView(const Interval<double>& range, const Interval<double>& current,
                            double height) noexcept {
    if (range.max <= range.min) {
        const double half = current.Size() * 0.5;
        return {range.min - half, range.min + half};
    }

    const double fraction =
        height > 0 ? math::Min(CurveFitPadding / height, CurveFitMaximumPadding) : 0.0;
    const double padding = math::Max(range.Size() * fraction, CurveFitMinimumPadding);
    return {range.min - padding, range.max + padding};
}

void Include(Optional<Interval<double>>& range, double value) noexcept {
    range = range ? range->ExpandedToInclude(value) : Interval<double>(value, value);
}

} // namespace

CurveView::CurveView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), tracks_(allocator),
      selection_(allocator), valueLines_(allocator), timeLines_(allocator), valueLabels_(allocator),
      timeLabels_(allocator), scratch_(allocator) {
    SetClipToBounds(true);
}

CurveView::~CurveView() noexcept = default;

Result<void> CurveView::Initialize(const Args& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto drag = UniquePtr<CurveKeyDrag>::TryMake(allocator_, allocator_);
    auto handleDrag = UniquePtr<CurveHandleDrag>::TryMake(allocator_, allocator_);
    auto insertion = UniquePtr<CurveKeyInsertion>::TryMake(allocator_, allocator_);
    if (!drag || !handleDrag || !insertion) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto tip = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !tip) {
        return tip;
    }

    drag_ = Move(drag.Value());
    handleDrag_ = Move(handleDrag.Value());
    insertion_ = Move(insertion.Value());
    listener_ = args.listener;
    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    initialized_ = true;
    return Result<void>::Success();
}

Result<CurveId> CurveView::AddCurve(CurveSource& source) noexcept {
    if (!initialized_) {
        return Result<CurveId>::Failure(ErrorCode::NotReady);
    }

    for (const auto& track : tracks_) {
        if (track->source == &source) {
            return Result<CurveId>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<Track>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<CurveId>::Failure(made.Error());
    }

    Track& track = *made.Value();
    track.id = static_cast<CurveId>(nextCurve_);
    track.source = &source;
    if (auto read = ReadTrack(track); !read) {
        return Result<CurveId>::Failure(read.Error());
    }

    if (auto added = tracks_.TryPushBack(Move(made.Value())); !added) {
        return Result<CurveId>::Failure(added.Error());
    }

    ++nextCurve_;
    fitPending_ = fitPending_ || (tracks_.Size() == 1 && !viewSet_);
    InvalidateArrangement();
    InvalidatePaint();
    return Result<CurveId>::Success(tracks_[tracks_.Size() - 1]->id);
}

void CurveView::RemoveCurve(CurveId curve) noexcept {
    if (FindTrack(curve) == nullptr) {
        return;
    }

    // 끌기는 여러 곡선이 한 묶음이라 하나만 뗄 수 없다.
    CancelGesture();
    for (usize i = 0; i < tracks_.Size(); ++i) {
        if (tracks_[i]->id == curve) {
            (void)tracks_.TryRemoveAt(i);
            break;
        }
    }

    if (hovered_.curve == curve) {
        SetHovered({});
    }

    const usize selected = selection_.Size();
    selection_.RemoveCurve(curve);
    InvalidatePaint();
    if (selection_.Size() != selected) {
        SelectionChanged();
    }
}

usize CurveView::CurveCount() const noexcept {
    return tracks_.Size();
}

CurveSource* CurveView::FindCurve(CurveId curve) const noexcept {
    const Track* track = FindTrack(curve);
    return track ? track->source : nullptr;
}

CurveView::Track* CurveView::FindTrack(CurveId curve) const noexcept {
    for (const auto& track : tracks_) {
        if (track->id == curve) {
            return track.Get();
        }
    }

    return nullptr;
}

const CurveKeyView* CurveView::FindKey(const CurveKeyRef& ref) const noexcept {
    const Track* track = FindTrack(ref.curve);
    for (usize i = 0; track && i < track->keys.Size(); ++i) {
        if (track->keys[i].handle == ref.key) {
            return &track->keys[i];
        }
    }

    return nullptr;
}

const CurveSpace& CurveView::SpaceOf(const Track&) const noexcept {
    return space_;
}

const CurveSpace& CurveView::Space() const noexcept {
    return space_;
}

Result<void> CurveView::SetView(const Interval<double>& time,
                                const Interval<double>& value) noexcept {
    auto set = space_.SetView(time, value);
    if (set) {
        viewSet_ = true;
        fitPending_ = false;
        ViewChanged();
    }

    return set;
}

void CurveView::FitAll() noexcept {
    Optional<Interval<double>> time;
    Optional<Interval<double>> value;
    for (const auto& track : tracks_) {
        if (!track->keys.IsEmpty()) {
            Include(time, track->keys[0].time);
            Include(time, track->keys[track->keys.Size() - 1].time);
        }

        if (const Optional<Interval<double>> range = track->source->ValueRange()) {
            Include(value, range->min);
            Include(value, range->max);
        } else if (const double flat = track->source->Evaluate(0); math::IsFinite(flat)) {
            // 키가 없는 곡선은 기본값 선이다.
            Include(value, flat);
        }
    }

    // 키가 하나도 없으면 시간 범위는 그대로다.
    FitTo(time ? *time : space_.Time(), value ? *value : space_.Value());
}

void CurveView::FitSelection() noexcept {
    Optional<Interval<double>> time;
    Optional<Interval<double>> value;
    for (const auto& track : tracks_) {
        for (const CurveKeyView& key : track->keys) {
            if (selection_.ContainsKey(track->id, key.handle)) {
                Include(time, key.time);
                Include(value, key.value);
            }
        }
    }

    if (!time) {
        FitAll();
        return;
    }

    FitTo(*time, *value);
}

void CurveView::FitTo(const Interval<double>& time, const Interval<double>& value) noexcept {
    if (!space_.IsValid()) {
        fitPending_ = true;
        InvalidateArrangement();
        return;
    }

    const double height = static_cast<double>(space_.Size().y);
    // 키가 없어 지금 범위를 그대로 받은 축은 여백을 더하지 않는다.
    const Interval<double> nextTime =
        time == space_.Time() ? time : PaddedView(time, space_.Time(), height);
    const Interval<double> nextValue =
        value == space_.Value() ? value : PaddedView(value, space_.Value(), height);
    if (space_.SetView(nextTime, nextValue)) {
        fitPending_ = false;
        ViewChanged();
    }
}

void CurveView::ApplyPendingFit() noexcept {
    if (fitPending_ && space_.IsValid()) {
        fitPending_ = false;
        FitAll();
    }
}

void CurveView::ViewChanged() noexcept {
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    onViewChanged_.ExecuteIfBound();
}

void CurveView::SetOnViewChanged(ChangedHandler&& handler) noexcept {
    onViewChanged_ = Move(handler);
}

void CurveView::SetTimeSnap(double seconds) noexcept {
    snap_.time = math::IsFinite(seconds) && seconds > 0 ? seconds : 0;
}

void CurveView::SetValueSnap(double interval) noexcept {
    snap_.value = math::IsFinite(interval) && interval > 0 ? interval : 0;
}

const CurveSnap& CurveView::Snap() const noexcept {
    return snap_;
}

void CurveView::SetCurrentTime(double time) noexcept {
    if (math::IsFinite(time)) {
        currentTime_ = time;
    }
}

void CurveView::SetTangentVisibility(CurveTangentVisibility visibility) noexcept {
    if (visibility != tangentVisibility_) {
        tangentVisibility_ = visibility;
        SetHovered({});
        InvalidatePaint();
    }
}

CurveTangentVisibility CurveView::TangentVisibility() const noexcept {
    return tangentVisibility_;
}

const CurveSelection& CurveView::Selection() const noexcept {
    return selection_;
}

Result<void> CurveView::Select(const CurveKeyRef& ref, CurveSelectMode mode) noexcept {
    if (FindKey(ref) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> changed = Result<void>::Success();
    switch (mode) {
    case CurveSelectMode::Replace:
        // 넣지 못하면 앞 선택도 지우지 않는다.
        if (changed = selection_.Add(ref); changed) {
            selection_.Clear();
            changed = selection_.Add(ref);
        }
        break;
    case CurveSelectMode::Add:
        changed = selection_.Add(ref);
        break;
    case CurveSelectMode::Toggle:
        changed = selection_.Toggle(ref);
        break;
    case CurveSelectMode::Remove:
        selection_.Remove(ref);
        break;
    }

    SelectionChanged();
    return changed;
}

Result<void> CurveView::SelectAll() noexcept {
    Result<void> added = Result<void>::Success();
    for (const auto& track : tracks_) {
        for (usize i = 0; added && i < track->keys.Size(); ++i) {
            added = selection_.Add({track->id, track->keys[i].handle});
        }
    }

    SelectionChanged();
    return added;
}

void CurveView::ClearSelection() noexcept {
    if (!selection_.IsEmpty()) {
        selection_.Clear();
        SelectionChanged();
    }
}

void CurveView::SetOnSelectionChanged(ChangedHandler&& handler) noexcept {
    onSelectionChanged_ = Move(handler);
}

void CurveView::SelectionChanged() noexcept {
    InvalidatePaint();
    onSelectionChanged_.ExecuteIfBound();
}

Result<void> CurveView::ReadTrack(Track& track) noexcept {
    const uint64 revision = track.source->Revision();
    Array<CurveKeyView> keys(allocator_);
    if (auto read = track.source->ReadKeys(keys); !read) {
        return read;
    }

    track.keys = Move(keys);
    track.revision = revision;
    track.read = true;
    track.sampled = false;
    return Result<void>::Success();
}

bool CurveView::SyncTrack(Track& track) noexcept {
    if (track.read && track.source->Revision() == track.revision) {
        return false;
    }

    Array<CurveKeyView> before = Move(track.keys);
    if (auto read = ReadTrack(track); !read) {
        track.keys = Move(before);
        // 다음 확인 때 다시 읽는다.
        track.read = false;
        Log::Warning(LogCurveView, "The keys of a curve could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return false;
    }

    // 사라진 핸들을 선택에서 빼고 같은 자리의 키를 고른다(되돌리기는 핸들을 새로 줄 수 있다).
    HashSet<uint32> alive(allocator_);
    bool aliveReady = false;
    bool changed = false;
    constexpr CurveKeyPart parts[] = {CurveKeyPart::Key, CurveKeyPart::Arrive, CurveKeyPart::Leave};
    for (usize i = 0; i < before.Size() && !selection_.IsEmpty(); ++i) {
        const CurveKeyHandle handle = before[i].handle;
        if (i < track.keys.Size() && track.keys[i].handle == handle) {
            continue;
        }

        for (const CurveKeyPart part : parts) {
            const CurveKeyRef ref{track.id, handle, part};
            if (!selection_.Contains(ref)) {
                continue;
            }

            if (!aliveReady) {
                aliveReady = true;
                for (const CurveKeyView& key : track.keys) {
                    (void)alive.Add(key.handle.value);
                }
            }

            if (alive.Contains(handle.value)) {
                continue;
            }

            changed = true;
            selection_.Remove(ref);
            CurveKeyHandle next;
            if (track.keys.Size() == before.Size()) {
                next = track.keys[i].handle;
            } else {
                const usize at = track.FirstKeyFrom(before[i].time);
                if (at < track.keys.Size() && track.keys[at].time == before[i].time &&
                    track.keys[at].value == before[i].value) {
                    next = track.keys[at].handle;
                }
            }

            if (next.IsValid()) {
                (void)selection_.Add({track.id, next, part});
            }
        }
    }

    InvalidateArrangement();
    InvalidatePaint();
    if (changed) {
        SelectionChanged();
    }

    return true;
}

void CurveView::SyncAll() noexcept {
    // 선택 콜백이 곡선을 떼거나 더할 수 있으므로 번호로 돈다.
    for (usize i = 0; i < tracks_.Size(); ++i) {
        (void)SyncTrack(*tracks_[i]);
    }
}

void CurveView::Refresh() noexcept {
    SyncAll();
}

void CurveView::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { SyncAll(); }));
    if (!timer) {
        Log::Warning(LogCurveView, "The curve view cannot follow outside changes: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = timer.Value();
}

void CurveView::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    // 축 글자는 묶지 않은 값 레이블이라 글꼴 언어가 바뀌면 다시 셰이핑한다.
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

Result<void> CurveView::ShapeLabel(Array<SharedPtr<TextLabel>>& labels, usize index, double value,
                                   double step) noexcept {
    if (index == labels.Size()) {
        auto made = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = labels.TryPushBack(made.Value()); !added) {
            return added;
        }
    }

    scratch_.Clear();
    if (auto formatted = FormatChartValue(value, step, false, scratch_); !formatted) {
        return formatted;
    }

    labels[index]->SetColor(ColorRef::FromTheme(ThemeSlot::Foreground));
    return labels[index]->ShapeValue(*shaper_, scratch_.View(), fontSize_);
}

Result<void> CurveView::RebuildLabels() noexcept {
    const Vec2 size = space_.Size();
    auto valueStep = BuildCurveGridLines(space_.Value(), static_cast<double>(size.y),
                                         size.y / CurveValueGridDivisions, valueLines_);
    auto timeStep = BuildCurveGridLines(space_.Time(), static_cast<double>(size.x),
                                        CurveTimeGridSpacing, timeLines_);
    if (!valueStep || !timeStep) {
        return Result<void>::Failure(!valueStep ? valueStep.Error() : timeStep.Error());
    }

    const auto shape = [this](Span<const CurveGridLine> lines, double step,
                              Array<SharedPtr<TextLabel>>& labels) noexcept {
        usize used = 0;
        for (const CurveGridLine& line : lines) {
            if (!line.major) {
                continue;
            }

            if (auto shaped = ShapeLabel(labels, used, line.value, step); !shaped) {
                return shaped;
            }

            ++used;
        }

        while (labels.Size() > used) {
            (void)labels.TryRemoveAt(labels.Size() - 1);
        }

        return Result<void>::Success();
    };
    auto shaped = shape(valueLines_.View(), valueStep.Value(), valueLabels_);
    return shaped ? shape(timeLines_.View(), timeStep.Value(), timeLabels_) : Move(shaped);
}

Result<void> CurveView::Rebuild() noexcept {
    if (viewDirty_) {
        viewDirty_ = false;
        for (const auto& track : tracks_) {
            track->sampled = false;
        }

        if (auto labels = RebuildLabels(); !labels) {
            return labels;
        }
    }

    for (const auto& track : tracks_) {
        if (track->sampled) {
            continue;
        }

        track->sampled = true;
        ++samples_;
        if (auto sampled =
                SampleCurve(*track->source, track->keys.View(), SpaceOf(*track), track->points);
            !sampled) {
            return sampled;
        }
    }

    return Result<void>::Success();
}

usize CurveView::SampledPointCount(CurveId curve) const noexcept {
    const Track* track = FindTrack(curve);
    return track ? track->points.Size() : 0;
}

uint64 CurveView::SampleCount() const noexcept {
    return samples_;
}

Vec2 CurveView::ComputeDesiredSize(float) const noexcept {
    return CurveViewDefaultSize;
}

Result<void> CurveView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    StartPolling();
    if (!(space_.Size() == geometry.size)) {
        space_.SetSize(geometry.size);
        viewDirty_ = true;
    }

    ApplyPendingFit();
    if (auto rebuilt = Rebuild(); !rebuilt) {
        Log::Warning(LogCurveView, "The curve view could not be rebuilt: {Error}",
                     ErrorCodeName(rebuilt.Error()));
    }

    // 축 글자는 트리 밖이다. 직접 배치한다.
    const auto place = [&geometry](TextLabel& label, Vec2 at) noexcept {
        return label.Arrange(
            geometry.MakeChild(label.ComputeDesiredSize(1), {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    auto arranged = Result<void>::Success();
    usize next = 0;
    for (const CurveGridLine& line : valueLines_) {
        if (!arranged || !line.major || next >= valueLabels_.Size()) {
            continue;
        }

        TextLabel& label = *valueLabels_[next++];
        const auto y = static_cast<float>(space_.ValueToPixel(line.value));
        arranged = place(label, {CurveLabelGap, y - label.ComputeDesiredSize(1).y});
    }

    next = 0;
    for (const CurveGridLine& line : timeLines_) {
        if (!arranged || !line.major || next >= timeLabels_.Size()) {
            continue;
        }

        TextLabel& label = *timeLabels_[next++];
        const auto x = static_cast<float>(space_.TimeToPixel(line.value));
        arranged = place(label, {x + CurveLabelGap,
                                 geometry.size.y - label.ComputeDesiredSize(1).y - CurveLabelGap});
    }

    return arranged;
}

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

    BeginEdit(CurveDeleteKeysText);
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

Result<void> CurveView::NudgeSelected(int32 steps) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (steps == 0 || !BeginKeyDrag()) {
        return Result<void>::Success();
    }

    const double step = snap_.time > 0 ? snap_.time : space_.Time().Size() * CurveNudgeFraction;
    BeginEdit(CurveNudgeKeysText);
    Result<void> moved = Result<void>::Success();
    for (usize i = 0; moved && i < drag_->CurveCount(); ++i) {
        moved = drag_->Move(i, step * steps, 0, snap_, CurveChange::Final);
    }

    if (moved) {
        moved = drag_->RemoveOverlapped();
        EndEdit(true);
    } else {
        (void)drag_->Cancel();
        EndEdit(false);
    }

    drag_->Clear();
    SyncAll();
    return moved;
}

Result<void> CurveView::AddKeysAtCurrentTime() noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    SyncAll();
    struct Added {
        CurveSource* source = nullptr;
        CurveKeyRef ref;
    };
    Array<Added> added(allocator_);
    const double time = CurveSnap::Apply(currentTime_, snap_.time);
    Result<void> result = Result<void>::Success();
    for (const auto& track : tracks_) {
        if (track->source->IsReadOnly() || track->HasKeyAt(time)) {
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

bool CurveView::IsDraggingKeys() const noexcept {
    return gesture_ == Gesture::MoveKeys || gesture_ == Gesture::MoveHandles;
}

const CurveHit& CurveView::Hovered() const noexcept {
    return hovered_;
}

AccessibleRole CurveView::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Text CurveView::DefaultAccessibleText() const noexcept {
    return CurveSummaryText.Format({{"Curves", tracks_.Size()}, {"Keys", selection_.KeyCount()}});
}

} // namespace rocks::ui
