#include "../AnimationInternal.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 블렌드 검증이다(Docs/Design/AnimationBlend 3.2절).
namespace rocks {
namespace animation_blend_validation {

using Issue = AnimationBlendIssue;

// 클립에서 읽은 값과 표본이 썼는지다.
struct ClipFacts {
    double length = 0.0;
    bool used = false;
};

Result<void> Fail(AnimationBlendDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                  Issue issue, uint32 index = AnimationBlendNoIndex,
                  uint32 related = AnimationBlendNoIndex) noexcept {
    if (failure != nullptr) {
        *failure = AnimationBlendDiagnostic{code, error, issue, ClipIssue::None, index, related};
    }

    return Result<void>::Failure(error);
}

// 규칙 위반이다.
Result<void> Invalid(AnimationBlendDiagnostic* failure, Issue issue,
                     uint32 index = AnimationBlendNoIndex,
                     uint32 related = AnimationBlendNoIndex) noexcept {
    return Fail(failure, AssetDiagnosticCode::InvalidAnimationBlend, ErrorCode::InvalidArgument,
                issue, index, related);
}

// 비었거나 풀리지 않는 참조다.
Result<void> Missing(AnimationBlendDiagnostic* failure, ErrorCode error, Issue issue,
                     uint32 index = AnimationBlendNoIndex) noexcept {
    return Fail(failure, AssetDiagnosticCode::MissingDependency, error, issue, index);
}

bool IsFiniteAndNotNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

Result<void> CheckAxes(const AnimationBlend& blend, AnimationBlendDiagnostic* failure) noexcept {
    if (blend.axes.IsEmpty() || blend.axes.Size() > AnimationBlendMaxAxes) {
        return Invalid(failure, Issue::AxisCount);
    }

    for (uint32 index = 0; index < blend.axes.Size(); ++index) {
        const AnimationBlendAxis& axis = blend.axes[index];
        // 폭도 본다. 두 끝이 유한해도 폭이 float를 넘을 수 있다.
        if (!math::IsFinite(axis.min) || !math::IsFinite(axis.max) || axis.min >= axis.max ||
            !math::IsFinite(axis.max - axis.min)) {
            return Invalid(failure, Issue::AxisRange, index);
        }

        if (axis.gridDivisions == 0 ||
            (blend.useGrid && axis.gridDivisions > AnimationBlendMaxGridDivisions)) {
            return Invalid(failure, Issue::AxisGrid, index);
        }

        if (static_cast<uint32>(axis.smoothing) >= AnimationBlendSmoothingCount ||
            !IsFiniteAndNotNegative(axis.smoothingTime) ||
            !IsFiniteAndNotNegative(axis.dampingRatio) || !IsFiniteAndNotNegative(axis.maxSpeed)) {
            return Invalid(failure, Issue::AxisSmoothing, index);
        }
    }

    return Result<void>::Success();
}

// 가산 클립의 기준 클립이 같은 스켈레톤을 쓰는지 본다. index는 가산 클립 번호다.
Result<void> CheckBaseClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const AnimationBlend& blend, const AnimationClip& clip, uint32 index,
                           AnimationBlendDiagnostic* failure) noexcept {
    auto matched =
        animation_detail::HasMatchingBaseClip(registry, access, clip, blend.skeleton.Handle());
    if (!matched) {
        return Missing(failure, matched.Error(), Issue::BaseClip, index);
    }

    return matched.Value() ? Result<void>::Success() : Invalid(failure, Issue::BaseClip, index);
}

Result<void> CollectClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const AnimationBlend& blend, Array<ClipFacts>& facts,
                          AnimationBlendDiagnostic* failure) noexcept {
    const Span<const ObjectHandle> clips = blend.clips.View();
    if (auto reserved = facts.TryReserve(clips.Size()); !reserved) {
        return Fail(failure, AssetDiagnosticCode::None, reserved.Error(), Issue::None);
    }

    AdditiveType additive = AdditiveType::None;
    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (clips[index].IsNull()) {
            return Missing(failure, ErrorCode::InvalidArgument, Issue::MissingClip, index);
        }

        const usize first = blend.clips.IndexOf(clips[index]);
        if (first != index) {
            return Invalid(failure, Issue::DuplicateClip, index, static_cast<uint32>(first));
        }

        auto borrowed = registry.Resolve<AnimationClip>(access, clips[index]);
        if (!borrowed) {
            return Missing(failure, borrowed.Error(), Issue::MissingClip, index);
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Missing(failure, value.Error(), Issue::MissingClip, index);
        }

        const AnimationClip& clip = *value.Value();
        if (clip.skeleton.Handle() != blend.skeleton.Handle()) {
            return Invalid(failure, Issue::ClipSkeleton, index);
        }

        if (auto checked = CheckBaseClip(registry, access, blend, clip, index, failure); !checked) {
            return checked;
        }

        if (!math::IsFinite(clip.rateScale) || clip.rateScale == 0.0f) {
            return Invalid(failure, Issue::ClipRate, index);
        }

        if (index == 0) {
            additive = clip.additive.type;
        } else if (clip.additive.type != additive) {
            return Invalid(failure, Issue::ClipAdditiveType, index);
        }

        ClipFacts fact;
        fact.length = AnimationClipLength(clip);
        // 자리를 이미 잡아 실패하지 않는다.
        (void)facts.TryPushBack(fact);
    }

    return Result<void>::Success();
}

float AxisValue(Vec2 position, uint32 axis) noexcept {
    return axis == 0 ? position.x : position.y;
}

bool IsInsideAxes(Span<const AnimationBlendAxis> axes, Vec2 position) noexcept {
    // 비교 방향 덕분에 NaN도 걸린다.
    for (uint32 axis = 0; axis < axes.Size(); ++axis) {
        const float value = AxisValue(position, axis);
        if (!(value >= axes[axis].min && value <= axes[axis].max)) {
            return false;
        }
    }

    return axes.Size() == AnimationBlendMaxAxes || position.y == 0.0f;
}

// 축 값이 모두 가깝거나, 범위로 나눈 좌표가 모두 가까우면 같은 위치다. 앞의 것은 UE와 같고, 뒤의
// 것은 범위가 아주 넓은 축에서 두께가 없는 삼각형을 막는다.
bool IsSamePosition(Span<const AnimationBlendAxis> axes, Vec2 left, Vec2 right) noexcept {
    bool nearInValue = true;
    bool nearInRange = true;
    for (uint32 axis = 0; axis < axes.Size(); ++axis) {
        const double difference = math::Abs(static_cast<double>(AxisValue(left, axis)) -
                                            static_cast<double>(AxisValue(right, axis)));
        const double range =
            static_cast<double>(axes[axis].max) - static_cast<double>(axes[axis].min);
        nearInValue =
            nearInValue && difference <= static_cast<double>(AnimationBlendSamePositionTolerance);
        nearInRange = nearInRange && difference <= AnimationBlendNormalizedTolerance * range;
    }

    return nearInValue || nearInRange;
}

Result<void> CheckSamples(const AnimationBlend& blend, Span<ClipFacts> clips,
                          AnimationBlendDiagnostic* failure) noexcept {
    if (blend.samples.IsEmpty()) {
        return Invalid(failure, Issue::NoSamples);
    }

    if (blend.samples.Size() > AnimationBlendMaxSamples) {
        return Invalid(failure, Issue::TooManySamples);
    }

    const Span<const AnimationBlendAxis> axes = blend.axes.View();
    for (uint32 index = 0; index < blend.samples.Size(); ++index) {
        const AnimationBlendSample& sample = blend.samples[index];
        if (sample.clip >= clips.Size()) {
            return Invalid(failure, Issue::SampleClip, index);
        }

        ClipFacts& clip = clips[sample.clip];
        clip.used = true;
        if (!IsInsideAxes(axes, sample.position)) {
            return Invalid(failure, Issue::SamplePosition, index);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (IsSamePosition(axes, sample.position, blend.samples[earlier].position)) {
                return Invalid(failure, Issue::DuplicatePosition, index, earlier);
            }
        }

        if (!math::IsFinite(sample.rateScale) || sample.rateScale == 0.0f) {
            return Invalid(failure, Issue::SampleRate, index);
        }

        if (sample.useSingleFrame &&
            !(sample.singleFrameTime >= 0.0f && static_cast<double>(sample.singleFrameTime) <=
                                                    clip.length + AnimationBlendTimeTolerance)) {
            return Invalid(failure, Issue::SampleFrameTime, index);
        }
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (!clips[index].used) {
            return Invalid(failure, Issue::UnusedClip, index);
        }
    }

    return Result<void>::Success();
}

// rateAxis가 없는 축이거나 감싸는 축이면 거짓이다. 감싸는 축의 값은 속도가 아니다.
bool IsUsableRateAxis(const AnimationBlend& blend) noexcept {
    switch (blend.rateAxis) {
    case AnimationBlendRateAxis::None:
        return true;
    case AnimationBlendRateAxis::First:
        return !blend.axes[0].wrapInput;
    case AnimationBlendRateAxis::Second:
        return blend.axes.Size() == AnimationBlendMaxAxes && !blend.axes[1].wrapInput;
    }

    return false;
}

Result<void> CheckBoneSpeeds(const AnimationBlend& blend, const Skeleton& skeleton,
                             AnimationBlendDiagnostic* failure) noexcept {
    const Array<AnimationBlendBoneSpeed>& speeds = blend.boneWeightSpeeds;
    for (uint32 index = 0; index < speeds.Size(); ++index) {
        if (!animation_detail::IsUsableName(speeds[index].bone) ||
            !IsFiniteAndNotNegative(speeds[index].speed)) {
            return Invalid(failure, Issue::BoneWeightSpeed, index);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (speeds[earlier].bone == speeds[index].bone) {
                return Invalid(failure, Issue::BoneWeightSpeed, index, earlier);
            }
        }
    }

    if (!blend.boneProfile.IsNone() &&
        (!speeds.IsEmpty() ||
         animation_detail::FindBlendProfile(skeleton, blend.boneProfile) == nullptr)) {
        return Invalid(failure, Issue::BoneProfile);
    }

    // 쓰이지 않는 속도를 남겨 두면 프로필을 빠뜨린 것을 알 수 없다.
    if (!IsFiniteAndNotNegative(blend.boneProfileSpeed) ||
        (blend.boneProfile.IsNone() && blend.boneProfileSpeed != 0.0f)) {
        return Invalid(failure, Issue::BoneProfileSpeed);
    }

    return Result<void>::Success();
}

Result<void> CheckSettings(const AnimationBlend& blend, const Skeleton& skeleton,
                           AnimationBlendDiagnostic* failure) noexcept {
    if (static_cast<uint32>(blend.diagonal) >= AnimationBlendDiagonalCount) {
        return Invalid(failure, Issue::Diagonal);
    }

    if (!IsUsableRateAxis(blend)) {
        return Invalid(failure, Issue::RateAxis);
    }

    if (!IsFiniteAndNotNegative(blend.weightSpeed)) {
        return Invalid(failure, Issue::WeightSpeed);
    }

    if (auto checked = CheckBoneSpeeds(blend, skeleton, failure); !checked) {
        return checked;
    }

    return static_cast<uint32>(blend.eventMode) < AnimationBlendEventModeCount
               ? Result<void>::Success()
               : Invalid(failure, Issue::EventMode);
}

} // namespace animation_blend_validation

Result<void> ValidateAnimationBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const AnimationBlend& blend,
                                    AnimationBlendDiagnostic* failure) noexcept {
    using namespace animation_blend_validation;
    const ObjectHandle skeletonHandle = blend.skeleton.Handle();
    if (skeletonHandle.IsNull()) {
        return Missing(failure, ErrorCode::InvalidArgument, Issue::MissingSkeleton);
    }

    auto borrowed = registry.Resolve<Skeleton>(access, skeletonHandle);
    if (!borrowed) {
        return Missing(failure, borrowed.Error(), Issue::MissingSkeleton);
    }

    auto skeleton = borrowed.Value().Get();
    if (!skeleton) {
        return Missing(failure, skeleton.Error(), Issue::MissingSkeleton);
    }

    if (auto checked = CheckAxes(blend, failure); !checked) {
        return checked;
    }

    Array<ClipFacts> clips(blend.clips.GetAllocator());
    if (auto collected = CollectClips(registry, access, blend, clips, failure); !collected) {
        return collected;
    }

    if (auto checked = CheckSamples(blend, clips.View(), failure); !checked) {
        return checked;
    }

    return CheckSettings(blend, *skeleton.Value(), failure);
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
