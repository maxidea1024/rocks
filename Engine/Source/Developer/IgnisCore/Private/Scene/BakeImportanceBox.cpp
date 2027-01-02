#include "BakeImportanceBox.h"

#include "BakeMeshBoxes.h"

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

ErrorCode MeasureAutomaticBox(const BakeScene& scene, Allocator& allocator, BakeBox& out) noexcept {
    BakeMeshBoxes boxes(scene, allocator);
    if (const ErrorCode error = boxes.Prepare(); error != ErrorCode::None) {
        return error;
    }

    BakeBox all;
    for (const BakeInstance& instance : scene.instances) {
        if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
            continue;
        }

        const BakeBox box = boxes.InstanceBox(instance);
        if (!box.isEmpty) {
            all.Add(box.low);
            all.Add(box.high);
        }
    }

    if (all.isEmpty) {
        all.Add(Vec3d());
        out = all;
        return ErrorCode::None;
    }

    const Vec3d extent = (all.high - all.low) * 0.5;
    const Vec3d center = (all.high + all.low) * 0.5;
    BakeBox fitted;
    if (extent.LengthSquared() > MaximumAutomaticExtent * MaximumAutomaticExtent) {
        AddAround(fitted, center, Spread(MaximumAutomaticExtent));
    } else {
        AddAround(fitted, center, extent + Spread(AutomaticExpansion));
    }

    out = fitted;
    return ErrorCode::None;
}

} // namespace BakeImportanceBox_cpp

BakeBox BakeShapeBox(const VolumeShape& shape) noexcept {
    BakeBox out;
    BakeImportanceBox_cpp::AddShape(out, shape);
    return out;
}

ErrorCode MeasureBakeImportanceBox(const BakeScene& scene, Allocator& allocator,
                                   BakeBox& out) noexcept {
    BakeBox shapes;
    for (const BakeImportanceVolume& volume : scene.importanceVolumes) {
        BakeImportanceBox_cpp::AddShape(shapes, volume.shape);
    }

    if (shapes.isEmpty || !((shapes.high - shapes.low).LengthSquared() > 0.0)) {
        return BakeImportanceBox_cpp::MeasureAutomaticBox(scene, allocator, out);
    }

    out = shapes;
    return ErrorCode::None;
}

} // namespace rocks::ignis
