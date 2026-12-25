#include "AttenuationArea.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <World/Primitives/ShapeLineList.h>

namespace rocks::engine_audio_detail {

AudioAttenuationArea AttenuationAreaOf(const SoundAttenuation& attenuation) noexcept {
    AudioAttenuationArea area;
    area.shape = attenuation.shape;
    area.extents = attenuation.shapeExtents;
    area.falloffDistance = attenuation.distance.falloffDistance;
    area.coneOffset = attenuation.coneOffset;
    area.coneSphereRadius = attenuation.coneSphereRadius;
    area.coneSphereFalloffDistance = attenuation.coneSphereFalloffDistance;
    return area;
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

// UE FAudioComponentVisualizer의 두 색이다.
constexpr Color SelectedOuterColor = Color(255, 153, 0);
constexpr Color SelectedInnerColor = Color(216, 130, 0);
constexpr int32 CapsuleSides = 25;

void AppendAttenuationSphere(ShapeLineList& lines, const Vec3d& center, const ShapeAxes& axes,
                             double radius, double falloff) noexcept {
    if (falloff > 0.0) {
        lines.AddSphere(center, axes, radius + falloff, SelectedOuterColor);
    }

    // 반경이 0이면(감쇠가 중심에서 바로 시작한다) 안쪽 모양은 점이라 그리지 않는다.
    if (radius > 0.0) {
        lines.AddSphere(center, axes, radius,
                        falloff > 0.0 ? SelectedInnerColor : SelectedOuterColor);
    }
}

} // namespace

void AppendAttenuationArea(ShapeLineList& lines, const AudioAttenuationArea& area,
                           const Vec3d& position, const Quatd& rotation) noexcept {
    const ShapeAxes axes = ShapeAxes::FromRotation(rotation);
    const Vec3d extents(area.extents.x, area.extents.y, area.extents.z);
    const double falloff = area.falloffDistance;
    const Color inner = falloff > 0.0 ? SelectedInnerColor : SelectedOuterColor;
    switch (area.shape) {
    case SoundAttenuationShape::Sphere:
        // UE처럼 구는 회전을 따르지 않는다. 소리가 돌아도 원이 흔들려 보이지 않는다.
        AppendAttenuationSphere(lines, position, ShapeAxes{}, extents.x, falloff);
        break;
    case SoundAttenuationShape::Box: {
        Transform place;
        place.translation = position;
        place.rotation = rotation;
        const Mat4d toWorld = place.ToMatrix();
        if (falloff > 0.0) {
            lines.AddBox(toWorld, extents + Vec3d(falloff, falloff, falloff), SelectedOuterColor);
        }

        lines.AddBox(toWorld, extents, inner);
        break;
    }
    case SoundAttenuationShape::Capsule:
        // extents.x가 반 높이, extents.y가 반경이다.
        if (falloff > 0.0) {
            lines.AddCapsule(position, axes, extents.y + falloff, extents.x + falloff,
                             SelectedOuterColor, 0.0f, CapsuleSides);
        }

        lines.AddCapsule(position, axes, extents.y, extents.x, inner, 0.0f, CapsuleSides);
        break;
    case SoundAttenuationShape::Cone: {
        // extents는 길이, 안쪽 반각, 바깥까지 더 벌어지는 각이다.
        const Vec3d origin = position - axes.x * static_cast<double>(area.coneOffset);
        const double length = extents.x + area.coneOffset;
        const bool twoCones = falloff > 0.0 || extents.z > 0.0;
        if (twoCones) {
            lines.AddCappedCone(origin, axes, length + falloff, extents.y + extents.z,
                                SelectedOuterColor);
        }

        lines.AddCappedCone(origin, axes, length, extents.y,
                            twoCones ? SelectedInnerColor : SelectedOuterColor);
        if (area.coneSphereRadius > 0.0f) {
            AppendAttenuationSphere(lines, origin, axes, area.coneSphereRadius,
                                    area.coneSphereFalloffDistance);
        }

        break;
    }
    }
}

#endif

} // namespace rocks::engine_audio_detail
