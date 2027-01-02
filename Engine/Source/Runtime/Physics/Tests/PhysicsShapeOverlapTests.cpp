// 장면 없이 두 형상의 겹침을 보는 시험이다(Docs/Design/PhysicsModule 15.10절).
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeOverlap.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>

namespace rocks::test::physics_shape_overlap_tests_file {

namespace {

constexpr double QuarterTurn = math::HalfPi<double>;

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 반폭이 half인 정육면체의 점이다.
SharedPtr<ConvexHullPoints> CubePoints(double half) noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    if (!points) {
        return {};
    }

    for (int corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                          (corner & 4) != 0 ? half : -half);
        if (!points.Value()->points.TryPushBack(point)) {
            return {};
        }
    }

    return Move(points.Value());
}

Transform At(const Vec3d& translation) noexcept {
    Transform place;
    place.translation = translation;
    return place;
}

// 겹침이면 1, 아니면 0, 오류면 -1이다.
int Overlap(const BodyShapeElement& first, const Transform& firstPlace,
            const BodyShapeElement& second, const Transform& secondPlace) noexcept {
    const PhysicsSettings settings;
    auto result =
        OverlapsBodyShapes(Span<const BodyShapeElement>(&first, 1), firstPlace,
                           Span<const BodyShapeElement>(&second, 1), secondPlace, settings);
    return result ? (result.Value() ? 1 : 0) : -1;
}

} // namespace

} // namespace rocks::test::physics_shape_overlap_tests_file

using namespace rocks;
using namespace rocks::test::physics_shape_overlap_tests_file;

// 어느 종류든 X로 반폭 10 cm인 형상 둘이다. 19 cm 떨어지면 겹치고 21 cm 떨어지면 겹치지 않는다.
TEST(PhysicsShapeOverlap_EveryKindPair) {
    const BodyShapeElement shapes[] = {
        BodyShapeElement::Box(Vec3d(10.0, 10.0, 10.0)),
        BodyShapeElement::Sphere(10.0),
        BodyShapeElement::Capsule(10.0, 20.0),
        BodyShapeElement::Cylinder(10.0, 20.0),
        BodyShapeElement::RuntimeConvex(CubePoints(10.0)),
    };
    for (const BodyShapeElement& first : shapes) {
        for (const BodyShapeElement& second : shapes) {
            CHECK(Overlap(first, Transform(), second, At(Vec3d(19.0, 0.0, 0.0))) == 1);
            CHECK(Overlap(first, Transform(), second, At(Vec3d(21.0, 0.0, 0.0))) == 0);
        }
    }
}

// 회전은 형상과 원소의 자리에 모두 걸린다. 배율은 형상에 곱한다.
TEST(PhysicsShapeOverlap_UsesThePlace) {
    const BodyShapeElement ball = BodyShapeElement::Sphere(5.0);
    BodyShapeElement arm = BodyShapeElement::Box(Vec3d(50.0, 2.0, 2.0));
    const Transform ahead = At(Vec3d(0.0, 40.0, 0.0));
    CHECK(Overlap(arm, Transform(), ball, ahead) == 0);

    Transform turned;
    turned.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), QuarterTurn);
    CHECK(Overlap(arm, turned, ball, ahead) == 1);

    // 원소 중심 X 30은 90도 돌면 Y 30으로 간다.
    BodyShapeElement offset = BodyShapeElement::Sphere(6.0);
    offset.center = Vec3d(30.0, 0.0, 0.0);
    CHECK(Overlap(offset, turned, ball, ahead) == 1);
    CHECK(Overlap(offset, Transform(), ball, ahead) == 0);

    Transform grown;
    grown.scale = Vec3d(3.0, 3.0, 3.0);
    const Transform away = At(Vec3d(0.0, 0.0, 18.0));
    CHECK(Overlap(ball, Transform(), ball, away) == 0);
    CHECK(Overlap(ball, grown, ball, away) == 1);
}

// 질량 중심이 원점이 아닌 형상과, 원점에서 아주 먼 자리다.
TEST(PhysicsShapeOverlap_CompoundFarAway) {
    BodyShapeElement pair[] = {BodyShapeElement::Sphere(5.0), BodyShapeElement::Sphere(5.0)};
    pair[1].center = Vec3d(100.0, 0.0, 0.0);
    const BodyShapeElement ball = BodyShapeElement::Sphere(5.0);
    const Vec3d origin(5.0e7, -3.0e7, 2.0e7);
    const PhysicsSettings settings;
    const auto overlaps = [&](double x) {
        auto result = OverlapsBodyShapes(Span<const BodyShapeElement>(pair, 2), At(origin),
                                         Span<const BodyShapeElement>(&ball, 1),
                                         At(origin + Vec3d(x, 0.0, 0.0)), settings);
        return result ? (result.Value() ? 1 : 0) : -1;
    };
    CHECK(overlaps(9.5) == 1);
    CHECK(overlaps(50.0) == 0);
    CHECK(overlaps(90.5) == 1);
    CHECK(overlaps(110.5) == 0);
}

TEST(PhysicsShapeOverlap_RejectsBadInput) {
    const BodyShapeElement ball = BodyShapeElement::Sphere(5.0);
    const PhysicsSettings settings;
    auto empty = OverlapsBodyShapes({}, Transform(), Span<const BodyShapeElement>(&ball, 1),
                                    Transform(), settings);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);

    Transform broken;
    broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(Overlap(ball, broken, ball, Transform()) == -1);
    CHECK(Overlap(BodyShapeElement(), Transform(), ball, Transform()) == -1);
}
