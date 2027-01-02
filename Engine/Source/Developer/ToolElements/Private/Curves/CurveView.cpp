#include "BufferedCurve.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <ToolElements/Editing/LabelPool.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <ToolElements/Time/TimeScale.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveView{"ToolElements.Curves"};
// 맞춤 여백은 높이의 절반을 넘지 않고, 이 길이보다 짧지 않다(UE).
constexpr double CurveFitMaximumPadding = 0.5;
constexpr double CurveFitMinimumPadding = 1.0e-5;
// Normalized의 처음 값 범위다(UE).
constexpr Interval<double> CurveNormalizedView{-0.1, 1.1};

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
      selection_(allocator), onKeysChanged_(allocator), buffered_(allocator),
      valueLines_(allocator), timeTicks_(allocator), scratch_(allocator) {
    SetClipToBounds(true);
}

CurveView::~CurveView() noexcept {
    if (timeScale_) {
        timeScale_->RemoveOnChanged(timeScaleHandle_);
    }
}

Result<void> CurveView::Initialize(const Args& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0 ||
        (args.commandSet == nullptr) != (args.bindings == nullptr) || !args.timeFormat.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto drag = UniquePtr<CurveKeyDrag>::TryMake(allocator_, allocator_);
    auto handleDrag = UniquePtr<CurveHandleDrag>::TryMake(allocator_, allocator_);
    auto insertion = UniquePtr<CurveKeyInsertion>::TryMake(allocator_, allocator_);
    auto labels = UniquePtr<LabelPool>::TryMake(allocator_, allocator_);
    auto probe = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!drag || !handleDrag || !insertion || !labels || !probe) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto tip = SetOwnToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
        !tip) {
        return tip;
    }

    // 단축키와 메뉴·도구 막대가 같은 명령을 쓴다.
    auto commands = CurveCommandBinding::Make(allocator_, *this, args.commandSet, args.bindings);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!commands || !menu) {
        return Result<void>::Failure(!commands ? commands.Error() : menu.Error());
    }

    menu.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &CurveView::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    commands_ = Move(commands.Value());
    menu_ = menu.Value();
    drag_ = Move(drag.Value());
    handleDrag_ = Move(handleDrag.Value());
    insertion_ = Move(insertion.Value());
    labels_ = Move(labels.Value());
    probe_ = probe.Value();
    listener_ = args.listener;
    timeFormat_ = args.timeFormat;
    platform_ = args.platform;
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
    if (tracks_.Size() == 1 && !viewSet_ && !fitPending_) {
        fitPending_ = true;
        // 함께 쓰는 시간 축은 곡선을 더했다고 바꾸지 않는다.
        fitPendingTime_ = !timeScale_;
        fitPendingValue_ = true;
        fitPendingSelected_ = false;
    }

    TracksChanged();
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
    TracksChanged();
    if (selection_.Size() != selected) {
        SelectionChanged();
    } else {
        KeysChanged();
    }
}

void CurveView::TracksChanged() noexcept {
    for (usize i = 0; i < tracks_.Size(); ++i) {
        tracks_[i]->lane = i;
    }

    if (mode_ == CurveViewMode::Stacked) {
        viewDirty_ = true;
        InvalidateLayout();
    }

    bufferedDirty_ = true;
    UpdateRanges();
    InvalidateArrangement();
    InvalidatePaint();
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

Box2<float> CurveView::LaneOf(const Track& track) const noexcept {
    const Vec2 size = space_.Size();
    const auto count = static_cast<float>(math::Max(tracks_.Size(), usize{1}));
    // 받은 높이를 고르게 나눈다. 칸보다 낮아도 순서는 남는다.
    const float height = math::Max((size.y - CurveLaneGap * (count + 1)) / count, 1.0f);
    const float top = CurveLaneGap + static_cast<float>(track.lane) * (height + CurveLaneGap);
    return {{0, top}, {size.x, top + height}};
}

CurveSpace CurveView::SpaceOf(const Track& track) const noexcept {
    return MapSpace(track.range, LaneOf(track));
}

CurveSpace CurveView::MapSpace(const Interval<double>& range,
                               const Box2<float>& lane) const noexcept {
    CurveSpace space = space_;
    if (mode_ == CurveViewMode::Absolute) {
        return space;
    }

    Interval<double> shown = space_.Value();
    if (mode_ == CurveViewMode::Stacked) {
        // 칸 아래가 0, 위가 1이 되게 요소 전체의 값 범위를 정한다.
        const auto bottom = static_cast<double>(lane.max.y);
        const double height = bottom - static_cast<double>(lane.min.y);
        shown = {(bottom - static_cast<double>(space_.Size().y)) / height, bottom / height};
    }

    const double scale = range.Size();
    space.MapValue({range.min + shown.min * scale, range.min + shown.max * scale});
    return space;
}

CurveSnap CurveView::SnapOf(const Track& track) const noexcept {
    CurveSnap snap = snap_;
    if (valueSnapToGrid_) {
        const bool absolute = mode_ == CurveViewMode::Absolute;
        snap.value = absolute ? valueGridStep_ : valueGridStep_ * track.range.Size();
        snap.valueOrigin = absolute ? 0.0 : track.range.min;
    }

    return snap;
}

CurveSpace CurveView::CurveSpaceOf(CurveId curve) const noexcept {
    const Track* track = FindTrack(curve);
    return track ? SpaceOf(*track) : space_;
}

void CurveView::UpdateRanges() noexcept {
    if (gesture_ == Gesture::PressKey || gesture_ == Gesture::PressMiddle || IsDraggingKeys()) {
        return;
    }

    for (const auto& track : tracks_) {
        if (track->rangeKnown) {
            continue;
        }

        track->rangeKnown = true;
        Interval<double> range(0, 0);
        if (const Optional<Interval<double>> values = track->source->ValueRange()) {
            range = *values;
        } else if (const double flat = track->source->Evaluate(0); math::IsFinite(flat)) {
            range = {flat, flat};
        }

        if (range.Size() <= CurveFlatRange) {
            const double middle = range.min + range.Size() * 0.5;
            range = {middle - 0.5, middle + 0.5};
        }

        if (range == track->range) {
            continue;
        }

        track->range = range;
        if (mode_ != CurveViewMode::Absolute) {
            track->sampled = false;
            // 칸의 값 글자도 바뀐다.
            viewDirty_ = viewDirty_ || mode_ == CurveViewMode::Stacked;
        }
    }
}

void CurveView::SetMode(CurveViewMode mode) noexcept {
    if (mode == mode_) {
        return;
    }

    CancelGesture();
    if (mode_ == CurveViewMode::Absolute) {
        absoluteValue_ = space_.Value();
    }

    mode_ = mode;
    const Interval<double> value = mode == CurveViewMode::Absolute     ? absoluteValue_
                                   : mode == CurveViewMode::Normalized ? CurveNormalizedView
                                                                       : Interval<double>(0, 1);
    (void)space_.SetView(space_.Time(), value);
    UpdateRanges();
    SetHovered({});
    InvalidateLayout();
    ViewChanged();
}

CurveViewMode CurveView::Mode() const noexcept {
    return mode_;
}

const CurveSpace& CurveView::Space() const noexcept {
    return space_;
}

Result<void> CurveView::SetView(const Interval<double>& time,
                                const Interval<double>& value) noexcept {
    auto set = space_.SetView(time, mode_ == CurveViewMode::Stacked ? space_.Value() : value);
    if (set) {
        viewSet_ = true;
        fitPending_ = false;
        ViewChanged();
    }

    return set;
}

void CurveView::FitAll() noexcept {
    Fit(false, true, true);
}

void CurveView::FitSelection() noexcept {
    Fit(true, true, true);
}

void CurveView::FitTime() noexcept {
    Fit(true, true, false);
}

void CurveView::FitValue() noexcept {
    Fit(true, false, true);
}

void CurveView::FitAllValues() noexcept {
    Fit(false, false, true);
}

void CurveView::Fit(bool selected, bool fitTime, bool fitValue) noexcept {
    if (!space_.IsValid()) {
        // 첫 배치가 크기를 주면 같은 맞춤을 한다.
        fitPendingTime_ = fitTime || (fitPending_ && fitPendingTime_);
        fitPendingValue_ = fitValue || (fitPending_ && fitPendingValue_);
        fitPendingSelected_ = selected;
        fitPending_ = true;
        InvalidateArrangement();
        return;
    }

    selected = selected && !selection_.IsEmpty();
    Optional<Interval<double>> time;
    Optional<Interval<double>> value;
    for (const auto& track : tracks_) {
        if (selected) {
            for (const CurveKeyView& key : track->keys) {
                if (selection_.ContainsKey(track->id, key.handle)) {
                    Include(time, key.time);
                    Include(value, mode_ == CurveViewMode::Normalized
                                       ? (key.value - track->range.min) / track->range.Size()
                                       : key.value);
                }
            }

            continue;
        }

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

    if (!selected && fitValue && mode_ != CurveViewMode::Absolute) {
        if (value) {
            // Absolute로 돌아갔을 때도 전체가 보이게 한다.
            absoluteValue_ =
                PaddedView(*value, absoluteValue_, static_cast<double>(space_.Size().y));
        }

        if (mode_ == CurveViewMode::Normalized) {
            (void)space_.SetView(space_.Time(), CurveNormalizedView);
        }

        value = {};
    }

    if (mode_ == CurveViewMode::Stacked) {
        value = {};
    }

    // 맞추지 않는 축과 키가 없어 잴 수 없는 축은 그대로다.
    if (!fitTime) {
        time = {};
    }

    if (!fitValue) {
        value = {};
    }

    FitTo(time, value);
}

void CurveView::FitTo(const Optional<Interval<double>>& time,
                      const Optional<Interval<double>>& value) noexcept {
    const double height = static_cast<double>(space_.Size().y);
    // 키의 범위가 지금 범위와 같아도 맞추는 축이면 여백을 더한다(경계의 키가 잘리지 않게).
    const Interval<double> nextTime =
        time ? PaddedView(*time, space_.Time(), height) : space_.Time();
    const Interval<double> nextValue =
        value ? PaddedView(*value, space_.Value(), height) : space_.Value();
    if (space_.SetView(nextTime, nextValue)) {
        fitPending_ = false;
        ViewChanged();
    }
}

void CurveView::ApplyPendingFit() noexcept {
    if (fitPending_ && space_.IsValid()) {
        fitPending_ = false;
        Fit(fitPendingSelected_, fitPendingTime_, fitPendingValue_);
    }
}

Result<void> CurveView::SetTimeScale(SharedPtr<TimeScale> scale) noexcept {
    if (scale == timeScale_) {
        return Result<void>::Success();
    }

    DelegateHandle handle;
    if (scale) {
        auto added = scale->AddOnChanged(
            TimeScale::ChangedHandler::CreateRaw(this, &CurveView::OnTimeScaleChanged));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        handle = added.Value();
    }

    if (timeScale_) {
        timeScale_->RemoveOnChanged(timeScaleHandle_);
    }

    timeScale_ = Move(scale);
    timeScaleHandle_ = handle;
    viewDirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
    if (timeScale_) {
        fitPendingTime_ = false;
        currentTime_ = timeScale_->CurrentTime();
        FollowTimeFormat();
        OnTimeScaleChanged(TimeScaleChange::Range);
    }

    return Result<void>::Success();
}

void CurveView::FollowTimeFormat() noexcept {
    const TimeFormat& format = timeScale_->Format();
    const double interval =
        timeScale_->WholeFrames() && format.rate ? format.rate->AsInterval() : 0.0;
    if (timeSnapOff_) {
        timeSnapInterval_ = interval;
    } else {
        SetTimeSnap(interval);
    }
}

void CurveView::OnTimeScaleChanged(TimeScaleChange change) noexcept {
    switch (change) {
    case TimeScaleChange::Range:
        if (!(timeScale_->Range() == space_.Time()) &&
            space_.SetView(timeScale_->Range(), space_.Value())) {
            ViewChanged();
        }

        break;
    case TimeScaleChange::Format:
        FollowTimeFormat();
        viewDirty_ = true;
        InvalidateArrangement();
        InvalidatePaint();
        break;
    case TimeScaleChange::CurrentTime:
        currentTime_ = timeScale_->CurrentTime();
        break;
    case TimeScaleChange::PlayRange:
        InvalidatePaint();
        break;
    case TimeScaleChange::SelectionRange:
        break;
    }
}

void CurveView::ViewChanged() noexcept {
    viewDirty_ = true;
    if (timeScale_) {
        // 눈금 축의 한도로 달라진 범위를 되받는다. 범위가 같아지면 알림이 멈춘다.
        (void)timeScale_->SetRange(space_.Time());
        (void)space_.SetView(timeScale_->Range(), space_.Value());
    }

    InvalidateArrangement();
    InvalidatePaint();
    onViewChanged_.ExecuteIfBound();
}

void CurveView::SetOnViewChanged(ChangedHandler&& handler) noexcept {
    onViewChanged_ = Move(handler);
}

void CurveView::SetTimeSnap(double seconds) noexcept {
    snap_.time = math::IsFinite(seconds) && seconds > 0 ? seconds : 0;
    timeSnapInterval_ = snap_.time > 0 ? snap_.time : timeSnapInterval_;
    timeSnapOff_ = false;
}

void CurveView::SetValueSnap(double interval) noexcept {
    snap_.value = math::IsFinite(interval) && interval > 0 ? interval : 0;
    valueSnapInterval_ = snap_.value > 0 ? snap_.value : valueSnapInterval_;
    valueSnapToGrid_ = false;
}

const CurveSnap& CurveView::Snap() const noexcept {
    return snap_;
}

Result<void> CurveView::SetKeyTimeLimit(const Optional<Interval<double>>& limit) noexcept {
    if (limit && !limit->IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(keyTimeLimit_ == limit)) {
        keyTimeLimit_ = limit;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const Optional<Interval<double>>& CurveView::KeyTimeLimit() const noexcept {
    return keyTimeLimit_;
}

double CurveView::KeyTimeAt(double time) const noexcept {
    const double snapped = CurveSnap::Apply(time, snap_.time);
    return keyTimeLimit_ ? keyTimeLimit_->Clamp(snapped) : snapped;
}

void CurveView::SetValueGuide(const Optional<double>& value) noexcept {
    const Optional<double> next = value && math::IsFinite(*value) ? value : Optional<double>();
    if (!(valueGuide_ == next)) {
        valueGuide_ = next;
        InvalidatePaint();
    }
}

const Optional<double>& CurveView::ValueGuide() const noexcept {
    return valueGuide_;
}

void CurveView::SetHoverText(HoverTextHandler&& handler) noexcept {
    hoverText_ = Move(handler);
    UpdateHoverToolTip();
}

void CurveView::SetCurrentTime(double time) noexcept {
    if (math::IsFinite(time)) {
        currentTime_ = time;
        hasCurrentTime_ = true;
        if (timeScale_) {
            timeScale_->SetCurrentTime(time);
        }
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

Result<void> CurveView::Select(const CurveKeyRef& ref, SelectMode mode) noexcept {
    if (FindKey(ref) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> changed = Result<void>::Success();
    switch (mode) {
    case SelectMode::Replace:
        // 넣지 못하면 앞 선택도 지우지 않는다.
        if (changed = selection_.Add(ref); changed) {
            selection_.Clear();
            changed = selection_.Add(ref);
        }
        break;
    case SelectMode::Add:
        changed = selection_.Add(ref);
        break;
    case SelectMode::Toggle:
        changed = selection_.Toggle(ref);
        break;
    case SelectMode::Remove:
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
    KeysChanged();
}

void CurveView::KeysChanged() noexcept {
    infoKnown_ = false;
    onKeysChanged_.Broadcast();
}

Result<DelegateHandle> CurveView::AddOnKeysChanged(ChangedHandler&& handler) noexcept {
    return onKeysChanged_.TryAdd(Move(handler));
}

void CurveView::RemoveOnKeysChanged(DelegateHandle handle) noexcept {
    (void)onKeysChanged_.Remove(handle);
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
    track.rangeKnown = false;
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
    } else {
        KeysChanged();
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

Result<void> CurveView::Rebuild() noexcept {
    if (viewDirty_) {
        viewDirty_ = false;
        for (const auto& track : tracks_) {
            track->sampled = false;
        }

        bufferedDirty_ = true;
        if (auto labels = RebuildLabels(); !labels) {
            return labels;
        }
    }

    if (bufferedDirty_) {
        bufferedDirty_ = false;
        if (auto buffered = RebuildBuffered(); !buffered) {
            return buffered;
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
    if (mode_ != CurveViewMode::Stacked) {
        return CurveViewDefaultSize;
    }

    const auto count = static_cast<float>(tracks_.Size());
    return {
        CurveViewDefaultSize.x,
        math::Max(CurveViewDefaultSize.y, CurveLaneHeight * count + CurveLaneGap * (count + 1))};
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

    UpdateRanges();
    ApplyPendingFit();
    if (auto rebuilt = Rebuild(); !rebuilt) {
        Log::Warning(LogCurveView, "The curve view could not be rebuilt: {Error}",
                     ErrorCodeName(rebuilt.Error()));
    }

    if (auto arranged = labels_->Arrange(geometry); !arranged) {
        return arranged;
    }

    // 문맥 메뉴 자리는 원점에 크기 0이다(지점은 OpenAt이 준다).
    return menu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
}

const CommandList& CurveView::Commands() const noexcept {
    return commands_->list;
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
