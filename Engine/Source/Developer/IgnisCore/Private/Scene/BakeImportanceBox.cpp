#include "BakeImportanceBox.h"

namespace rocks::ignis {

namespace BakeImportanceBox_cpp {

// 자동으로 만든 범위를 넓히는 길이(cm)다(UE BaseLightmass.ini AutomaticImportanceVolumeExpandBy).
constexpr double AutomaticExpansion = 500.0;
// 자동으로 만든 범위의 크기 상한(cm)이다(UE MinimumImportanceVolumeExtentWithoutWarning).
constexpr double MaximumAutomaticExtent = 10000.0;

Vec3d Spread(double value) noexcept {
    return Vec3d(value, value, value);
}

void AddAround(BakeBox& box, const Vec3d& center, const Vec3d& extent) noexcept {
    box.Add(center - extent);
    box.Add(center + extent);
}

void AddShape(BakeBox& box, const VolumeShape& shape) noexcept {
    switch (shape.kind) {
    case VolumeShapeKind::Box: {
        const Vec3d x = shape.rotation.RotateVector(Vec3d(shape.boxHalfExtent.x, 0.0, 0.0));
        const Vec3d y = shape.rotation.RotateVector(Vec3d(0.0, shape.boxHalfExtent.y, 0.0));
        const Vec3d z = shape.rotation.RotateVector(Vec3d(0.0, 0.0, shape.boxHalfExtent.z));
        const Vec3d extent(math::Abs(x.x) + math::Abs(y.x) + math::Abs(z.x),
                           math::Abs(x.y) + math::Abs(y.y) + math::Abs(z.y),
                           math::Abs(x.z) + math::Abs(y.z) + math::Abs(z.z));
        AddAround(box, shape.center, extent);
        return;
    }
    case VolumeShapeKind::Sphere:
        AddAround(box, shape.center, Spread(shape.radius));
        return;
    case VolumeShapeKind::Capsule: {
        const Vec3d half =
            shape.rotation.RotateVector(Vec3d(0.0, 0.0, shape.halfHeight - shape.radius));
        AddAround(box, shape.center - half, Spread(shape.radius));
        AddAround(box, shape.center + half, Spread(shape.radius));
        return;
    }
    }
}

BakeBox AutomaticBox(const BakeScene& scene) noexcept {
    BakeBox out;
    for (const BakeInstance& instance : scene.instances) {
        if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
            continue;
        }

        const BakeBox box =
            TransformBakeBox(instance.localToWorld, BakeMeshBox(scene.meshes[instance.mesh]));
        if (!box.isEmpty) {
            out.Add(box.low);
            out.Add(box.high);
        }
    }

    if (out.isEmpty) {
        out.Add(Vec3d());
        return out;
    }

    const Vec3d extent = (out.high - out.low) * 0.5;
    const Vec3d center = (out.high + out.low) * 0.5;
    BakeBox fitted;
    if (extent.LengthSquared() > MaximumAutomaticExtent * MaximumAutomaticExtent) {
        AddAround(fitted, center, Spread(MaximumAutomaticExtent));
    } else {
        AddAround(fitted, center, extent + Spread(AutomaticExpansion));
    }

    return fitted;
}

} // namespace BakeImportanceBox_cpp

BakeBox BakeShapeBox(const VolumeShape& shape) noexcept {
    BakeBox out;
    BakeImportanceBox_cpp::AddShape(out, shape);
    return out;
}

BakeBox BakeImportanceBox(const BakeScene& scene) noexcept {
    BakeBox out;
    for (const BakeImportanceVolume& volume : scene.importanceVolumes) {
        BakeImportanceBox_cpp::AddShape(out, volume.shape);
    }

    return !out.isEmpty && (out.high - out.low).LengthSquared() > 0.0
               ? out
               : BakeImportanceBox_cpp::AutomaticBox(scene);
}

} // namespace rocks::ignis
