#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <IkRig/BodyMoverIkSettings.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/FullBodyIkTuning.h>
#include <IkRig/LimbIkSettings.h>
#include <IkRig/PoleIkSettings.h>
#include <IkRig/SetTransformIkSettings.h>
#include <IkRig/StretchLimbIkSettings.h>

// 설정에 든 실수 값을 하나씩 도는 함수다. 검사(편집기에 칸을 알린다)와 연결(쓸 수 있는지만 본다)이
// 같은 목록을 쓴다. 설정에 실수 칸을 더하면 여기에도 더한다.
//
//   ForEachValue(settings, [&](const char* name, const auto& value) noexcept { ... });
//
// value는 float이거나 Vec3다. 목록(goals, bones)의 항목은 돌지 않는다. 항목의 함수를 따로 부른다.
namespace rocks::ik_detail {

template <class Fn>
void ForEachValue(const LimbIkSettings& settings, Fn&& fn) noexcept {
    const LimbIkOptions& options = settings.options;
    fn("settings.options.reachPrecision", options.reachPrecision);
    fn("settings.options.minRotationAngle", options.minRotationAngle);
    fn("settings.options.pullDistribution", options.pullDistribution);
    fn("settings.options.reachStepAlpha", options.reachStepAlpha);
}

template <class Fn>
void ForEachValue(const StretchLimbIkSettings& settings, Fn&& fn) noexcept {
    fn("settings.maxStretchDistance", settings.maxStretchDistance);
    fn("settings.stretchStartPercent", settings.stretchStartPercent);
    fn("settings.endRotationAlpha", settings.endRotationAlpha);
    fn("settings.squashStrength", settings.squashStrength);
}

template <class Fn>
void ForEachValue(const StretchLimbIkBone& bone, Fn&& fn) noexcept {
    fn("squashDirection", bone.squashDirection);
}

template <class Fn>
void ForEachValue(const PoleIkSettings& settings, Fn&& fn) noexcept {
    fn("settings.alpha", settings.alpha);
}

template <class Fn>
void ForEachValue(const BodyMoverIkSettings& settings, Fn&& fn) noexcept {
    fn("settings.positionAlpha", settings.positionAlpha);
    fn("settings.positionPositive", settings.positionPositive);
    fn("settings.positionNegative", settings.positionNegative);
    fn("settings.rotationAlpha", settings.rotationAlpha);
    fn("settings.rotationAxisAlpha", settings.rotationAxisAlpha);
}

template <class Fn>
void ForEachValue(const BodyMoverIkGoal& goal, Fn&& fn) noexcept {
    fn("influence", goal.influence);
}

template <class Fn>
void ForEachValue(const SetTransformIkSettings& settings, Fn&& fn) noexcept {
    fn("settings.positionAlpha", settings.positionAlpha);
    fn("settings.rotationAlpha", settings.rotationAlpha);
    fn("settings.alpha", settings.alpha);
}

// 전신 풀이의 정도다. 설정(FullBodyIkSettings)과 FullBodyIkTuning이 같은 칸을 갖는다.
template <class Tuning, class Fn>
void ForEachTuningValue(const Tuning& settings, Fn&& fn) noexcept {
    const FullBodyIkRootPrePull& pull = settings.rootPrePull;
    fn("settings.massMultiplier", settings.massMultiplier);
    fn("settings.rootPrePull.positionAlpha", pull.positionAlpha);
    fn("settings.rootPrePull.positionAxisAlpha", pull.positionAxisAlpha);
    fn("settings.rootPrePull.rotationAlpha", pull.rotationAlpha);
    fn("settings.rootPrePull.rotationAxisAlpha", pull.rotationAxisAlpha);
    fn("settings.pullChainAlpha", settings.pullChainAlpha);
    fn("settings.maxAngle", settings.maxAngle);
    fn("settings.overRelaxation", settings.overRelaxation);
}

template <class Fn>
void ForEachValue(const FullBodyIkSettings& settings, Fn&& fn) noexcept {
    ForEachTuningValue(settings, fn);
}

template <class Fn>
void ForEachValue(const FullBodyIkTuning& tuning, Fn&& fn) noexcept {
    ForEachTuningValue(tuning, fn);
}

template <class Fn>
void ForEachValue(const FullBodyIkGoal& goal, Fn&& fn) noexcept {
    fn("strengthAlpha", goal.strengthAlpha);
    fn("pullChainAlpha", goal.pullChainAlpha);
    fn("pinRotation", goal.pinRotation);
}

template <class Fn>
void ForEachValue(const FullBodyIkBone& bone, Fn&& fn) noexcept {
    fn("rotationStiffness", bone.rotationStiffness);
    fn("positionStiffness", bone.positionStiffness);
    fn("limitX.minimum", bone.limitX.minimum);
    fn("limitX.maximum", bone.limitX.maximum);
    fn("limitY.minimum", bone.limitY.minimum);
    fn("limitY.maximum", bone.limitY.maximum);
    fn("limitZ.minimum", bone.limitZ.minimum);
    fn("limitZ.maximum", bone.limitZ.maximum);
    fn("preferredAngles", bone.preferredAngles);
}

inline bool IsFiniteValue(float value) noexcept {
    return math::IsFinite(value);
}

inline bool IsFiniteValue(const Vec3& value) noexcept {
    return value.IsFinite();
}

// 값이 모두 유한한지 본다. 목록의 항목은 따로 본다.
template <class Settings>
bool IsFiniteSetting(const Settings& settings) noexcept {
    bool isFinite = true;
    ForEachValue(settings, [&](const char*, const auto& value) noexcept {
        isFinite = isFinite && IsFiniteValue(value);
    });
    return isFinite;
}

} // namespace rocks::ik_detail
