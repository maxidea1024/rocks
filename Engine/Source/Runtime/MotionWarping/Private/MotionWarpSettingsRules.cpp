#include "MotionWarpPaceShare.h"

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

// 빠르기 하나가 어긴 규칙의 문장이다. 어느 빠르기인지 적는다.
struct PaceProblems {
    const char* unknownSource;
    const char* unknownEasing;
    const char* ratios;
    const char* noKeys;
    const char* curveEnd;
    const char* curveStart;
};

constexpr PaceProblems TranslationPaceProblems = {
    "the source of the translation pace is unknown",
    "the easing of the translation pace is unknown",
    "the ratios of the translation pace are not in order between 0 and 1",
    "the curve of the translation pace has no keys",
    "the curve of the translation pace does not end at 1",
    "the curve of the translation pace starts at 1 or above"};
constexpr PaceProblems SidewaysPaceProblems = {
    "the source of the sideways pace is unknown",
    "the easing of the sideways pace is unknown",
    "the ratios of the sideways pace are not in order between 0 and 1",
    "the curve of the sideways pace has no keys",
    "the curve of the sideways pace does not end at 1",
    "the curve of the sideways pace starts at 1 or above"};
constexpr PaceProblems RotationPaceProblems = {
    "the source of the rotation pace is unknown",
    "the easing of the rotation pace is unknown",
    "the ratios of the rotation pace are not in order between 0 and 1",
    "the curve of the rotation pace has no keys",
    "the curve of the rotation pace does not end at 1",
    "the curve of the rotation pace starts at 1 or above"};

// isUsed가 거짓이면 커브는 보지 않는다.
const char* CheckPace(const MotionWarpPace& pace, bool isUsed,
                      const PaceProblems& problems) noexcept {
    if (static_cast<uint32>(pace.source) > static_cast<uint32>(MotionWarpPaceSource::None)) {
        return problems.unknownSource;
    }

    if (static_cast<uint32>(pace.easing) >= BlendEasingCount) {
        return problems.unknownEasing;
    }

    if (!(pace.startRatio >= 0.0f && pace.startRatio <= pace.endRatio && pace.endRatio <= 1.0f)) {
        return problems.ratios;
    }

    const bool usesEasing = pace.source == MotionWarpPaceSource::Easing ||
                            pace.source == MotionWarpPaceSource::Automatic;
    if (!isUsed || !usesEasing || pace.easing != BlendEasing::Custom) {
        return nullptr;
    }

    const Span<const TangentCurveKey> keys = pace.curve.Keys();
    if (keys.IsEmpty()) {
        return problems.noKeys;
    }

    if (!(math::Abs(keys[keys.Size() - 1].value - 1.0f) <= CurveEndTolerance)) {
        return problems.curveEnd;
    }

    // 처음부터 1이면 고치기 시작하는 순간 다 옮긴다.
    return keys[0].value < 1.0f - CurveEndTolerance ? nullptr : problems.curveStart;
}

const char* CheckTranslation(const MotionWarpEventSettings& settings) noexcept {
    if (!IsLimit(settings.maxSpeedRatio)) {
        return "the maximum speed ratio is negative or not finite";
    }

    const bool usesSideways = settings.warpTranslation && settings.separatesSideways;
    if (const char* problem = CheckPace(settings.translationPace, settings.warpTranslation,
                                        TranslationPaceProblems)) {
        return problem;
    }

    if (const char* problem =
            CheckPace(settings.sidewaysPace, usesSideways, SidewaysPaceProblems)) {
        return problem;
    }

    const bool isCorrected =
        settings.translationPace.source != MotionWarpPaceSource::None ||
        (usesSideways && settings.sidewaysPace.source != MotionWarpPaceSource::None);
    return !settings.warpTranslation || isCorrected
               ? nullptr
               : "the translation is warped but its pace is None";
}

const char* CheckSteering(const MotionWarpEventSettings& settings) noexcept {
    if (!IsLimit(settings.turnSmoothingMs)) {
        return "the turn smoothing time is negative or not finite";
    }

    if (!(settings.maxTurnAngle > 0.0f && settings.maxTurnAngle <= 180.0f)) {
        return "the maximum turn angle is not above 0 and at most 180";
    }

    if (!settings.turnsTowardMovement) {
        return nullptr;
    }

    if (!settings.warpTranslation || !settings.warpRotation) {
        return "turning toward the movement needs both the translation and the rotation warped";
    }

    return UsesRotationPace(settings)
               ? nullptr
               : "turning toward the movement needs the Slerp or the clamped Slerp method";
}

const char* CheckRotation(const MotionWarpEventSettings& settings) noexcept {
    const bool usesPace = settings.warpRotation && UsesRotationPace(settings);
    if (const char* problem = CheckPace(settings.rotationPace, usesPace, RotationPaceProblems)) {
        return problem;
    }

    if (usesPace && settings.rotationPace.source == MotionWarpPaceSource::None) {
        return "the rotation is warped but its pace is None";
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

    if (settings.warpRotation &&
        settings.rotationMethod == MotionWarpRotationMethod::ClampedSlerp &&
        settings.rotationPace.startRatio >= 1.0f) {
        return "the clamped rotation starts at the end of the window and has no time to turn";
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

    if (const char* problem = motion_warp_settings_rules::CheckTranslation(settings)) {
        return problem;
    }

    const char* const rotation = motion_warp_settings_rules::CheckRotation(settings);
    return rotation != nullptr ? rotation : motion_warp_settings_rules::CheckSteering(settings);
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
