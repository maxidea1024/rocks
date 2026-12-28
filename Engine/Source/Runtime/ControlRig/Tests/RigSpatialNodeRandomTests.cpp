#include "RigNodeProbe.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigClampShape.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

// 회전, 변환, 도형의 노드가 뜻을 지키는지 무작위 값으로 본다(Docs/Design/ControlRig 10.5절과
// 10.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace {

using Type = RigValueType;

struct SpatialRandom {
    explicit SpatialRandom(uint32 seed) noexcept : stream(seed) {
    }

    double Between(double low, double high) noexcept {
        return low + (high - low) * stream.NextDouble01();
    }

    uint32 Index(uint32 count) noexcept {
        return static_cast<uint32>(stream.NextInt32InRange(0, static_cast<int32>(count) - 1));
    }

    Vec3d Vector(double size = 10.0) noexcept {
        return Vec3d(Between(-size, size), Between(-size, size), Between(-size, size));
    }

    Quatd Rotation() noexcept {
        for (;;) {
            const Quatd value(Between(-1.0, 1.0), Between(-1.0, 1.0), Between(-1.0, 1.0),
                              Between(-1.0, 1.0));
            const auto unit = value.TryNormalize();
            if (value.Length() > 0.1 && unit) {
                return unit.Value();
            }
        }
    }

    // 크기는 0.25와 4 사이이고 음수도 있다.
    double Scale() noexcept {
        return Between(0.25, 4.0) * (Index(4) == 0 ? -1.0 : 1.0);
    }

    // 크기의 부호까지 세 축이 같아 기운 것이 생기지 않는다.
    Transform3d Uniform() noexcept {
        const double scale = Between(0.25, 4.0);
        return Transform3d(Rotation(), Vector(), Vec3d(scale, scale, scale));
    }

    Transform3d Any() noexcept {
        return Transform3d(Rotation(), Vector(), Vec3d(Scale(), Scale(), Scale()));
    }

    RandomStream stream;
};

double GapOf(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).GetAbs().MaxComponent();
}

// 부호만 다른 사원수는 같은 회전이다.
double GapOf(const Quatd& a, const Quatd& b) noexcept {
    const double sign = Dot(a, b) < 0.0 ? -1.0 : 1.0;
    return math::Max(math::Max(math::Abs(a.x - b.x * sign), math::Abs(a.y - b.y * sign)),
                     math::Max(math::Abs(a.z - b.z * sign), math::Abs(a.w - b.w * sign)));
}

double GapOf(const Transform3d& a, const Transform3d& b) noexcept {
    return math::Max(GapOf(a.translation, b.translation),
                     math::Max(GapOf(a.scale, b.scale), GapOf(a.rotation, b.rotation)));
}

double Component(const Vec3d& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

Vec3d Axis(uint32 axis) noexcept {
    return Vec3d(axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0);
}

// 입력을 차례로 넣고 오류 없이 도는지 본다.
template <typename... Values>
void Give(RigNodeProbe& probe, const Values&... values) noexcept {
    uint32 pin = 0;
    ((probe.Input(pin++).Get<Values>() = values), ...);
    const RigExecuteResult result = probe.Run();
    CHECK(result.isComplete && result.failureCount == 0);
}

template <typename T>
T Out(RigNodeProbe& probe, uint32 pin = 0) noexcept {
    return probe.Output(pin).Get<T>();
}

// UE FRigVMMathLibrary::ClampSpatially를 배정밀도로 옮긴 것이다. local은 기준 안의 자리다.
Vec3d ClampAsUnreal(Vec3d local, uint32 axis, RigClampShape shape, double minimum,
                    double maximum) noexcept {
    // 일부러 다른 둘이다: 거리의 최소는 음수가 아니고, 평면은 최대가 0 이하여도 최대다.
    const bool isPlane = shape == RigClampShape::Plane;
    minimum = isPlane ? minimum : math::Max(minimum, 0.0);
    const auto clamp = [minimum, isPlane](double value, double most) noexcept {
        const double raised = math::Max(value, minimum);
        return most <= minimum || (!isPlane && most < 1.0e-8) ? raised : math::Min(raised, most);
    };
    const auto cylinder = [&](double most) noexcept {
        const Vec3d onAxis = Axis(axis) * Component(local, axis);
        const Vec3d across = local - onAxis;
        const double length = across.Length();
        local = onAxis + across * (clamp(length, most) / length);
    };
    const auto sphere = [&](const Vec3d& center, double most) noexcept {
        const Vec3d offset = local - center;
        const double length = offset.Length();
        local = center + offset * (clamp(length, most) / length);
    };
    switch (shape) {
    case RigClampShape::Plane: {
        const double along = Component(local, axis);
        return local + Axis(axis) * (clamp(along, maximum) - along);
    }
    case RigClampShape::Cylinder:
        cylinder(maximum);
        return local;
    case RigClampShape::Sphere:
        sphere(Vec3d::Zero(), maximum);
        return local;
    case RigClampShape::Capsule: {
        if (maximum < minimum * 2.0) {
            sphere(Vec3d::Zero(), 0.0);
            return local;
        }

        const double half = maximum * 0.5 - minimum;
        const double along = Component(local, axis);
        if (math::Abs(along) < half) {
            cylinder(0.0);
        } else {
            sphere(Axis(axis) * (along < 0.0 ? -half : half), 0.0);
        }

        return local;
    }
    }

    return local;
}

} // namespace

TEST(RigSpatialNodes_RotationsFollowTheirMeaning) {
    SpatialRandom random(21);
    RigNodeProbe combine("Rig.Math.CombineRotations", Type::Float);
    RigNodeProbe toAxis("Rig.Math.RotationToAxisAngle", Type::Float);
    RigNodeProbe fromAxis("Rig.Math.AxisAngleToRotation", Type::Float);
    RigNodeProbe scale("Rig.Math.ScaleRotation", Type::Float);
    RigNodeProbe split("Rig.Math.SwingTwist", Type::Float);
    RigNodeProbe between("Rig.Math.RotationBetween", Type::Float);
    RigNodeProbe look("Rig.Math.LookRotation", Type::Float);
    RigNodeProbe axes("Rig.Math.AxesToRotation", Type::Float);
    RigNodeProbe inverse("Rig.Math.Inverse", Type::Quaternion);
    for (uint32 round = 0; round < 1000; ++round) {
        const Quatd first = random.Rotation();
        const Quatd second = random.Rotation();
        const Vec3d a = random.Vector();
        const Vec3d b = random.Vector();
        Give(combine, first, second);
        CHECK(GapOf(Out<Quatd>(combine).RotateVector(a),
                    second.RotateVector(first.RotateVector(a))) < 1.0e-9);
        Give(inverse, first);
        CHECK(GapOf(Out<Quatd>(inverse).RotateVector(first.RotateVector(a)), a) < 1.0e-9);

        Give(toAxis, first);
        const double angle = Out<double>(toAxis, 1);
        CHECK(math::Abs(angle) <= math::Pi<double>);
        Give(fromAxis, Out<Vec3d>(toAxis), angle);
        CHECK(GapOf(Out<Quatd>(fromAxis), first) < 1.0e-12);

        // 반을 두 번 돌면 전체이고, 반은 90°를 넘지 않는다.
        Give(scale, first, 0.5);
        const Quatd half = Out<Quatd>(scale);
        CHECK(GapOf(half * half, first) < 1.0e-12 &&
              half.w >= math::Cos(math::Pi<double> / 4) - 1.0e-12);

        const auto axis = b.TryNormalize();
        REQUIRE(axis);
        Give(split, first, b);
        const Quatd swing = Out<Quatd>(split);
        const Quatd twist = Out<Quatd>(split, 1);
        CHECK(GapOf(swing * twist, first) < 1.0e-12);
        CHECK(GapOf(twist.RotateVector(axis.Value()), axis.Value()) < 1.0e-9);
        CHECK(math::Abs(Dot(Vec3d(swing.x, swing.y, swing.z), axis.Value())) < 1.0e-9);

        // 가장 짧은 회전의 축은 두 벡터에 수직이다.
        Give(between, a, b);
        const Quatd turn = Out<Quatd>(between);
        CHECK(GapOf(turn.RotateVector(a) * (b.Length() / a.Length()), b) < 1.0e-8);
        CHECK(math::Abs(Dot(Vec3d(turn.x, turn.y, turn.z), a)) < 1.0e-9);

        Give(look, a);
        const Quatd looking = Out<Quatd>(look);
        CHECK(GapOf(looking.RotateVector(Axis(0)) * a.Length(), a) < 1.0e-9);
        CHECK(math::Abs(looking.RotateVector(Axis(1)).z) < 1.0e-9);
        CHECK(looking.RotateVector(Axis(2)).z > -1.0e-9);

        // X는 그대로이고, Y는 X와 Y의 평면에서 Y 쪽이다.
        Give(axes, a, b);
        const Quatd placed = Out<Quatd>(axes);
        CHECK(GapOf(placed.RotateVector(Axis(0)) * a.Length(), a) < 1.0e-9);
        CHECK(math::Abs(Dot(placed.RotateVector(Axis(2)), b)) < 1.0e-8);
        CHECK(Dot(placed.RotateVector(Axis(1)), b) > 0.0);
    }
}

// 반대에 가까운 방향에서도 결과가 뒤집히거나 무너지지 않는다.
TEST(RigSpatialNodes_NearlyOppositeDirectionsStillTurn) {
    SpatialRandom random(22);
    RigNodeProbe between("Rig.Math.RotationBetween", Type::Float);
    for (uint32 round = 0; round < 500; ++round) {
        const Vec3d from = random.Vector();
        const double noise = platform::PlatformMath::Pow(10.0, random.Between(-18.0, -2.0));
        const Vec3d to = from * -1.0 + random.Vector(noise);
        Give(between, from, to);
        const Quatd turn = Out<Quatd>(between);
        CHECK(math::Abs(turn.Length() - 1.0) < 1.0e-12);
        CHECK(GapOf(turn.RotateVector(from) * (to.Length() / from.Length()), to) < 1.0e-6);
    }
}

TEST(RigSpatialNodes_EulerAnglesComeBackInEveryOrder) {
    SpatialRandom random(23);
    RigNodeProbe toEuler("Rig.Math.RotationToEuler", Type::Float);
    RigNodeProbe fromEuler("Rig.Math.EulerToRotation", Type::Float);
    for (uint32 round = 0; round < 1200; ++round) {
        const Quatd rotation = random.Rotation();
        const auto order = static_cast<int32>(round % 6);
        Give(toEuler, rotation, order);
        const auto angles = Out<Rotator<double>>(toEuler);
        Give(fromEuler, angles, order);
        CHECK(GapOf(Out<Quatd>(fromEuler), rotation) < 1.0e-10);
        if (order == 0) {
            CHECK(GapOf(angles.ToQuaternion(), rotation) < 1.0e-10);
        }
    }
}

TEST(RigSpatialNodes_SpacesComeBack) {
    SpatialRandom random(24);
    RigNodeProbe relativePoint("Rig.Math.MakeRelative", Type::Vec3);
    RigNodeProbe absolutePoint("Rig.Math.MakeAbsolute", Type::Vec3);
    RigNodeProbe relativeTurn("Rig.Math.MakeRelative", Type::Quaternion);
    RigNodeProbe absoluteTurn("Rig.Math.MakeAbsolute", Type::Quaternion);
    RigNodeProbe relative("Rig.Math.MakeRelative", Type::Transform);
    RigNodeProbe absolute("Rig.Math.MakeAbsolute", Type::Transform);
    RigNodeProbe toWorld("Rig.Math.TransformVector", Type::Float);
    RigNodeProbe toLocal("Rig.Math.InverseTransformVector", Type::Float);
    RigNodeProbe inverse("Rig.Math.Inverse", Type::Transform);
    for (uint32 round = 0; round < 1000; ++round) {
        // 자리와 벡터는 축마다 크기가 달라도 정확히 돌아온다.
        const Transform3d parent = random.Any();
        const Vec3d point = random.Vector();
        Give(relativePoint, point, parent);
        Give(absolutePoint, Out<Vec3d>(relativePoint), parent);
        CHECK(GapOf(Out<Vec3d>(absolutePoint), point) < 1.0e-9);
        Give(toLocal, point, parent);
        Give(toWorld, Out<Vec3d>(toLocal), parent);
        CHECK(GapOf(Out<Vec3d>(toWorld), point) < 1.0e-9);

        const Quatd turn = random.Rotation();
        Give(relativeTurn, turn, parent);
        Give(absoluteTurn, Out<Quatd>(relativeTurn), parent);
        CHECK(GapOf(Out<Quatd>(absoluteTurn), turn) < 1.0e-12);

        const Transform3d space = random.Uniform();
        const Transform3d value = random.Uniform();
        Give(relative, value, space);
        const Transform3d local = Out<Transform3d>(relative);
        CHECK(GapOf(space.TransformPoint(local.TransformPoint(point)),
                    value.TransformPoint(point)) < 1.0e-8);
        Give(absolute, local, space);
        CHECK(GapOf(Out<Transform3d>(absolute), value) < 1.0e-9);
        Give(inverse, space);
        CHECK(GapOf(Out<Transform3d>(inverse).TransformPoint(space.TransformPoint(point)), point) <
              1.0e-9);
    }
}

// 크기가 0인 축과 음수인 축이 섞여도 회전을 잃지 않는다. UE는 항등으로 잃는다.
TEST(RigSpatialNodes_FlatAndMirroredScalesKeepTheRotation) {
    const Quatd turn = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    const Transform3d flat(turn, Vec3d(1.0, 2.0, 3.0), Vec3d(-1.0, 1.0, 0.0));
    const Transform3d parent(Rotator<double>(0.0, 0.0, 30.0).ToQuaternion(), Vec3d(5.0, 0.0, 0.0),
                             Vec3d::One());
    RigNodeProbe combine("Rig.Math.CombineTransforms", Type::Transform);
    RigNodeProbe relative("Rig.Math.MakeRelative", Type::Transform);
    RigNodeProbe absolute("Rig.Math.MakeAbsolute", Type::Transform);
    for (RigNodeProbe* const probe : {&combine, &absolute}) {
        probe->Input(0).Get<Transform3d>() = flat;
        probe->Input(1).Get<Transform3d>() = parent;
        CHECK(probe->Run().failureCount == 0);
        const Transform3d& found = probe->Output(0).Get<Transform3d>();
        CHECK(NearRotation(found.rotation, parent.rotation * turn));
        CHECK((found.translation - parent.TransformPoint(flat.translation)).Length() < 1.0e-9 &&
              (found.scale - flat.scale).Length() < 1.0e-9);
    }

    relative.Input(0).Get<Transform3d>() = absolute.Output(0).Get<Transform3d>();
    relative.Input(1).Get<Transform3d>() = parent;
    CHECK(relative.Run().failureCount == 0);
    CHECK(NearTransform(relative.Output(0).Get<Transform3d>(), flat));

    // 거울인 변환의 역도 되돌린다. UE는 회전만 뒤집어 거울이면 어긋난다.
    RigNodeProbe inverse("Rig.Math.Inverse", Type::Transform);
    Transform3d mirrored(turn * parent.rotation, Vec3d(1.0, 2.0, 3.0), Vec3d(-2.0, 2.0, 2.0));
    inverse.Input(0).Get<Transform3d>() = mirrored;
    CHECK(inverse.Run().failureCount == 0);
    CHECK(NearTransform(
        Transform3d::MultiplyDiscardShear(mirrored, inverse.Output(0).Get<Transform3d>()),
        Transform3d::Identity()));
}

// UE FRigVMMirrorSettings처럼 두 축은 거울에 비치고 나머지 축은 반대로 정해진다.
TEST(RigSpatialNodes_MirrorFollowsUnreal) {
    SpatialRandom random(25);
    RigNodeProbe mirrorTurn("Rig.Math.Mirror", Type::Quaternion);
    RigNodeProbe mirror("Rig.Math.Mirror", Type::Transform);
    for (uint32 round = 0; round < 900; ++round) {
        const uint32 axis = round % 3;
        const uint32 flip = round / 3 % 3;
        // 축의 반대쪽을 골라도 같다.
        const auto axisPin = static_cast<int32>(axis + 3 * random.Index(2));
        const auto flipPin = static_cast<int32>(flip + 3 * random.Index(2));
        const Transform3d center = random.Uniform();
        const Vec3d normal = center.rotation.RotateVector(Axis(axis));
        const auto reflect = [&normal](const Vec3d& value) noexcept {
            return value - normal * (2.0 * Dot(value, normal));
        };
        const Transform3d value = random.Any();
        Give(mirrorTurn, value.rotation, axisPin, flipPin, center);
        const Quatd turned = Out<Quatd>(mirrorTurn);
        for (uint32 each = 0; each < 3; ++each) {
            const Vec3d mirrored = reflect(value.rotation.RotateVector(Axis(each)));
            CHECK(GapOf(turned.RotateVector(Axis(each)),
                        each == flip ? mirrored * -1.0 : mirrored) < 1.0e-9);
        }

        Give(mirror, value, axisPin, flipPin, center);
        const Transform3d result = Out<Transform3d>(mirror);
        CHECK(GapOf(result.translation,
                    center.translation + reflect(value.translation - center.translation)) < 1.0e-8);
        CHECK(GapOf(result.scale, value.scale) < 1.0e-9);
        CHECK(GapOf(result.rotation, turned) < 1.0e-9);
        Give(mirror, result, axisPin, flipPin, center);
        CHECK(GapOf(Out<Transform3d>(mirror), value) < 1.0e-8);
    }
}

TEST(RigSpatialNodes_AccumulatedTransformsFollowTheirParents) {
    SpatialRandom random(26);
    RigNodeProbe toGlobal("Rig.Math.AccumulateTransforms", Type::Float);
    RigNodeProbe toLocal("Rig.Math.AccumulateTransforms", Type::Float);
    for (uint32 round = 0; round < 200; ++round) {
        const uint32 count = 1 + random.Index(12);
        const bool hasParents = random.Index(3) != 0;
        const Transform3d root = random.Uniform();
        CHECK(toGlobal.Input(0).Resize(count) && toLocal.Input(0).Resize(count));
        CHECK(toGlobal.Input(1).Resize(hasParents ? count : 0) &&
              toLocal.Input(1).Resize(hasParents ? count : 0));
        const Span<Transform3d> locals = toGlobal.Input(0).Values<Transform3d>();
        for (uint32 index = 0; index < count; ++index) {
            const double size = random.Between(0.5, 2.0);
            locals[index] =
                Transform3d(random.Rotation(), random.Vector(), Vec3d(size, size, size));
            if (hasParents) {
                const int32 parent =
                    random.stream.NextInt32InRange(-1, static_cast<int32>(index) - 1);
                toGlobal.Input(1).Values<int32>()[index] = parent;
                toLocal.Input(1).Values<int32>()[index] = parent;
            }
        }

        toGlobal.Input(2).Get<Transform3d>() = root;
        CHECK(toGlobal.Run().failureCount == 0);
        const Span<Transform3d> globals = toGlobal.Output(0).Values<Transform3d>();
        REQUIRE(globals.Size() == count);
        for (uint32 index = 0; index < count; ++index) {
            const int32 parent = hasParents ? toGlobal.Input(1).Values<int32>()[index]
                                            : static_cast<int32>(index) - 1;
            const Transform3d& space = parent < 0 ? root : globals[static_cast<uint32>(parent)];
            CHECK(GapOf(globals[index], Transform3d::MultiplyDiscardShear(locals[index], space)) <
                  1.0e-12);
            toLocal.Input(0).Values<Transform3d>()[index] = globals[index];
        }

        toLocal.Input(2).Get<Transform3d>() = root;
        toLocal.Input(3).Get<bool>() = false;
        CHECK(toLocal.Run().failureCount == 0);
        REQUIRE(toLocal.Output(0).Values<Transform3d>().Size() == count);
        for (uint32 index = 0; index < count; ++index) {
            CHECK(GapOf(toLocal.Output(0).Values<Transform3d>()[index], locals[index]) < 1.0e-6);
        }
    }
}

TEST(RigSpatialNodes_ClampSpatiallyFollowsUnreal) {
    SpatialRandom random(27);
    RigNodeProbe clamp("Rig.Math.ClampSpatially", Type::Vec3);
    uint32 changed = 0;
    for (uint32 round = 0; round < 4000; ++round) {
        const auto shape = static_cast<int32>(round % 4);
        const uint32 axis = random.Index(3);
        const Transform3d space = random.Any();
        const Vec3d local = random.Vector();
        const double minimum = random.Between(-8.0, 8.0);
        const double maximum = random.Between(-6.0, 20.0);
        const Vec3d point = space.TransformPoint(local);
        Give(clamp, point, shape, static_cast<int32>(axis), minimum, maximum, space);
        const Vec3d expected = space.TransformPoint(
            ClampAsUnreal(local, axis, static_cast<RigClampShape>(shape), minimum, maximum));
        CHECK(GapOf(Out<Vec3d>(clamp), expected) < 1.0e-8);
        changed += GapOf(expected, point) > 1.0e-6 ? 1 : 0;
    }

    CHECK(changed > 1000 && changed < 3500);
}

TEST(RigSpatialNodes_RaysAndBoxesFollowTheirMeaning) {
    SpatialRandom random(28);
    RigNodeProbe plane("Rig.Math.IntersectRayPlane", Type::Float);
    RigNodeProbe distance("Rig.Math.DistanceToPlane", Type::Float);
    RigNodeProbe rays("Rig.Math.ClosestPointsOnRays", Type::Float);
    RigNodeProbe bounds("Rig.Math.TransformBounds", Type::Float);
    RigNodeProbe points("Rig.Math.BoundsOfPoints", Type::Float);
    RigNodeProbe inside("Rig.Math.IsInBox", Type::Float);
    RigNodeProbe toBox("Rig.Math.DistanceToBox", Type::Float);
    CHECK(points.Input(0).Resize(8));
    for (uint32 round = 0; round < 1000; ++round) {
        const Vec3d start = random.Vector();
        const Vec3d direction = random.Vector();
        const Vec3d origin = random.Vector();
        const Vec3d normal = random.Vector();
        Give(plane, start, direction, origin, normal);
        const bool isAhead = (Dot(origin - start, normal) > 0.0) == (Dot(direction, normal) > 0.0);
        CHECK(Out<bool>(plane, 2) == isAhead);
        if (isAhead) {
            const Vec3d position = Out<Vec3d>(plane);
            Give(distance, position, origin, normal);
            CHECK(math::Abs(Out<double>(distance, 1)) < 1.0e-6);
            CHECK(GapOf(start + direction * (Out<double>(plane, 1) / direction.Length()),
                        position) < 1.0e-6);
        }

        // 반직선 위의 어느 두 점도 더 가깝지 않다.
        const Vec3d other = random.Vector();
        const Vec3d otherDirection = random.Vector();
        Give(rays, start, direction, other, otherDirection);
        const double nearest = Out<double>(rays, 2);
        CHECK(math::Abs((Out<Vec3d>(rays) - Out<Vec3d>(rays, 1)).Length() - nearest) < 1.0e-9);
        const double alongA = Dot(Out<Vec3d>(rays) - start, direction) / Dot(direction, direction);
        const double alongB =
            Dot(Out<Vec3d>(rays, 1) - other, otherDirection) / Dot(otherDirection, otherDirection);
        CHECK(alongA > -1.0e-9 && alongB > -1.0e-9);
        for (uint32 attempt = 0; attempt < 20; ++attempt) {
            const double size = attempt < 10 ? 0.01 : 5.0;
            const double a = math::Max(alongA + random.Between(-size, size), 0.0);
            const double b = math::Max(alongB + random.Between(-size, size), 0.0);
            CHECK((start + direction * a - other - otherDirection * b).Length() >=
                  nearest - 1.0e-9);
        }

        // 옮긴 모서리 여덟을 감싸는 가장 작은 상자다.
        const Vec3d low = random.Vector();
        const Vec3d high = low + random.Vector().GetAbs();
        const Transform3d transform = random.Any();
        for (uint32 corner = 0; corner < 8; ++corner) {
            points.Input(0).Values<Vec3d>()[corner] = transform.TransformPoint(
                Vec3d((corner & 1) != 0 ? high.x : low.x, (corner & 2) != 0 ? high.y : low.y,
                      (corner & 4) != 0 ? high.z : low.z));
        }

        CHECK(points.Run().failureCount == 0);
        Give(bounds, low, high, transform);
        CHECK(GapOf(Out<Vec3d>(bounds), Out<Vec3d>(points)) < 1.0e-9);
        CHECK(GapOf(Out<Vec3d>(bounds, 1), Out<Vec3d>(points, 1)) < 1.0e-9);
        CHECK(GapOf(Out<Vec3d>(points, 2) * 2.0, Out<Vec3d>(points) + Out<Vec3d>(points, 1)) <
              1.0e-9);
        CHECK(GapOf(Out<Vec3d>(points, 3), Out<Vec3d>(points, 1) - Out<Vec3d>(points)) < 1.0e-9);

        const Vec3d closest(math::Clamp(start.x, low.x, high.x),
                            math::Clamp(start.y, low.y, high.y),
                            math::Clamp(start.z, low.z, high.z));
        Give(inside, start, low, high);
        Give(toBox, start, low, high);
        CHECK(Out<bool>(inside) == (closest == start));
        CHECK(math::Abs(Out<double>(toBox) - (closest - start).Length()) < 1.0e-9);
    }
}

// 길이가 1이 아닌 사원수는 같은 방향의 단위 사원수와 같은 결과를 낸다.
TEST(RigSpatialNodes_RotationsNeedNotBeUnit) {
    struct Node {
        StringView key;
        Type type;
    };

    const Node nodes[] = {
        {"Rig.Math.CombineRotations", Type::Float},
        {"Rig.Math.RotationToAxisAngle", Type::Float},
        {"Rig.Math.RotationToEuler", Type::Float},
        {"Rig.Math.RotateVector", Type::Float},
        {"Rig.Math.UnrotateVector", Type::Float},
        {"Rig.Math.GetAxis", Type::Quaternion},
        {"Rig.Math.GetAxis", Type::Transform},
        {"Rig.Math.SwingTwist", Type::Float},
        {"Rig.Math.ScaleRotation", Type::Float},
        {"Rig.Math.Lerp", Type::Quaternion},
        {"Rig.Math.Lerp", Type::Transform},
        {"Rig.Math.CombineTransforms", Type::Float},
        {"Rig.Math.Inverse", Type::Quaternion},
        {"Rig.Math.Inverse", Type::Transform},
        {"Rig.Math.MakeRelative", Type::Vec3},
        {"Rig.Math.MakeRelative", Type::Quaternion},
        {"Rig.Math.MakeRelative", Type::Transform},
        {"Rig.Math.MakeAbsolute", Type::Vec3},
        {"Rig.Math.MakeAbsolute", Type::Quaternion},
        {"Rig.Math.MakeAbsolute", Type::Transform},
        {"Rig.Math.TransformPoint", Type::Float},
        {"Rig.Math.TransformVector", Type::Float},
        {"Rig.Math.InverseTransformPoint", Type::Float},
        {"Rig.Math.InverseTransformVector", Type::Float},
        {"Rig.Math.Mirror", Type::Vec3},
        {"Rig.Math.Mirror", Type::Quaternion},
        {"Rig.Math.Mirror", Type::Transform},
        {"Rig.Math.ClampSpatially", Type::Vec3},
        {"Rig.Math.ClampSpatially", Type::Transform},
        {"Rig.Math.TransformBounds", Type::Float},
        {"Rig.Math.MakeTransform", Type::Float},
    };
    SpatialRandom random(29);
    for (const Node& node : nodes) {
        RigNodeProbe unit(node.key, node.type);
        RigNodeProbe scaled(node.key, node.type);
        for (uint32 round = 0; round < 50; ++round) {
            for (uint32 pin = 0; pin < unit.inputs.Size(); ++pin) {
                const RigValueSlot slot = unit.Input(pin);
                const RigValueSlot other = scaled.Input(pin);
                const double size = random.Between(0.2, 5.0);
                const auto stretch = [size](const Quatd& value) noexcept {
                    return Quatd(value.x * size, value.y * size, value.z * size, value.w * size);
                };
                if (slot.Type() == Type::Vec3) {
                    slot.Get<Vec3d>() = other.Get<Vec3d>() = random.Vector();
                } else if (slot.Type() == Type::Float) {
                    slot.Get<double>() = other.Get<double>() = random.Between(0.0, 5.0);
                } else if (slot.Type() == Type::Quaternion) {
                    slot.Get<Quatd>() = random.Rotation();
                    other.Get<Quatd>() = stretch(slot.Get<Quatd>());
                } else if (slot.Type() == Type::Transform) {
                    slot.Get<Transform3d>() = random.Any();
                    other.Get<Transform3d>() = slot.Get<Transform3d>();
                    other.Get<Transform3d>().rotation = stretch(slot.Get<Transform3d>().rotation);
                }
            }

            CHECK(unit.Run().failureCount == 0 && scaled.Run().failureCount == 0);
            bool isSame = true;
            for (uint32 pin = 0; pin < unit.outputs.Size(); ++pin) {
                double expected[RigPinDefault::MaxNumbers] = {};
                double found[RigPinDefault::MaxNumbers] = {};
                const uint32 count = RigNodeProbe::ReadValue(unit.Output(pin), expected);
                (void)RigNodeProbe::ReadValue(scaled.Output(pin), found);
                for (uint32 number = 0; number < count; ++number) {
                    isSame = isSame && math::Abs(expected[number] - found[number]) <
                                           1.0e-9 * math::Max(1.0, math::Abs(expected[number]));
                }
            }

            CHECK(isSame);
            if (!isSame) {
                fprintf(stderr, "  node: %.*s\n", static_cast<int>(node.key.ByteCount()),
                        node.key.Data());
                break;
            }
        }
    }
}

// 고치지 않은 자리는 기준 변환을 오가지 않아 비트까지 그대로다. 기준의 축이 눌려 있어도 같다.
TEST(RigSpatialNodes_ClampSpatiallyLeavesInsidePointsAlone) {
    SpatialRandom random(30);
    RigNodeProbe clamp("Rig.Math.ClampSpatially", Type::Vec3);
    for (uint32 round = 0; round < 4000; ++round) {
        const auto shape = static_cast<int32>(round % 4);
        const bool isPlane = shape == static_cast<int32>(RigClampShape::Plane);
        Transform3d space = random.Any();
        space.scale.y = round % 3 == 0 ? 0.0 : space.scale.y;
        const Vec3d point = random.Vector();
        const bool isCapsule = shape == static_cast<int32>(RigClampShape::Capsule);
        // 캡슐은 반지름이 0이면 어디나 밖이다.
        Give(clamp, point, shape, static_cast<int32>(random.Index(3)), isPlane ? -1000.0 : 0.0,
             isCapsule ? 6.0 : 1000.0, space);
        CHECK(Out<Vec3d>(clamp) == point);
    }
}

// X가 -X축에 아주 가까워도 X는 그대로이고, 나란한 Y는 알린다.
TEST(RigSpatialNodes_AxesToRotationKeepsXNearTheOppositeAxis) {
    SpatialRandom random(35);
    RigNodeProbe axes("Rig.Math.AxesToRotation", Type::Float);
    for (uint32 round = 0; round < 500; ++round) {
        const double noise = platform::PlatformMath::Pow(10.0, random.Between(-12.0, -2.0));
        const Vec3d x(-1.0, random.Between(-noise, noise), random.Between(-noise, noise));
        const Vec3d y = random.Vector();
        Give(axes, x, y);
        const Quatd placed = Out<Quatd>(axes);
        CHECK(GapOf(placed.RotateVector(Axis(0)) * x.Length(), x) < 1.0e-7);
        CHECK(Dot(placed.RotateVector(Axis(1)), y) > 0.0);
        CHECK(math::Abs(Dot(placed.RotateVector(Axis(2)), y)) < 1.0e-5);

        axes.Input(1).Get<Vec3d>() = x * random.Between(-3.0, -1.0);
        const RigExecuteResult result = axes.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == RigNodeError::InvalidValue);
        CHECK(GapOf(Out<Quatd>(axes).RotateVector(Axis(0)) * x.Length(), x) < 1.0e-7);
    }
}

// 거의 나란한 반직선도 만나는 곳을 찾는다.
TEST(RigSpatialNodes_NearlyParallelRaysMeet) {
    RigNodeProbe rays("Rig.Math.ClosestPointsOnRays", Type::Float);
    for (double slope = 1.0e-2; slope > 1.0e-7; slope *= 0.5) {
        Give(rays, Vec3d::Zero(), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 0.9, 0.0),
             Vec3d(1.0, -slope, 0.0));
        CHECK(Out<double>(rays, 2) < 1.0e-6);
        CHECK(math::Abs(Out<Vec3d>(rays).x * slope - 0.9) < 1.0e-6);
    }
}
