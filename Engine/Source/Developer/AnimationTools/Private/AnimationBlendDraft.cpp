#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>

// 블렌드 초안이다(Docs/Design/AnimationBlend 10.3절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_blend_draft {

// 없는 클립이나 표본을 가리키는 번호다.
constexpr uint32 Missing = NumericLimits<uint32>::Max();

// 표본의 자리를 칸 단위로 나타낸 것이다.
struct GridPosition {
    double x = 0.0;
    double y = 0.0;
};

float& Component(Vec2& position, usize axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

float Component(const Vec2& position, usize axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

// 두 값이 같은지다. 유한하지 않은 값끼리는 같은 것으로 본다.
bool IsSame(float a, float b) noexcept {
    return a == b || (!math::IsFinite(a) && !math::IsFinite(b));
}

bool IsUsableRate(float rate) noexcept {
    return math::IsFinite(rate) && rate != 0.0f;
}

bool IsKnownClip(const AnimationBlendDraftClip& clip) noexcept {
    return math::IsFinite(clip.length) && clip.length >= 0.0;
}

bool IsUsableClip(const AnimationBlendDraftClip& clip) noexcept {
    return !clip.asset.IsNull() && IsKnownClip(clip) && IsUsableRate(clip.rateScale);
}

// 길이를 모르는 클립이면 끝은 보지 않는다. 비교 방향 덕분에 NaN도 걸린다.
bool IsInsideClip(float time, const AnimationBlendDraftClip* clip) noexcept {
    return time >= 0.0f && math::IsFinite(time) &&
           (clip == nullptr || !IsKnownClip(*clip) ||
            static_cast<double>(time) <= clip->length + AnimationBlendTimeTolerance);
}

// 시간을 클립 안으로 자른다. 길이를 모르는 클립이면 끝은 자르지 않는다.
float ClampToClip(float time, const AnimationBlendDraftClip* clip) noexcept {
    if (IsInsideClip(time, clip)) {
        return time;
    }

    const bool isPastEnd = math::IsFinite(time) && time > 0.0f;
    return isPastEnd ? math::ToFloatRoundedDown(clip->length) : 0.0f;
}

bool HasUsableAxisCount(usize count) noexcept {
    return count > 0 && count <= AnimationBlendMaxAxes;
}

// 눈금을 쓸 수 있는 축인지다.
bool HasUsableGrid(const AnimationBlendAxis& axis) noexcept {
    return HasUsableAnimationBlendRange(axis) && axis.gridDivisions > 0;
}

bool IsSnapping(const AnimationBlendAxis& axis) noexcept {
    return axis.snapToGrid && HasUsableGrid(axis);
}

double AxisRange(const AnimationBlendAxis& axis) noexcept {
    return static_cast<double>(axis.max) - static_cast<double>(axis.min);
}

// 눈금 cells칸의 폭(축 값)이다. HasUsableGrid인 축에만 쓴다. 곱한 뒤에 나눈다. 한 칸의 폭을 먼저
// 구해 곱하면 0이어야 할 눈금이 1e-14 같은 값이 되어 범위를 벗어난다.
double GridWidth(const AnimationBlendAxis& axis, double cells) noexcept {
    return cells * AxisRange(axis) / static_cast<double>(axis.gridDivisions);
}

// 가장 가까운 눈금의 번호다. 두 눈금의 가운데면 앞의 것이다.
double NearestLine(double cells, uint32 divisions) noexcept {
    return math::Clamp(math::Ceil(cells - 0.5), 0.0, static_cast<double>(divisions));
}

double InCells(const AnimationBlendAxis& axis, float value) noexcept {
    return (static_cast<double>(value) - static_cast<double>(axis.min)) *
           static_cast<double>(axis.gridDivisions) / AxisRange(axis);
}

float LineValue(const AnimationBlendAxis& axis, double line) noexcept {
    return static_cast<float>(static_cast<double>(axis.min) + GridWidth(axis, line));
}

// 비교 방향 덕분에 NaN은 밖이다.
bool IsInside(Span<const AnimationBlendAxis> axes, const Vec2& position) noexcept {
    for (usize index = 0; index < axes.Size(); ++index) {
        const float value = Component(position, index);
        if (!HasUsableAnimationBlendRange(axes[index]) ||
            !(value >= axes[index].min && value <= axes[index].max)) {
            return false;
        }
    }

    return true;
}

// value가 들어오도록 눈금의 간격을 지킨 채 한쪽 끝을 옮긴다.
Result<void> Expand(AnimationBlendAxis& axis, float value, uint32 maxDivisions) noexcept {
    const bool isAbove = value > axis.max;
    if (!isAbove && !(value < axis.min)) {
        return Result<void>::Success();
    }

    if (axis.gridDivisions == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const float end = isAbove ? axis.max : axis.min;
    const double distance = math::Abs(static_cast<double>(value) - static_cast<double>(end));
    // float로 줄인 끝이 value에 못 미치면 한 칸을 더한다. 간격이 float의 눈보다 좁으면 여러 칸일
    // 수 있다. 상한 덕분에 끝난다.
    for (double cells = math::Max(math::Ceil(distance / GridWidth(axis, 1.0)), 1.0);
         cells + static_cast<double>(axis.gridDivisions) <= static_cast<double>(maxDivisions);
         cells += 1.0) {
        const double offset = GridWidth(axis, cells);
        const float moved =
            static_cast<float>(static_cast<double>(end) + (isAbove ? offset : -offset));
        if (isAbove ? moved < value : moved > value) {
            continue;
        }

        AnimationBlendAxis next = axis;
        (isAbove ? next.max : next.min) = moved;
        next.gridDivisions += static_cast<uint32>(cells);
        if (!HasUsableAnimationBlendRange(next)) {
            break;
        }

        axis = next;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

// 바꾼 끝 하나를 앞의 간격에 맞춘다. before는 눈금을 쓸 수 있고 after의 범위도 쓸 수 있다.
Result<void> KeepSpacing(const AnimationBlendAxis& before, AnimationBlendAxis& after,
                         uint32 maxDivisions) noexcept {
    const double divisions =
        math::Max(math::Floor(AxisRange(after) / GridWidth(before, 1.0) + 0.5), 1.0);
    if (divisions > static_cast<double>(maxDivisions)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (before.min == after.min) {
        after.max =
            static_cast<float>(static_cast<double>(after.min) + GridWidth(before, divisions));
    } else {
        after.min =
            static_cast<float>(static_cast<double>(after.max) - GridWidth(before, divisions));
    }

    after.gridDivisions = static_cast<uint32>(divisions);
    // 끝이 float의 범위를 넘거나 간격이 float의 눈보다 좁아 두 끝이 같아질 수 있다.
    return HasUsableAnimationBlendRange(after) ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsUsableSmoothingValue(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

// 바꾼 완화 칸만 본다.
bool HasUsableSmoothing(const AnimationBlendAxis& before,
                        const AnimationBlendAxis& after) noexcept {
    return (after.smoothing == before.smoothing ||
            static_cast<uint32>(after.smoothing) < AnimationBlendSmoothingCount) &&
           (IsSame(after.smoothingTime, before.smoothingTime) ||
            IsUsableSmoothingValue(after.smoothingTime)) &&
           (IsSame(after.dampingRatio, before.dampingRatio) ||
            IsUsableSmoothingValue(after.dampingRatio)) &&
           (IsSame(after.maxSpeed, before.maxSpeed) || IsUsableSmoothingValue(after.maxSpeed));
}

// 바꾼 끝만 본다. 두 끝이 모두 틀린 축은 한 번에 하나씩 고치므로, 그대로 둔 끝이 유한하지 않으면
// 순서는 아직 보지 않는다.
bool HasUsableEnds(const AnimationBlendAxis& before, const AnimationBlendAxis& after) noexcept {
    const bool isMinSame = IsSame(before.min, after.min);
    const bool isMaxSame = IsSame(before.max, after.max);
    if (isMinSame && isMaxSame) {
        return true;
    }

    if ((!isMinSame && !math::IsFinite(after.min)) || (!isMaxSame && !math::IsFinite(after.max))) {
        return false;
    }

    return !math::IsFinite(after.min) || !math::IsFinite(after.max) ||
           HasUsableAnimationBlendRange(after);
}

// 표본을 눈금에 붙인다(10.3.3절). 축이 둘이고 모두 붙이는 축이면 격자의 점과 표본이 서로 가장
// 가까운 짝일 때만, 하나면 가장 가까운 눈금으로 옮긴다.
class GridSnapper final {
public:
    GridSnapper(Span<const AnimationBlendAxis> axes, Span<AnimationBlendSample> samples) noexcept
        : axes_(axes), samples_(samples) {
    }

    void Snap() noexcept {
        bool hasSnapping = false;
        isPaired_ = axes_.Size() == AnimationBlendMaxAxes;
        for (const AnimationBlendAxis& axis : axes_) {
            hasSnapping = hasSnapping || IsSnapping(axis);
            isPaired_ = isPaired_ && IsSnapping(axis);
        }

        if (!hasSnapping) {
            return;
        }

        // 하나가 옮겨 가면 막혀 있던 것이 붙을 수 있다. 붙은 표본은 다시 움직이지 않으므로 표본의
        // 수만큼이면 끝난다.
        bool hasMoved = true;
        for (usize pass = 0; pass <= samples_.Size() && hasMoved; ++pass) {
            hasMoved = false;
            for (usize index = 0; index < samples_.Size(); ++index) {
                hasMoved = SnapOne(index) || hasMoved;
            }
        }
    }

private:
    bool SnapOne(usize index) noexcept {
        const Vec2 position = samples_[index].position;
        // 밖에 있는 것까지 붙이면 범위를 줄였을 때 표본이 말없이 끌려온다.
        if (!IsInside(axes_, position)) {
            return false;
        }

        Vec2 target = position;
        GridPosition line;
        for (usize axis = 0; axis < axes_.Size(); ++axis) {
            if (!IsSnapping(axes_[axis])) {
                continue;
            }

            const double nearest = NearestLine(InCells(axes_[axis], Component(position, axis)),
                                               axes_[axis].gridDivisions);
            (axis == 0 ? line.x : line.y) = nearest;
            Component(target, axis) = LineValue(axes_[axis], nearest);
        }

        if (target == position || (isPaired_ && !IsNearest(index, line)) ||
            IsTaken(index, target)) {
            return false;
        }

        samples_[index].position = target;
        return true;
    }

    double SquaredDistance(const Vec2& position, const GridPosition& line) const noexcept {
        const double x = InCells(axes_[0], position.x) - line.x;
        const double y = InCells(axes_[1], position.y) - line.y;
        return x * x + y * y;
    }

    // 범위 안의 표본 가운데 index가 이 점에 가장 가까운지다. 거리가 같으면 앞 번호다.
    bool IsNearest(usize index, const GridPosition& line) const noexcept {
        const double distance = SquaredDistance(samples_[index].position, line);
        for (usize other = 0; other < samples_.Size(); ++other) {
            if (other == index || !IsInside(axes_, samples_[other].position)) {
                continue;
            }

            const double otherDistance = SquaredDistance(samples_[other].position, line);
            if (otherDistance < distance || (otherDistance == distance && other < index)) {
                return false;
            }
        }

        return true;
    }

    bool IsTaken(usize index, const Vec2& target) const noexcept {
        for (usize other = 0; other < samples_.Size(); ++other) {
            if (other != index &&
                IsSameAnimationBlendPosition(axes_, target, samples_[other].position)) {
                return true;
            }
        }

        return false;
    }

    Span<const AnimationBlendAxis> axes_;
    Span<AnimationBlendSample> samples_;
    bool isPaired_ = false;
};

Result<void> InvalidArgument() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace animation_blend_draft

AnimationBlendDraft::State::State(Allocator& allocator) noexcept
    : axes(allocator), samples(allocator), clips(allocator) {
}

Result<void> AnimationBlendDraft::State::CopyFrom(const State& other) noexcept {
    if (auto copied = axes.TryAppend(other.axes.View()); !copied) {
        return copied;
    }

    if (auto copied = samples.TryAppend(other.samples.View()); !copied) {
        return copied;
    }

    return clips.TryAppend(other.clips.View());
}

AnimationBlendDraft::AnimationBlendDraft(Allocator& allocator) noexcept : state_(allocator) {
}

Result<void> AnimationBlendDraft::Read(const AnimationBlendDraftInput& input) noexcept {
    State next(state_.axes.GetAllocator());
    if (auto copied = next.axes.TryAppend(input.axes); !copied) {
        return copied;
    }

    if (auto copied = next.samples.TryAppend(input.samples); !copied) {
        return copied;
    }

    if (auto copied = next.clips.TryAppend(input.clips); !copied) {
        return copied;
    }

    for (AnimationBlendSample& sample : next.samples) {
        // 없는 번호를 그대로 두면 나중에 더한 클립이 그 번호를 받는다.
        if (sample.clip >= input.clips.Size()) {
            sample.clip = animation_blend_draft::Missing;
        }
    }

    state_ = Move(next);
    useGrid_ = input.useGrid;
    return Result<void>::Success();
}

uint32 AnimationBlendDraft::MaxDivisions() const noexcept {
    return useGrid_ ? AnimationBlendMaxGridDivisions : AnimationBlendDraftMaxDivisions;
}

Result<uint32> AnimationBlendDraft::AddClip(State& state,
                                            const AnimationBlendDraftClip& clip) const noexcept {
    for (uint32 index = 0; index < state.clips.Size(); ++index) {
        if (state.clips[index].asset == clip.asset) {
            // 로드하지 못했던 클립이면 이제 길이를 안다.
            state.clips[index] = clip;
            return Result<uint32>::Success(index);
        }
    }

    const uint32 index = static_cast<uint32>(state.clips.Size());
    if (auto added = state.clips.TryPushBack(clip); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

bool AnimationBlendDraft::FitsAdditiveType(const AnimationBlendDraftClip& clip,
                                           uint32 except) const noexcept {
    // 이미 섞인 에셋은 검증처럼 앞 번호의 클립에 맞춰 고친다. 쓰지 않는 클립은 Finish가 뺀다.
    for (uint32 number = 0; number < state_.clips.Size(); ++number) {
        bool isUsed = false;
        for (uint32 index = 0; index < state_.samples.Size(); ++index) {
            isUsed = isUsed || (index != except && state_.samples[index].clip == number);
        }

        if (isUsed && animation_blend_draft::IsKnownClip(state_.clips[number])) {
            return state_.clips[number].additiveType == clip.additiveType;
        }
    }

    return true;
}

Result<void> AnimationBlendDraft::Place(State& state,
                                        const AnimationBlendSampleMove& move) const noexcept {
    if (!animation_blend_draft::HasUsableAxisCount(state.axes.Size())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Vec2& position = state.samples[move.sample].position;
    for (usize index = 0; index < state.axes.Size(); ++index) {
        // 옮기지 않는 축은 틀린 값이어도 그대로 둔다.
        if (!(index == 0 ? move.movesX : move.movesY)) {
            continue;
        }

        AnimationBlendAxis& axis = state.axes[index];
        float& value = animation_blend_draft::Component(position, index);
        if (!math::IsFinite(value)) {
            return animation_blend_draft::InvalidArgument();
        }

        if (!HasUsableAnimationBlendRange(axis)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!axis.wrapInput) {
            if (auto expanded = animation_blend_draft::Expand(axis, value, MaxDivisions());
                !expanded) {
                return expanded;
            }
        } else if (value < axis.min || value > axis.max) {
            // 두 끝은 같은 입력이지만 표본을 따로 둘 수 있으므로 범위 안의 값은 건드리지 않는다.
            value = math::Clamp(static_cast<float>(math::Wrap(static_cast<double>(value),
                                                              static_cast<double>(axis.min),
                                                              static_cast<double>(axis.max))),
                                axis.min, axis.max);
        }
    }

    if (state.axes.Size() < AnimationBlendMaxAxes) {
        position.y = 0.0f;
    }

    return Result<void>::Success();
}

bool AnimationBlendDraft::HasNewOverlap(const State& next) const noexcept {
    // 이미 겹쳐 있던 짝은 세지 않는다. 그래야 그런 에셋을 하나씩 고칠 수 있다. 축을 넓히면 옮기지
    // 않은 짝도 겹칠 수 있어 모두 본다.
    const Span<const AnimationBlendSample> before = state_.samples.View();
    const Span<const AnimationBlendAxis> axes = next.axes.View();
    for (usize right = 1; right < next.samples.Size(); ++right) {
        for (usize left = 0; left < right; ++left) {
            if (IsSameAnimationBlendPosition(axes, next.samples[left].position,
                                             next.samples[right].position) &&
                (right >= before.Size() ||
                 !IsSameAnimationBlendPosition(state_.axes.View(), before[left].position,
                                               before[right].position))) {
                return true;
            }
        }
    }

    return false;
}

// ---- 표본 ----

Result<uint32> AnimationBlendDraft::AddSample(const AnimationBlendSample& value,
                                              const AnimationBlendDraftClip& clip) noexcept {
    if (!animation_blend_draft::IsUsableClip(clip) ||
        !animation_blend_draft::IsUsableRate(value.rateScale) ||
        !math::IsFinite(value.singleFrameTime) ||
        (value.useSingleFrame &&
         !animation_blend_draft::IsInsideClip(value.singleFrameTime, &clip))) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_.samples.Size() >= AnimationBlendMaxSamples) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!FitsAdditiveType(clip, animation_blend_draft::Missing)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    State next(state_.axes.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    auto number = AddClip(next, clip);
    if (!number) {
        return number;
    }

    AnimationBlendSample sample = value;
    sample.clip = number.Value();
    const uint32 index = static_cast<uint32>(next.samples.Size());
    if (auto added = next.samples.TryPushBack(sample); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto placed = Place(next, AnimationBlendSampleMove{index, value.position}); !placed) {
        return Result<uint32>::Failure(placed.Error());
    }

    if (HasNewOverlap(next)) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    state_ = Move(next);
    return Result<uint32>::Success(index);
}

Result<void> AnimationBlendDraft::MoveSamples(Span<const AnimationBlendSampleMove> moves) noexcept {
    State next(state_.axes.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    for (const AnimationBlendSampleMove& move : moves) {
        if (move.sample >= next.samples.Size()) {
            return animation_blend_draft::InvalidArgument();
        }

        Vec2& position = next.samples[move.sample].position;
        position.x = move.movesX ? move.position.x : position.x;
        position.y = move.movesY ? move.position.y : position.y;
    }

    // 자리를 모두 적은 뒤에 맞춘다. 같은 번호가 둘이면 버린 자리가 축을 넓히지 않는다.
    for (const AnimationBlendSampleMove& move : moves) {
        if (auto placed = Place(next, move); !placed) {
            return placed;
        }
    }

    if (HasNewOverlap(next)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    state_ = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationBlendDraft::ReplaceClip(uint32 sample,
                                              const AnimationBlendDraftClip& clip) noexcept {
    if (sample >= state_.samples.Size() || !animation_blend_draft::IsUsableClip(clip)) {
        return animation_blend_draft::InvalidArgument();
    }

    if (!FitsAdditiveType(clip, sample)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    State next(state_.axes.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    auto number = AddClip(next, clip);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    AnimationBlendSample& value = next.samples[sample];
    value.clip = number.Value();
    if (value.useSingleFrame) {
        value.singleFrameTime = animation_blend_draft::ClampToClip(value.singleFrameTime, &clip);
    }

    state_ = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationBlendDraft::SetSample(uint32 sample,
                                            const AnimationBlendSample& value) noexcept {
    if (sample >= state_.samples.Size()) {
        return animation_blend_draft::InvalidArgument();
    }

    AnimationBlendSample& current = state_.samples[sample];
    const AnimationBlendDraftClip* const clip =
        current.clip < state_.clips.Size() ? &state_.clips[current.clip] : nullptr;
    const bool hasNewRate = !animation_blend_draft::IsSame(value.rateScale, current.rateScale);
    const bool hasNewTime =
        !animation_blend_draft::IsSame(value.singleFrameTime, current.singleFrameTime);
    // 한 장을 쓰지 않으면 AddSample처럼 유한한지만 본다.
    if ((hasNewRate && !animation_blend_draft::IsUsableRate(value.rateScale)) ||
        (hasNewTime &&
         !(value.useSingleFrame ? animation_blend_draft::IsInsideClip(value.singleFrameTime, clip)
                                : math::IsFinite(value.singleFrameTime)))) {
        return animation_blend_draft::InvalidArgument();
    }

    // 쓰지 않는 동안 남아 있던 시간은 켤 때 자른다. 화면이 숨기던 칸이라 사용자가 모른다.
    const bool isTurnedOn = value.useSingleFrame && !current.useSingleFrame;

    current.rateScale = value.rateScale;
    current.useSingleFrame = value.useSingleFrame;
    current.singleFrameTime = isTurnedOn
                                  ? animation_blend_draft::ClampToClip(value.singleFrameTime, clip)
                                  : value.singleFrameTime;
    current.includeInAnalyzeAll = value.includeInAnalyzeAll;
    return Result<void>::Success();
}

Result<void> AnimationBlendDraft::RemoveSamples(Span<const uint32> samples) noexcept {
    for (const uint32 sample : samples) {
        if (sample >= state_.samples.Size()) {
            return animation_blend_draft::InvalidArgument();
        }
    }

    usize kept = 0;
    for (usize index = 0; index < state_.samples.Size(); ++index) {
        bool isRemoved = false;
        for (const uint32 sample : samples) {
            isRemoved = isRemoved || sample == index;
        }

        if (!isRemoved) {
            state_.samples[kept++] = state_.samples[index];
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)state_.samples.TryRemoveAt(kept, state_.samples.Size() - kept);
    return Result<void>::Success();
}

// ---- 축 ----

Result<void> AnimationBlendDraft::SetAxis(uint32 axis, const AnimationBlendAxis& value) noexcept {
    if (axis >= state_.axes.Size()) {
        return animation_blend_draft::InvalidArgument();
    }

    const AnimationBlendAxis& before = state_.axes[axis];
    const bool hasNewDivisions = value.gridDivisions != before.gridDivisions;
    if (!animation_blend_draft::HasUsableEnds(before, value) ||
        !animation_blend_draft::HasUsableSmoothing(before, value) ||
        (hasNewDivisions && value.gridDivisions == 0)) {
        return animation_blend_draft::InvalidArgument();
    }

    if (hasNewDivisions && value.gridDivisions > MaxDivisions()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    AnimationBlendAxis next = value;
    const bool hasOneNewEnd = (value.min != before.min) != (value.max != before.max);
    if (hasOneNewEnd && !hasNewDivisions && value.snapToGrid &&
        animation_blend_draft::IsSnapping(before)) {
        if (auto kept = animation_blend_draft::KeepSpacing(before, next, MaxDivisions()); !kept) {
            return kept;
        }
    }

    state_.axes[axis] = next;
    return Result<void>::Success();
}

// ---- 마무리 ----

Result<void> AnimationBlendDraft::CompactClips(State& state) const noexcept {
    const usize count = state.clips.Size();
    Array<uint32> numbers(state.clips.GetAllocator());
    if (auto reserved = numbers.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)numbers.TryPushBack(animation_blend_draft::Missing);
    }

    // 같은 클립이 둘 있으면 앞의 것으로 모은다. 없는 번호는 없는 채로 둔다.
    for (AnimationBlendSample& sample : state.samples) {
        if (sample.clip >= count) {
            continue;
        }

        for (uint32 index = 0; index < sample.clip; ++index) {
            if (state.clips[index].asset == state.clips[sample.clip].asset) {
                sample.clip = index;
            }
        }

        numbers[sample.clip] = 0;
    }

    uint32 kept = 0;
    for (usize index = 0; index < count; ++index) {
        if (numbers[index] != animation_blend_draft::Missing) {
            state.clips[kept] = state.clips[index];
            numbers[index] = kept++;
        }
    }

    for (AnimationBlendSample& sample : state.samples) {
        if (sample.clip < count) {
            sample.clip = numbers[sample.clip];
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)state.clips.TryRemoveAt(kept, count - kept);
    return Result<void>::Success();
}

Result<void> AnimationBlendDraft::Finish() noexcept {
    State next(state_.axes.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    if (animation_blend_draft::HasUsableAxisCount(next.axes.Size())) {
        animation_blend_draft::GridSnapper(next.axes.View(), next.samples.View()).Snap();
    }

    if (auto compacted = CompactClips(next); !compacted) {
        return compacted;
    }

    state_ = Move(next);
    return Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
