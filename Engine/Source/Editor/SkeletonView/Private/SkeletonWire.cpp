#include <SkeletonView/SkeletonWire.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace skeleton_wire_file {

namespace {

// 이보다 짧으면 방향을 모른다(cm).
constexpr double ShortestLength = 1.0e-4;
// 방향의 Z가 이보다 크면 위쪽 축과 나란한 것으로 본다(UE FRotationMatrix::MakeFromX).
constexpr double UprightLimit = 1.0 - 1.0e-4;

} // namespace

} // namespace skeleton_wire_file

using namespace skeleton_wire_file;

Result<void> AppendBoneSphereWire(const Vec3d& center, const Quatd& rotation, double radius,
                                  Array<MeshWireLine>& out) noexcept {
    const Vec3d x = rotation.RotateVector(Vec3d::UnitX());
    const Vec3d y = rotation.RotateVector(Vec3d::UnitY());
    const Vec3d z = rotation.RotateVector(Vec3d::UnitZ());
    Result<void> added = AppendCircleWire(center, x, y, radius, out, BoneSphereSides);
    if (added) {
        added = AppendCircleWire(center, x, z, radius, out, BoneSphereSides);
    }

    return added ? AppendCircleWire(center, y, z, radius, out, BoneSphereSides) : Move(added);
}

Result<void> AppendBoneConeWire(const Vec3d& from, const Vec3d& to, double radius,
                                bool beforeSphere, Array<MeshWireLine>& out) noexcept {
    const double distance = (to - from).Length();
    if (!(distance > ShortestLength)) {
        return Result<void>::Success();
    }

    // 관절이 두 구보다 가까우면 뿔이 뒤집힌다(UE와 같다).
    const Vec3d along = (to - from) / distance;
    const Vec3d base = from + along * radius;
    const Vec3d tip = beforeSphere ? to - along * radius : to;
    const double length = (base - tip).Length();
    if (!(length > ShortestLength)) {
        return Result<void>::Success();
    }

    const Vec3d back = (base - tip) / length;
    const Vec3d up = math::Abs(back.z) < UprightLimit ? Vec3d::UnitZ() : Vec3d::UnitX();
    const Vec3d side = Cross(up, back).NormalizedOr(Vec3d::UnitY());
    const Vec3d rise = Cross(back, side);
    // 옆 모서리의 길이가 length다. 그래서 밑면은 base보다 조금 앞에 있다(UE DrawWireCone).
    const double angle = math::Atan(radius / length);
    const Vec3d center = tip + back * (length * math::Cos(angle));
    const double width = length * math::Sin(angle);
    const Vec3d corners[] = {center + side * width, center + rise * width, center - side * width,
                             center - rise * width};
    constexpr usize Corners = 4;
    for (usize corner = 0; corner < Corners; ++corner) {
        Result<void> added = out.TryPushBack({.start = tip, .end = corners[corner]});
        if (added) {
            added =
                out.TryPushBack({.start = corners[corner], .end = corners[(corner + 1) % Corners]});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
