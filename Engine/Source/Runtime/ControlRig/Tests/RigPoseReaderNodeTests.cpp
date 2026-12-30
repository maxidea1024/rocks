#include "RigTimedProbe.h"

#include <ControlRig/RigPoseReaderProperties.generated.h>
#include <ControlRig/RigTransformMath.h>

// 요소가 정한 방향에 얼마나 가까운지 읽는 노드를 시험한다(Docs/Design/ControlRig 14.4절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_pose_reader_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView ReaderNodes[] = {"Rig.SphericalPoseReader"};

enum ReaderPin : uint32 {
    Item,
    Axis,
    Offset,
    ActiveSize,
    FalloffSize,
    ActiveScale,
    FalloffScale = ActiveScale + 4,
    FlipWidth = FalloffScale + 4,
    FlipHeight,
    SpaceItem
};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitZ(0.0, 0.0, 1.0);

RigNodeSettings InSpace(bool isInSpace) noexcept {
    return RigNodeSettings::With<RigPoseReaderProperties>(
        [isInSpace](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("isInSpace", isInSpace));
        });
}

// body의 자식 head를 읽는다. Rotation Offset이 없으면 쉬는 자세의 head의 Z축이 읽는 쪽이다.
struct ReaderScene : RigNodeProbe {
    explicit ReaderScene(bool isInSpace = false, const Transform3d& bodyPlace = Transform3d(),
                         const Transform3d& headPlace = Transform3d()) noexcept
        : RigNodeProbe("Rig.SphericalPoseReader", Type::Float, InSpace(isInSpace)) {
        body = Bone("body", NoElement, bodyPlace);
        head = Bone("head", body, headPlace);
        rest = headPlace;
        Aim(Item, head);
    }

    // 읽는 쪽이 쉬는 자세의 Z축이고 그 축을 본다.
    void ReadZ() noexcept {
        Input(Offset).Get<Rotator<double>>() = Rotator<double>();
        Input(Axis).Get<Vec3d>() = UnitZ;
    }

    void SetNumber(uint32 pin, double value) noexcept {
        Input(pin).Get<double>() = value;
    }

    // Z축을 폭에서 높이로 around만큼 돌린 쪽으로 tilt만큼 기울인다.
    void Tilt(double tilt, double around) noexcept {
        const double angle = around * Pi / 180.0;
        const Vec3d axis(-math::Sin(angle), math::Cos(angle), 0.0);
        Transform3d local = rest;
        local.rotation = rest.rotation * About(axis, tilt);
        CHECK(hierarchy.SetTransform(head, local, RigSpace::Local));
    }

    double Read() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
        return Output(0).Get<double>();
    }

    double Read(double tilt, double around) noexcept {
        Tilt(tilt, around);
        return Read();
    }

    bool Fails(RigNodeError error, const RigElementKey& element = RigElementKey()) noexcept {
        const bool isRight = IsFailure(Run(), error, element);
        return isRight && Output(0).Get<double>() == 0.0;
    }

    uint32 body = 0;
    uint32 head = 0;
    Transform3d rest;
};

bool IsNear(double found, double expected) noexcept {
    return math::Abs(found - expected) < 1.0e-9;
}

} // namespace

} // namespace rig_pose_reader_node_tests_file

namespace rocks::rig_test {

Span<const StringView> PoseReaderNodeTests() noexcept {
    return rig_pose_reader_node_tests_file::ReaderNodes;
}

} // namespace rocks::rig_test

namespace rig_pose_reader_node_tests_file {

// 기본값은 18도까지 1이고 36도에서 0이 된다. 어느 쪽으로 기울여도 같다.
TEST(RigPoseReader_FallsOffWithTheAngle) {
    ReaderScene scene;
    scene.ReadZ();
    CHECK(scene.Read() == 1.0);
    for (double around = 0.0; around < 360.0; around += 22.5) {
        CHECK(scene.Read(17.9, around) == 1.0);
        CHECK(IsNear(scene.Read(27.0, around), 0.5));
        CHECK(IsNear(scene.Read(31.5, around), 0.25));
        CHECK(scene.Read(36.1, around) == 0.0 && scene.Read(120.0, around) == 0.0);
        CHECK(scene.Read(180.0, around) == 0.0);
    }

    // 크기 1은 반 바퀴다. 안쪽은 178도, 바깥은 179도에서 자른다.
    scene.SetNumber(ActiveSize, 9.0);
    scene.SetNumber(FalloffSize, 0.0);
    CHECK(scene.Read(177.9, 10.0) == 1.0 && IsNear(scene.Read(178.5, 10.0), 0.5));
    CHECK(scene.Read(179.1, 10.0) == 0.0 && scene.Read(180.0, 10.0) == 0.0);
    scene.SetNumber(ActiveSize, -3.0);
    CHECK(scene.Read(0.4, 10.0) == 1.0 && IsNear(scene.Read(1.0, 10.0), 0.5));
    CHECK(scene.Read(1.6, 10.0) == 0.0);
}

// 기본 Rotation Offset은 UE의 Euler (90, 0, 0)이다. X축을 읽으므로 쉬는 자세는 0이다.
TEST(RigPoseReader_ReadsTheOffsetDirection) {
    ReaderScene scene;
    CHECK(scene.Input(Offset).Get<Rotator<double>>().roll == 90.0);
    CHECK(scene.Read() == 0.0);
    const Vec3d wanted = Rotator<double>(0.0, 0.0, 90.0).ToQuaternion().RotateVector(UnitZ);
    CHECK(math::Abs(wanted.x) < 1.0e-12);
    Transform3d turned;
    turned.rotation = About(Cross(UnitX, wanted), 90.0);
    CHECK(scene.hierarchy.SetTransform(scene.head, turned, RigSpace::Local));
    CHECK(scene.Read() == 1.0);

    // 쉬는 방향을 읽으려면 Z축을 X축에 놓는다. 길이는 상관없다.
    ReaderScene resting;
    resting.Input(Offset).Get<Rotator<double>>() = Rotator<double>(-90.0, 0.0, 0.0);
    const Vec3d along = Rotator<double>(-90.0, 0.0, 0.0).ToQuaternion().RotateVector(UnitZ);
    resting.Input(Axis).Get<Vec3d>() = along * 40.0;
    CHECK(resting.Read() == 1.0);
}

// 폭과 높이는 양쪽을 따로 늘이고 줄인다. Flip은 양쪽을 맞바꾼다.
TEST(RigPoseReader_ScalesEachSide) {
    // 폭의 +, −, 높이의 +, − 쪽이다.
    constexpr double Sides[] = {0.0, 180.0, 90.0, 270.0};
    for (uint32 flips = 0; flips < 4; ++flips) {
        ReaderScene scene;
        scene.ReadZ();
        scene.Input(FlipWidth).Get<bool>() = flips % 2 == 1;
        scene.Input(FlipHeight).Get<bool>() = flips / 2 == 1;
        constexpr double ActiveScales[] = {1.5, 0.5, 0.0, 1.0};
        constexpr double FalloffScales[] = {1.0, 0.5, 1.0, -4.0};
        for (uint32 index = 0; index < 4; ++index) {
            scene.SetNumber(ActiveScale + index, ActiveScales[index]);
            scene.SetNumber(FalloffScale + index, FalloffScales[index]);
        }

        for (uint32 index = 0; index < 4; ++index) {
            const bool isFlipped = (index < 2 ? flips % 2 : flips / 2) == 1;
            const double side = Sides[isFlipped ? index ^ 1u : index];
            const double inner = 18.0 * ActiveScales[index];
            const double outer =
                inner + (36.0 - inner) * math::Clamp(FalloffScales[index], 0.0, 1.0);
            CHECK(inner == 0.0 || scene.Read(inner - 0.01, side) == 1.0);
            CHECK(scene.Read(outer + 0.01, side) == 0.0);
            // 배율이 0인 안쪽도 1만분의 1은 남으므로 조금 어긋난다.
            CHECK(outer - inner < 1.0 ||
                  math::Abs(scene.Read((inner + outer) * 0.5, side) - 0.5) < 1.0e-3);
        }
    }

    // 안쪽을 바깥보다 크게 늘여도 안쪽은 1이다.
    ReaderScene wide;
    wide.ReadZ();
    wide.SetNumber(ActiveScale, 4.0);
    CHECK(wide.Read(71.0, 0.0) == 1.0 && wide.Read(73.0, 0.0) == 0.0);
}

// 가장자리의 방향이 비스듬하면 타원이다.
TEST(RigPoseReader_UsesAnEllipse) {
    ReaderScene scene;
    scene.ReadZ();
    scene.SetNumber(ActiveScale, 2.0);
    scene.SetNumber(FalloffSize, 0.5);
    for (double around = 5.0; around < 90.0; around += 10.0) {
        const double angle = around * Pi / 180.0;
        const auto reach = [angle](double width, double height) noexcept {
            const double x = math::Cos(angle) / width;
            const double y = math::Sin(angle) / height;
            return 1.0 / math::Sqrt(x * x + y * y);
        };
        const double inner = reach(36.0, 18.0);
        const double outer = reach(90.0, 90.0);
        CHECK(scene.Read(inner - 0.01, around) == 1.0);
        CHECK(IsNear(scene.Read(inner + (outer - inner) * 0.3, around), 0.7));
        CHECK(scene.Read(outer + 0.01, around) == 0.0);
    }
}

// 배율이 서로 달라도 사분면을 넘거나 조금 기울일 때 값이 튀지 않는다.
TEST(RigPoseReader_ChangesSmoothly) {
    for (uint32 seed = 1; seed <= 20; ++seed) {
        SpatialRandom random(seed);
        ReaderScene scene;
        scene.ReadZ();
        scene.SetNumber(ActiveSize, random.Between(0.05, 0.2));
        scene.SetNumber(FalloffSize, random.Between(0.45, 0.9));
        for (uint32 index = 0; index < 4; ++index) {
            scene.SetNumber(ActiveScale + index, random.Between(0.3, 1.6));
            scene.SetNumber(FalloffScale + index, random.Between(0.4, 1.0));
        }

        const double tilt = random.Between(5.0, 90.0);
        double before = scene.Read(tilt, 0.0);
        for (uint32 step = 1; step <= 1440; ++step) {
            const double found = scene.Read(tilt, step * 0.25);
            CHECK(math::Abs(found - before) < 0.03);
            before = found;
        }
    }
}

// 부모와 함께 움직이면 그대로다. 크기와 거울은 방향을 바꾸지 않는다. Space를 주면 그것을 따른다.
TEST(RigPoseReader_FollowsItsSpace) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        ReaderScene own(false, random.Uniform(), random.Uniform());
        own.ReadZ();
        const double tilt = random.Between(19.0, 35.0);
        const double around = random.Between(0.0, 360.0);
        const double expected = 1.0 - (tilt - 18.0) / 18.0;
        CHECK(IsNear(own.Read(tilt, around), expected));
        CHECK(own.hierarchy.SetTransform(own.body, random.Uniform(), RigSpace::Global));
        CHECK(IsNear(own.Read(), expected));

        ReaderScene other(true, random.Uniform(), random.Uniform());
        other.ReadZ();
        const uint32 space = other.Bone("space", NoElement, random.Uniform());
        other.Aim(SpaceItem, space);
        CHECK(IsNear(other.Read(tilt, around), expected));
        // 부모와 요소가 돌아도 Space가 같이 돌지 않으면 바뀐다. 같이 돌면 되돌아온다.
        const Transform3d head = other.Global(other.head);
        const Transform3d before = other.Global(space);
        const Transform3d moved = random.Uniform();
        CHECK(other.hierarchy.SetTransform(other.head, PlaceRigTransform(head, moved),
                                           RigSpace::Global));
        CHECK(other.hierarchy.SetTransform(space, PlaceRigTransform(before, moved),
                                           RigSpace::Global));
        CHECK(IsNear(other.Read(), expected));
    }
}

TEST(RigPoseReader_ReportsWrongInputs) {
    ReaderScene scene;
    scene.ReadZ();
    CHECK(scene.Read() == 1.0);
    for (uint32 pin = ActiveSize; pin < FlipWidth; ++pin) {
        const double kept = scene.Input(pin).Get<double>();
        scene.SetNumber(pin, NotNumber);
        CHECK(scene.Fails(NotFinite));
        scene.SetNumber(pin, kept);
    }

    scene.Input(Axis).Get<Vec3d>() = Vec3d();
    CHECK(scene.Fails(Invalid));
    scene.Input(Axis).Get<Vec3d>() = Vec3d(0.0, Huge * 10.0, 0.0);
    CHECK(scene.Fails(NotFinite));
    scene.Input(Axis).Get<Vec3d>() = UnitZ;
    scene.Input(Offset).Get<Rotator<double>>().yaw = NotNumber;
    CHECK(scene.Fails(NotFinite));
    scene.Input(Offset).Get<Rotator<double>>().yaw = 0.0;
    CHECK(scene.Read() == 1.0);

    const RigElementKey missing{RigElementKind::Bone, scene.Text("missing")};
    scene.Input(Item).Get<RigElementRef>() = RigElementRef{missing};
    CHECK(scene.Fails(RigNodeError::MissingElement, missing));
    scene.Aim(Item, NoElement);
    CHECK(scene.Fails(RigNodeError::MissingElement));

    ReaderScene spaced(true);
    spaced.ReadZ();
    CHECK(spaced.Fails(RigNodeError::MissingElement));
    spaced.Aim(SpaceItem, spaced.body);
    CHECK(spaced.Read() == 1.0);
}

} // namespace rig_pose_reader_node_tests_file
