// 메시를 변환으로 옮긴다(Docs/Design/DynamicMesh 6.3절).
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshOverlay.h>
#include <DynamicMesh/MeshTransform.h>

namespace rocks {
namespace {

// 길이를 1로 맞춘다. 길이가 0이거나 너무 크면 fallback이다.
Vec3d UnitOr(const Vec3d& value, const Vec3d& fallback) noexcept {
    const double length = value.Length();
    const Vec3d unit = value * (1.0 / length);
    return math::IsFinite(length) && unit.IsFinite() ? unit : fallback;
}

// 위치를 옮기는 함수 point, 법선을 옮기는 함수 normal, 접선을 옮기는 함수 tangent로 메시를 바꾼다.
// 뒤의 둘은 길이를 맞추지 않은 값을 준다. rotate는 그 값이 사라졌을 때 쓸 방향을 준다.
template <typename Point, typename Normal, typename Tangent, typename Rotate>
Result<void> MoveMesh(DynamicMesh& mesh, bool mirrored, Point&& point, Normal&& normal,
                      Tangent&& tangent, Rotate&& rotate) noexcept {
    // 바꾸기 전에 모두 옮길 수 있는지 본다.
    for (const uint32 vertex : mesh.Vertices()) {
        const Result<Vec3d> moved = point(mesh.Position(vertex));
        if (!moved || !moved.Value().IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // morph의 차이는 위치처럼 배율과 회전을 받는다. 접선과 같다.
    MeshAttributes& attributes = mesh.Attributes();
    for (uint32 index = 0; index < attributes.MorphLayerCount(); ++index) {
        for (const uint32 vertex : mesh.Vertices()) {
            if (!Vec3(tangent(Vec3d(attributes.MorphLayer(index)->Get(vertex)))).IsFinite()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 위에서 확인했으므로 아래의 쓰기는 거부되지 않는다.
    for (const uint32 vertex : mesh.Vertices()) {
        (void)mesh.SetPosition(vertex, point(mesh.Position(vertex)).Value());
    }

    for (uint32 index = 0; index < attributes.MorphLayerCount(); ++index) {
        MeshMorphLayer& morph = *attributes.MorphLayer(index);
        for (const uint32 vertex : mesh.Vertices()) {
            (void)morph.Set(vertex, Vec3(tangent(Vec3d(morph.Get(vertex)))));
        }
    }

    if (MeshNormalOverlay* const normals = attributes.Normals()) {
        for (const uint32 element : normals->Elements()) {
            const Vec3d value(normals->GetValue(element));
            (void)normals->SetValue(element, Vec3(UnitOr(normal(value), rotate(value))));
        }
    }

    if (MeshTangentOverlay* const tangents = attributes.Tangents()) {
        for (const uint32 element : tangents->Elements()) {
            const Vec4 before = tangents->GetValue(element);
            const Vec3d value(before.x, before.y, before.z);
            const Vec3 after(UnitOr(tangent(value), rotate(value)));
            (void)tangents->SetValue(
                element, Vec4(after.x, after.y, after.z, mirrored ? -before.w : before.w));
        }
    }

    if (mirrored) {
        mesh.ReverseOrientation();
    }

    return Result<void>::Success();
}

bool IsMirrored(const Vec3d& scale) noexcept {
    return ((scale.x < 0.0) != (scale.y < 0.0)) != (scale.z < 0.0);
}

} // namespace

Result<void> TransformMesh(DynamicMesh& mesh, const Transform& transform) noexcept {
    if (!transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec3d& scale = transform.scale;
    const bool mirrored = IsMirrored(scale);
    // 법선은 배율로 나누어야 옮긴 면에 수직이다. 모든 축에 배율의 곱을 곱해 0으로 나누지 않는다.
    // 곱이 음수면 방향이 뒤집히므로 되돌린다.
    const double sign = mirrored ? -1.0 : 1.0;
    const Vec3d normalScale(scale.y * scale.z * sign, scale.x * scale.z * sign,
                            scale.x * scale.y * sign);
    const auto rotate = [&](const Vec3d& value) noexcept {
        return transform.TransformDirection(value);
    };
    return MoveMesh(
        mesh, mirrored,
        [&](const Vec3d& value) noexcept {
            return Result<Vec3d>::Success(transform.TransformPoint(value));
        },
        [&](const Vec3d& value) noexcept {
            return rotate(
                Vec3d(value.x * normalScale.x, value.y * normalScale.y, value.z * normalScale.z));
        },
        [&](const Vec3d& value) noexcept { return transform.TransformVector(value); }, rotate);
}

Result<void> InverseTransformMesh(DynamicMesh& mesh, const Transform& transform) noexcept {
    const Vec3d& scale = transform.scale;
    if (!transform.IsValid() || !transform.TryInverseTransformVector(Vec3d(1.0, 1.0, 1.0))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 배율이 0이 아님을 위에서 보았다.
    const auto unscale = [&](const Vec3d& value) noexcept {
        return transform.TryInverseTransformVector(value).Value();
    };
    return MoveMesh(
        mesh, IsMirrored(scale),
        [&](const Vec3d& value) noexcept { return transform.TryInverseTransformPoint(value); },
        [&](const Vec3d& value) noexcept {
            const Vec3d inverse = unscale(value);
            return Vec3d(inverse.x * scale.x * scale.x, inverse.y * scale.y * scale.y,
                         inverse.z * scale.z * scale.z);
        },
        unscale, unscale);
}

} // namespace rocks
