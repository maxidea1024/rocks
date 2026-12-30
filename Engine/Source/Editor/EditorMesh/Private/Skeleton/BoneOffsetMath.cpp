#include "BoneOffsetMath.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace bone_offset_math_file {

namespace {

// 자세는 float이라 셈한 값에 이만큼의 오차가 남는다.
constexpr double LocationTolerance = 1.0e-5;
constexpr double RotationTolerance = 1.0e-6;
constexpr double ScaleTolerance = 1.0e-6;

double SignOf(double value) noexcept {
    return value < 0.0 ? -1.0 : 1.0;
}

} // namespace

} // namespace bone_offset_math_file

using namespace bone_offset_math_file;

Quatd MirrorTurn(const Quatd& turn, const Vec3d& scale) noexcept {
    // 거울 M을 거친 회전 M·R·M은 축이 det(M)·M만큼 바뀐 회전이다.
    const Vec3d signs(SignOf(scale.x), SignOf(scale.y), SignOf(scale.z));
    const double mirror = signs.x * signs.y * signs.z;
    return Quatd(turn.x * mirror * signs.x, turn.y * mirror * signs.y, turn.z * mirror * signs.z,
                 turn.w);
}

bool IsOffsetRowIdentity(const Transform& offset, ui::TransformRow row) noexcept {
    switch (row) {
    case ui::TransformRow::Location:
        return offset.translation.Equals(Vec3d(), LocationTolerance);
    case ui::TransformRow::Rotation:
        // q와 -q는 같은 회전이다.
        return Vec3d(offset.rotation.x, offset.rotation.y, offset.rotation.z)
            .Equals(Vec3d(), RotationTolerance);
    case ui::TransformRow::Scale:
        return offset.scale.Equals(Vec3d::One(), ScaleTolerance);
    case ui::TransformRow::Count:
        break;
    }

    return true;
}

void ResetOffsetRow(Transform& offset, ui::TransformRow row) noexcept {
    switch (row) {
    case ui::TransformRow::Location:
        offset.translation = Vec3d();
        return;
    case ui::TransformRow::Rotation:
        offset.rotation = Quatd::Identity();
        return;
    case ui::TransformRow::Scale:
        offset.scale = Vec3d::One();
        return;
    case ui::TransformRow::Count:
        return;
    }
}

bool SnapOffset(Transform& offset) noexcept {
    bool identity = true;
    for (uint32 index = 0; index < ui::TransformRowCount; ++index) {
        const auto row = static_cast<ui::TransformRow>(index);
        if (IsOffsetRowIdentity(offset, row)) {
            ResetOffsetRow(offset, row);
        } else {
            identity = false;
        }
    }

    return identity;
}

} // namespace rocks::editor
