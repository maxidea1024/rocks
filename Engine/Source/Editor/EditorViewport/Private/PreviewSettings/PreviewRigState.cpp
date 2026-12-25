#include <EditorViewport/PreviewRigState.h>

#include <Core/Math/MathUtility.h>
#include <EditorViewport/AssetPreviewSettings.h>

namespace rocks::editor {

namespace {

constexpr double RigFullTurnDegrees = 360.0;
constexpr double RigHalfTurnDegrees = 180.0;
constexpr double RigRightAngleDegrees = 90.0;

bool IsSameRigAngle(double left, double right) noexcept {
    return static_cast<float>(left) == static_cast<float>(right);
}

} // namespace

PreviewRigState NormalizePreviewRig(const PreviewRigState& rig) noexcept {
    PreviewRigState normal = rig;
    normal.lightPitch = math::Clamp(rig.lightPitch, -RigRightAngleDegrees, RigRightAngleDegrees);
    normal.lightYaw = math::Fmod(rig.lightYaw, RigFullTurnDegrees);
    if (normal.lightYaw > RigHalfTurnDegrees) {
        normal.lightYaw -= RigFullTurnDegrees;
    } else if (normal.lightYaw <= -RigHalfTurnDegrees) {
        normal.lightYaw += RigFullTurnDegrees;
    }

    normal.skyRotation = math::Fmod(rig.skyRotation, RigFullTurnDegrees);
    if (normal.skyRotation < 0.0) {
        normal.skyRotation += RigFullTurnDegrees;
    }

    return normal;
}

PreviewRigState PreviewRigOf(const AssetPreviewProfile& profile) noexcept {
    return NormalizePreviewRig({.lightPitch = static_cast<double>(profile.directionalLightPitch),
                                .lightYaw = static_cast<double>(profile.directionalLightYaw),
                                .skyRotation = static_cast<double>(profile.skyRotation),
                                .showEnvironment = profile.showEnvironment,
                                .showFloor = profile.showFloor,
                                .postProcessing = profile.postProcessing});
}

bool IsSamePreviewRig(const PreviewRigState& left, const PreviewRigState& right) noexcept {
    return IsSameRigAngle(left.lightPitch, right.lightPitch) &&
           IsSameRigAngle(left.lightYaw, right.lightYaw) &&
           IsSameRigAngle(left.skyRotation, right.skyRotation) &&
           left.showEnvironment == right.showEnvironment && left.showFloor == right.showFloor &&
           left.postProcessing == right.postProcessing;
}

} // namespace rocks::editor
