#include "AnimationBlendDraftGrid.h"

#include <AnimationTools/AnimationBlendDraft.h>
#include <AnimationTools/AnimationBlendPlacement.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>

// 끌어 온 클립을 블렌드에 놓는 자리를 정한다(Docs/Design/AnimationBlend 10.5.4절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_blend_placement {

using namespace animation_blend_draft;

// 눈금 위의 값을 칸 수로 바꿀 때의 오차다. 이만큼 가까우면 눈금 위로 본다. 그래야 양쪽의 거리가
// 같다.
constexpr double LineTolerance = 1.0e-4;

// position과 같은 자리의 표본이다. 없으면 AnimationBlendNoIndex다.
uint32 FindAt(const AnimationBlendDraft& draft, const Vec2& position) noexcept {
    for (uint32 index = 0; index < draft.Samples().Size(); ++index) {
        if (IsSameAnimationBlendPosition(draft.Axes(), position, draft.Samples()[index].position)) {
            return index;
        }
    }

    return AnimationBlendNoIndex;
}

// 축 하나에서 찾을 눈금이다. 찾지 않는 축은 줄 하나만 있는 것으로 본다.
struct LineSearch {
    bool isFree = false;
    double at = 0.0;
    double last = 0.0;

    double First(double reach) const noexcept {
        return math::Max(math::Ceil(at - reach), 0.0);
    }

    double Last(double reach) const noexcept {
        return math::Min(math::Floor(at + reach), last);
    }
};

// position에서 가장 가까운 빈 눈금으로 옮긴다. isFree인 축에서만 찾는다.
Result<void> MoveToEmptyLine(const AnimationBlendDraft& draft,
                             const bool (&isFree)[AnimationBlendMaxAxes], Vec2& position) noexcept {
    const Span<const AnimationBlendAxis> axes = draft.Axes();
    LineSearch search[AnimationBlendMaxAxes];
    double longest = 0.0;
    for (usize index = 0; index < axes.Size(); ++index) {
        if (!isFree[index]) {
            continue;
        }

        const AnimationBlendAxis& axis = axes[index];
        if (!HasUsableGrid(axis)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const double last = static_cast<double>(axis.gridDivisions);
        const double at = math::Clamp(InCells(axis, Component(position, index)), 0.0, last);
        const double line = RoundToLine(at);
        search[index] = {true, math::Abs(at - line) < LineTolerance ? line : at, last};
        longest = math::Max(longest, last);
    }

    // 표본이 적으므로 가까운 네모 안에서 대개 끝난다. 네모 안에서도 reach보다 먼 것은 밖에 더
    // 가까운 것이 있을 수 있어 다음에 다시 본다.
    for (double reach = 1.0;; reach *= 2.0) {
        const bool isWhole = reach >= longest;
        double nearest = isWhole ? NumericLimits<double>::Max() : reach * reach;
        bool isFound = false;
        Vec2 found = position;
        const LineSearch& columns = search[0];
        const LineSearch& rows = search[1];
        for (double x = columns.First(reach); x <= columns.Last(reach); x += 1.0) {
            for (double y = rows.First(reach); y <= rows.Last(reach); y += 1.0) {
                const double distance =
                    (x - columns.at) * (x - columns.at) + (y - rows.at) * (y - rows.at);
                // 같은 거리면 먼저 본 작은 번호를 지킨다.
                if (isFound ? distance >= nearest : distance > nearest) {
                    continue;
                }

                Vec2 candidate = position;
                candidate.x = columns.isFree ? LineValue(axes[0], x) : candidate.x;
                candidate.y = rows.isFree ? LineValue(axes[1], y) : candidate.y;
                if (FindAt(draft, candidate) == AnimationBlendNoIndex) {
                    isFound = true;
                    nearest = distance;
                    found = candidate;
                }
            }
        }

        if (isFound) {
            position = found;
            return Result<void>::Success();
        }

        if (isWhole) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }
}

// 잰 값을 놓을 값으로 바꾼다. 범위 밖이면 넓힌 뒤의 눈금에 붙인다.
float PlaceMeasured(const AnimationBlendAxis& axis, float value) noexcept {
    const float inside = axis.wrapInput ? WrapIntoRange(axis, value) : value;
    return IsSnapping(axis) ? LineValue(axis, RoundToLine(InCells(axis, inside))) : inside;
}

Result<void> AddOne(AnimationBlendDraft& draft, const AnimationBlendPlacedClip& clip,
                    const Vec2& position, uint32& blocker) noexcept {
    const Span<const AnimationBlendAxis> axes = draft.Axes();
    AnimationBlendSample sample;
    sample.position = position;
    bool isFree[AnimationBlendMaxAxes]{};
    bool hasFree = false;
    for (usize index = 0; index < axes.Size(); ++index) {
        const Optional<float>& measured = clip.measured[index];
        isFree[index] = !measured;
        hasFree = hasFree || isFree[index];
        if (measured) {
            Component(sample.position, index) = PlaceMeasured(axes[index], *measured);
        }
    }

    const uint32 taken = FindAt(draft, sample.position);
    if (taken != AnimationBlendNoIndex) {
        if (!hasFree) {
            blocker = taken;
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (auto moved = MoveToEmptyLine(draft, isFree, sample.position); !moved) {
            return moved;
        }
    }

    const auto added = draft.AddSample(sample, clip.clip);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace animation_blend_placement

Result<void> PlaceAnimationBlendClips(AnimationBlendDraft& draft,
                                      const AnimationBlendPlacement& placement,
                                      AnimationBlendPlaced& out) noexcept {
    using namespace animation_blend_placement;
    out = {};
    const Span<const AnimationBlendAxis> axes = draft.Axes();
    if (!HasUsableAxisCount(axes.Size())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Vec2 position = placement.position;
    if (axes.Size() < AnimationBlendMaxAxes) {
        position.y = 0.0f;
    }

    if (placement.clips.IsEmpty() || !math::IsFinite(position.x) || !math::IsFinite(position.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (placement.clips.Size() == 1) {
        const uint32 taken = FindAt(draft, position);
        const uint32 target = taken != AnimationBlendNoIndex ? taken : placement.sample;
        if (target < draft.Samples().Size()) {
            if (auto replaced = draft.ReplaceClip(target, placement.clips[0].clip); !replaced) {
                out.failedClip = 0;
                return replaced;
            }

            out.replaced = target;
            return draft.Finish();
        }
    }

    for (const AnimationBlendAxis& axis : axes) {
        if (!HasUsableAnimationBlendRange(axis)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    out.firstAdded = static_cast<uint32>(draft.Samples().Size());
    for (uint32 index = 0; index < placement.clips.Size(); ++index) {
        if (auto added = AddOne(draft, placement.clips[index], position, out.blocker); !added) {
            out.failedClip = index;
            return added;
        }
    }

    return draft.Finish();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
