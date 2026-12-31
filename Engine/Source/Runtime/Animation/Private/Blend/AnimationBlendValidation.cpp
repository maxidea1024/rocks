#include "../AnimationInternal.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Optional.h>
#include <Object/ObjectRegistry.h>
#include <Platform/PlatformMath.h>

// 애니메이션 블렌드 검증이다(Docs/Design/AnimationBlend 3.2절, 10.3.5절).
namespace rocks {
namespace animation_blend_validation {

using Issue = AnimationBlendIssue;
using Issues = animation_detail::IssueSink<AnimationBlendDiagnostic>;

// 길이를 알 수 없을 때 쓴다. "길이 안"인지는 보지 않고 유한한지만 보게 된다.
constexpr double UnknownLength = platform::PlatformMath::Infinity<double>();

// 클립에서 읽은 값과 표본이 썼는지다.
struct ClipFacts {
    double length = UnknownLength;
    // 같은 클립이 처음 나온 번호다. 앞에 없으면 자기 번호다. isUsed는 처음 것에만 둔다.
    uint32 first = 0;
    bool isUsed = false;
};

// 규칙 위반이다.
void Invalid(Issues& issues, Issue issue, uint32 index = AnimationBlendNoIndex,
             uint32 related = AnimationBlendNoIndex) noexcept {
    issues.Add(AnimationBlendDiagnostic{AssetDiagnosticCode::InvalidAnimationBlend,
                                        ErrorCode::InvalidArgument, issue, ClipIssue::None, index,
                                        related});
}

// 비었거나 풀리지 않는 참조다.
void Missing(Issues& issues, ErrorCode error, Issue issue,
             uint32 index = AnimationBlendNoIndex) noexcept {
    issues.Add(AnimationBlendDiagnostic{AssetDiagnosticCode::MissingDependency, error, issue,
                                        ClipIssue::None, index, AnimationBlendNoIndex});
}

bool IsFiniteAndNotNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool HasUsableAxisCount(const AnimationBlend& blend) noexcept {
    return !blend.axes.IsEmpty() && blend.axes.Size() <= AnimationBlendMaxAxes;
}

void CheckAxes(const AnimationBlend& blend, Issues& issues) noexcept {
    if (!HasUsableAxisCount(blend)) {
        Invalid(issues, Issue::AxisCount);
    }

    for (uint32 index = 0; index < blend.axes.Size(); ++index) {
        const AnimationBlendAxis& axis = blend.axes[index];
        if (!HasUsableAnimationBlendRange(axis)) {
            Invalid(issues, Issue::AxisRange, index);
        }

        if (axis.gridDivisions == 0 ||
            (blend.useGrid && axis.gridDivisions > AnimationBlendMaxGridDivisions)) {
            Invalid(issues, Issue::AxisGrid, index);
        }

        if (static_cast<uint32>(axis.smoothing) >= AnimationBlendSmoothingCount ||
            !IsFiniteAndNotNegative(axis.smoothingTime) ||
            !IsFiniteAndNotNegative(axis.dampingRatio) || !IsFiniteAndNotNegative(axis.maxSpeed)) {
            Invalid(issues, Issue::AxisSmoothing, index);
        }
    }
}

// 클립과 그 기준 클립이 블렌드와 같은 스켈레톤을 쓰는지 본다. index는 클립 번호다.
void CheckClipSkeleton(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle skeleton, const AnimationClip& clip, uint32 index,
                       Issues& issues) noexcept {
    if (clip.skeleton.Handle() != skeleton) {
        Invalid(issues, Issue::ClipSkeleton, index);
        return;
    }

    auto matched = animation_detail::HasMatchingBaseClip(registry, access, clip, skeleton);
    if (!matched) {
        Missing(issues, matched.Error(), Issue::BaseClip, index);
    } else if (!matched.Value()) {
        Invalid(issues, Issue::BaseClip, index);
    }
}

// facts에 clips와 같은 수의 항목을 넣는다. 할당하지 못하면 issues.Fail을 부르고 false다.
bool CollectClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                  const AnimationBlend& blend, bool hasSkeleton, Array<ClipFacts>& facts,
                  Issues& issues) noexcept {
    const Span<const ObjectHandle> clips = blend.clips.View();
    if (auto sized = facts.TryResize(clips.Size()); !sized) {
        issues.Fail(sized.Error());
        return false;
    }

    Optional<AdditiveType> additive;
    for (uint32 index = 0; index < clips.Size(); ++index) {
        // 같은 클립은 앞의 것에서 이미 보았다. 빈 참조는 중복으로 보지 않는다.
        const usize first = clips[index].IsNull() ? index : blend.clips.IndexOf(clips[index]);
        if (first != index) {
            Invalid(issues, Issue::DuplicateClip, index, static_cast<uint32>(first));
            facts[index] = facts[first];
            continue;
        }

        facts[index].first = index;

        Borrow<AnimationClip> borrow;
        auto found = animation_detail::ResolveAsset(registry, access, clips[index], borrow);
        if (!found) {
            Missing(issues, found.Error(), Issue::MissingClip, index);
            continue;
        }

        const AnimationClip& clip = *found.Value();
        if (hasSkeleton) {
            CheckClipSkeleton(registry, access, blend.skeleton.Handle(), clip, index, issues);
        }

        if (!math::IsFinite(clip.rateScale) || clip.rateScale == 0.0f) {
            Invalid(issues, Issue::ClipRate, index);
        }

        if (!additive.HasValue()) {
            additive = clip.additive.type;
        } else if (clip.additive.type != additive.Value()) {
            Invalid(issues, Issue::ClipAdditiveType, index);
        }

        facts[index].length = AnimationClipLength(clip);
    }

    return true;
}

float AxisValue(Vec2 position, uint32 axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

// 범위가 틀린 축에서는 유한한지만 본다.
bool IsInsideAxes(Span<const AnimationBlendAxis> axes, Vec2 position) noexcept {
    for (uint32 index = 0; index < axes.Size(); ++index) {
        const AnimationBlendAxis& axis = axes[index];
        const float value = AxisValue(position, index);
        if (!math::IsFinite(value) ||
            (HasUsableAnimationBlendRange(axis) && (value < axis.min || value > axis.max))) {
            return false;
        }
    }

    return axes.Size() == AnimationBlendMaxAxes || position.y == 0.0f;
}

// 표본의 위치와, 위치가 맞으면 앞의 표본과 겹치는지 본다.
void CheckPosition(const AnimationBlend& blend, uint32 index, Issues& issues) noexcept {
    const Span<const AnimationBlendAxis> axes = blend.axes.View();
    const Vec2 position = blend.samples[index].position;
    if (!IsInsideAxes(axes, position)) {
        Invalid(issues, Issue::SamplePosition, index);
        return;
    }

    for (uint32 earlier = 0; earlier < index; ++earlier) {
        if (IsSameAnimationBlendPosition(axes, position, blend.samples[earlier].position)) {
            Invalid(issues, Issue::DuplicatePosition, index, earlier);
            return;
        }
    }
}

void CheckSamples(const AnimationBlend& blend, Span<ClipFacts> clips, Issues& issues) noexcept {
    if (blend.samples.IsEmpty()) {
        Invalid(issues, Issue::NoSamples);
        return;
    }

    // 겹치는지는 모든 짝을 보므로 상한을 넘으면 하나하나 보지 않는다.
    if (blend.samples.Size() > AnimationBlendMaxSamples) {
        Invalid(issues, Issue::TooManySamples);
        return;
    }

    for (uint32 index = 0; index < blend.samples.Size(); ++index) {
        const AnimationBlendSample& sample = blend.samples[index];
        double length = UnknownLength;
        if (sample.clip < clips.Size()) {
            const ClipFacts& clip = clips[sample.clip];
            clips[clip.first].isUsed = true;
            length = clip.length;
        } else {
            Invalid(issues, Issue::SampleClip, index);
        }

        if (HasUsableAxisCount(blend)) {
            CheckPosition(blend, index, issues);
        }

        if (!math::IsFinite(sample.rateScale) || sample.rateScale == 0.0f) {
            Invalid(issues, Issue::SampleRate, index);
        }

        if (sample.useSingleFrame &&
            !(math::IsFinite(sample.singleFrameTime) && sample.singleFrameTime >= 0.0f &&
              static_cast<double>(sample.singleFrameTime) <=
                  length + AnimationBlendTimeTolerance)) {
            Invalid(issues, Issue::SampleFrameTime, index);
        }
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (clips[index].first == index && !clips[index].isUsed) {
            Invalid(issues, Issue::UnusedClip, index);
        }
    }
}

// rateAxis가 없는 축이거나 감싸는 축이면 거짓이다. 감싸는 축의 값은 속도가 아니다. 축의 수가 틀리면
// 가리키는 축은 보지 않는다.
bool IsUsableRateAxis(const AnimationBlend& blend) noexcept {
    const bool hasAxes = HasUsableAxisCount(blend);
    switch (blend.rateAxis) {
    case AnimationBlendRateAxis::None:
        return true;
    case AnimationBlendRateAxis::First:
        return !hasAxes || !blend.axes[0].wrapInput;
    case AnimationBlendRateAxis::Second:
        return !hasAxes || (blend.axes.Size() == AnimationBlendMaxAxes && !blend.axes[1].wrapInput);
    }

    return false;
}

// skeleton이 null이면 프로필이 있는지는 보지 않는다.
void CheckBoneSpeeds(const AnimationBlend& blend, const Skeleton* skeleton,
                     Issues& issues) noexcept {
    const Array<AnimationBlendBoneSpeed>& speeds = blend.boneWeightSpeeds;
    for (uint32 index = 0; index < speeds.Size(); ++index) {
        if (!animation_detail::IsUsableName(speeds[index].bone) ||
            !IsFiniteAndNotNegative(speeds[index].speed)) {
            Invalid(issues, Issue::BoneWeightSpeed, index);
            continue;
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (speeds[earlier].bone == speeds[index].bone) {
                Invalid(issues, Issue::BoneWeightSpeed, index, earlier);
                break;
            }
        }
    }

    const bool isMissingProfile =
        skeleton != nullptr &&
        animation_detail::FindBlendProfile(*skeleton, blend.boneProfile) == nullptr;
    if (!blend.boneProfile.IsNone() && (!speeds.IsEmpty() || isMissingProfile)) {
        Invalid(issues, Issue::BoneProfile);
    }

    // 쓰이지 않는 속도를 남겨 두면 프로필을 빠뜨린 것을 알 수 없다.
    if (!IsFiniteAndNotNegative(blend.boneProfileSpeed) ||
        (blend.boneProfile.IsNone() && blend.boneProfileSpeed != 0.0f)) {
        Invalid(issues, Issue::BoneProfileSpeed);
    }
}

void CheckSettings(const AnimationBlend& blend, const Skeleton* skeleton, Issues& issues) noexcept {
    if (static_cast<uint32>(blend.diagonal) >= AnimationBlendDiagonalCount) {
        Invalid(issues, Issue::Diagonal);
    }

    if (!IsUsableRateAxis(blend)) {
        Invalid(issues, Issue::RateAxis);
    }

    if (!IsFiniteAndNotNegative(blend.weightSpeed)) {
        Invalid(issues, Issue::WeightSpeed);
    }

    CheckBoneSpeeds(blend, skeleton, issues);
    if (static_cast<uint32>(blend.eventMode) >= AnimationBlendEventModeCount) {
        Invalid(issues, Issue::EventMode);
    }
}

// 3.2절 규칙을 모두 본다. 첫 문제를 돌려주는 것과 모두를 모으는 것이 이 함수를 함께 쓴다.
void Check(ObjectRegistry& registry, const ObjectAccessContext& access, const AnimationBlend& blend,
           Issues& issues) noexcept {
    Borrow<Skeleton> borrow;
    auto found = animation_detail::ResolveAsset(registry, access, blend.skeleton.Handle(), borrow);
    if (!found) {
        Missing(issues, found.Error(), Issue::MissingSkeleton);
    }

    const Skeleton* const skeleton = found ? found.Value() : nullptr;
    CheckAxes(blend, issues);
    Array<ClipFacts> clips(blend.clips.GetAllocator());
    if (!CollectClips(registry, access, blend, skeleton != nullptr, clips, issues)) {
        return;
    }

    CheckSamples(blend, clips.View(), issues);
    CheckSettings(blend, skeleton, issues);
}

} // namespace animation_blend_validation

Result<void> ValidateAnimationBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const AnimationBlend& blend,
                                    AnimationBlendDiagnostic* failure) noexcept {
    animation_blend_validation::Issues issues;
    animation_blend_validation::Check(registry, access, blend, issues);
    return issues.First(failure);
}

Result<void> CollectAnimationBlendIssues(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const AnimationBlend& blend,
                                         Array<AnimationBlendDiagnostic>& all) noexcept {
    all.Clear();
    animation_blend_validation::Issues issues(&all);
    animation_blend_validation::Check(registry, access, blend, issues);
    if (issues.Failure() == ErrorCode::None) {
        return Result<void>::Success();
    }

    all.Clear();
    return Result<void>::Failure(issues.Failure());
}

bool HasUsableAnimationBlendRange(const AnimationBlendAxis& axis) noexcept {
    // 폭도 본다. 두 끝이 유한해도 폭이 float를 넘을 수 있다.
    return math::IsFinite(axis.min) && math::IsFinite(axis.max) && axis.min < axis.max &&
           math::IsFinite(axis.max - axis.min);
}

bool IsSameAnimationBlendPosition(Span<const AnimationBlendAxis> axes, Vec2 left,
                                  Vec2 right) noexcept {
    // 앞의 것은 UE와 같고, 뒤의 것은 범위가 아주 넓은 축에서 두께가 없는 삼각형을 막는다.
    bool isNearInValue = !axes.IsEmpty();
    bool isNearInRange = !axes.IsEmpty();
    for (uint32 index = 0; index < axes.Size(); ++index) {
        const AnimationBlendAxis& axis = axes[index];
        const double difference =
            math::Abs(static_cast<double>(animation_blend_validation::AxisValue(left, index)) -
                      static_cast<double>(animation_blend_validation::AxisValue(right, index)));
        const double range = static_cast<double>(axis.max) - static_cast<double>(axis.min);
        isNearInValue =
            isNearInValue && difference <= static_cast<double>(AnimationBlendSamePositionTolerance);
        isNearInRange = isNearInRange && HasUsableAnimationBlendRange(axis) &&
                        difference <= AnimationBlendNormalizedTolerance * range;
    }

    return isNearInValue || isNearInRange;
}

const char* AnimationBlendIssueName(AnimationBlendIssue issue) noexcept {
    switch (issue) {
    case AnimationBlendIssue::None:
        return "None";
    case AnimationBlendIssue::MissingSkeleton:
        return "MissingSkeleton";
    case AnimationBlendIssue::MissingClip:
        return "MissingClip";
    case AnimationBlendIssue::DuplicateClip:
        return "DuplicateClip";
    case AnimationBlendIssue::ClipSkeleton:
        return "ClipSkeleton";
    case AnimationBlendIssue::BaseClip:
        return "BaseClip";
    case AnimationBlendIssue::ClipRate:
        return "ClipRate";
    case AnimationBlendIssue::ClipAdditiveType:
        return "ClipAdditiveType";
    case AnimationBlendIssue::ClipPlayback:
        return "ClipPlayback";
    case AnimationBlendIssue::AxisCount:
        return "AxisCount";
    case AnimationBlendIssue::AxisRange:
        return "AxisRange";
    case AnimationBlendIssue::AxisGrid:
        return "AxisGrid";
    case AnimationBlendIssue::AxisSmoothing:
        return "AxisSmoothing";
    case AnimationBlendIssue::NoSamples:
        return "NoSamples";
    case AnimationBlendIssue::TooManySamples:
        return "TooManySamples";
    case AnimationBlendIssue::SampleClip:
        return "SampleClip";
    case AnimationBlendIssue::SamplePosition:
        return "SamplePosition";
    case AnimationBlendIssue::DuplicatePosition:
        return "DuplicatePosition";
    case AnimationBlendIssue::SampleRate:
        return "SampleRate";
    case AnimationBlendIssue::SampleFrameTime:
        return "SampleFrameTime";
    case AnimationBlendIssue::UnusedClip:
        return "UnusedClip";
    case AnimationBlendIssue::Diagonal:
        return "Diagonal";
    case AnimationBlendIssue::RateAxis:
        return "RateAxis";
    case AnimationBlendIssue::WeightSpeed:
        return "WeightSpeed";
    case AnimationBlendIssue::BoneWeightSpeed:
        return "BoneWeightSpeed";
    case AnimationBlendIssue::BoneProfile:
        return "BoneProfile";
    case AnimationBlendIssue::BoneProfileSpeed:
        return "BoneProfileSpeed";
    case AnimationBlendIssue::EventMode:
        return "EventMode";
    }

    return "Unknown";
}

AssetDiagnostic ToAssetDiagnostic(const AnimationBlendDiagnostic& diagnostic,
                                  AssetId asset) noexcept {
    AssetDiagnostic out;
    out.code = diagnostic.code;
    out.error = diagnostic.error;
    out.asset = asset;
    out.detail = diagnostic.index == AnimationBlendNoIndex ? 0 : diagnostic.index;
    return out;
}

} // namespace rocks
