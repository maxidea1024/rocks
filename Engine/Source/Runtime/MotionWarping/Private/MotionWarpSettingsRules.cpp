#include <Animation/AnimationClip.h>
#include <Animation/ClipEventSettingsRule.h>
#include <Animation/Skeleton.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarping/MotionWarpSettingsProblem.h>
#include <MotionWarping/MotionWarpingModule.h>
#include <MotionWarping/RootMotionScaleEventSettings.generated.h>

// 구간 설정의 규칙이다(Docs/Design/MotionWarping 2.1절 "검증").
namespace rocks {
namespace motion_warp_settings_rules {

// 커브의 마지막 값이 1에서 이만큼 벗어나도 받는다.
constexpr float CurveEndTolerance = 1.0e-4f;

// 0 이상이고 유한한지다(NaN도 걸린다).
bool IsLimit(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool HasBone(const Skeleton& skeleton, Name bone) noexcept {
    if (FindBoneIndex(skeleton.bones, bone) != NoParentBone) {
        return true;
    }

    for (const VirtualBone& candidate : skeleton.virtualBones) {
        if (candidate.name == bone) {
            return true;
        }
    }

    return false;
}

const char* CheckPoint(const MotionWarpEventSettings& settings, const Skeleton* skeleton) noexcept {
    switch (settings.pointSource) {
    case MotionWarpPointSource::None:
        return nullptr;
    case MotionWarpPointSource::Fixed:
        return settings.pointTransform.IsValid()
                   ? nullptr
                   : "the warp point transform is not finite or its rotation is not normalized";
    case MotionWarpPointSource::Bone:
        if (settings.pointBone.IsNone()) {
            return "the warp point bone is empty";
        }

        return skeleton == nullptr || HasBone(*skeleton, settings.pointBone)
                   ? nullptr
                   : "the skeleton does not have the warp point bone";
    }

    return "the warp point provider is unknown";
}

const char* CheckTranslation(const MotionWarpEventSettings& settings) noexcept {
    if (!IsLimit(settings.maxSpeedRatio)) {
        return "the maximum speed ratio is negative or not finite";
    }

    if (static_cast<uint32>(settings.addedTranslationEasing) >= BlendEasingCount) {
        return "the added translation easing is unknown";
    }

    if (!settings.warpTranslation || settings.addedTranslationEasing != BlendEasing::Custom) {
        return nullptr;
    }

    const Span<const TangentCurveKey> keys = settings.addedTranslationCurve.Keys();
    if (keys.IsEmpty()) {
        return "the added translation curve has no keys";
    }

    if (!(math::Abs(keys[keys.Size() - 1].value - 1.0f) <= CurveEndTolerance)) {
        return "the added translation curve does not end at 1";
    }

    // 처음부터 1이면 구간에 들어서는 순간 거리를 다 옮긴다.
    return keys[0].value < 1.0f - CurveEndTolerance
               ? nullptr
               : "the added translation curve starts at 1 or above";
}

const char* CheckRotation(const MotionWarpEventSettings& settings) noexcept {
    if (!(settings.rotationTimeRatio > 0.0f && settings.rotationTimeRatio <= 1.0f)) {
        return "the rotation time ratio is not above 0 and at most 1";
    }

    if (!IsLimit(settings.maxRotationRate)) {
        return "the maximum rotation rate is negative or not finite";
    }

    if (!settings.rotationOffset.IsFinite()) {
        return "the rotation offset is not finite";
    }

    if (static_cast<uint32>(settings.rotationType) >
        static_cast<uint32>(MotionWarpRotationType::Facing)) {
        return "the rotation type is unknown";
    }

    switch (settings.rotationMethod) {
    case MotionWarpRotationMethod::Slerp:
    case MotionWarpRotationMethod::Scale:
        return nullptr;
    case MotionWarpRotationMethod::ClampedSlerp:
    case MotionWarpRotationMethod::ConstantRate:
        return !settings.warpRotation || settings.maxRotationRate > 0.0f
                   ? nullptr
                   : "the rotation method needs a maximum rotation rate above 0";
    }

    return "the rotation method is unknown";
}

// 길이가 없는 이벤트는 구간이 아니다. 설정이 있어도 아무 일도 하지 않는다.
const char* CheckLength(const ClipEvent& event) noexcept {
    return event.duration > 0.0f ? nullptr : "the event has no length";
}

const char* CheckWarp(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    const MotionWarpEventSettings& settings = *event.settings.GetAs<MotionWarpEventSettings>();
    const char* const problem = FindMotionWarpSettingsProblem(settings, skeleton);
    return problem != nullptr ? problem : CheckLength(event);
}

const char* CheckScale(const ClipEvent& event, const Skeleton* skeleton) noexcept {
    (void)skeleton;
    if (const char* issue = CheckLength(event)) {
        return issue;
    }

    return FindMotionWarpSettingsProblem(*event.settings.GetAs<RootMotionScaleEventSettings>());
}

} // namespace motion_warp_settings_rules

const char* FindMotionWarpSettingsProblem(const MotionWarpEventSettings& settings,
                                          const Skeleton* skeleton) noexcept {
    if (settings.target.IsNone()) {
        return "the warp target name is empty";
    }

    if (const char* problem = motion_warp_settings_rules::CheckPoint(settings, skeleton)) {
        return problem;
    }

    const char* const translation = motion_warp_settings_rules::CheckTranslation(settings);
    return translation != nullptr ? translation
                                  : motion_warp_settings_rules::CheckRotation(settings);
}

const char* FindMotionWarpSettingsProblem(const RootMotionScaleEventSettings& settings) noexcept {
    return settings.scale.IsFinite() ? nullptr : "the root motion scale is not finite";
}

Result<void> RegisterMotionWarpSettingsRules() noexcept {
    if (auto added = RegisterClipEventSettingsRule(TypeIdOf<MotionWarpEventSettings>(),
                                                   &motion_warp_settings_rules::CheckWarp);
        !added) {
        return added;
    }

    auto added = RegisterClipEventSettingsRule(TypeIdOf<RootMotionScaleEventSettings>(),
                                               &motion_warp_settings_rules::CheckScale);
    if (!added) {
        (void)UnregisterClipEventSettingsRule(TypeIdOf<MotionWarpEventSettings>());
    }

    return added;
}

void UnregisterMotionWarpSettingsRules() noexcept {
    (void)UnregisterClipEventSettingsRule(TypeIdOf<RootMotionScaleEventSettings>());
    (void)UnregisterClipEventSettingsRule(TypeIdOf<MotionWarpEventSettings>());
}

} // namespace rocks
