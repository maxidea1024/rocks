#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Collision/CollisionEditing.h>
#include <MeshTools/Collision/CollisionFit.h>
#include <MeshTools/Collision/CollisionHull.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 단순 충돌 맞추기와 고치기 시험이다(Docs/Design/MeshEditor 16.2절 MX8a). 기대 값은 손으로 구한
// 것이다.
using namespace rocks;
namespace collision_editing_tests_file {

namespace {

constexpr double FitTolerance = 1.0e-3;
constexpr double PoseTolerance = 1.0e-9;
// k-DOP이 꼭짓점을 합치는 거리다. 겉은 그만큼까지 안으로 들어올 수 있다.
constexpr double KDopSnap = 0.1;
constexpr usize CloudPoints = 200;
constexpr int32 CloudSeed = 20261224;

// 한 변 100의 정육면체 꼭짓점이다.
constexpr Vec3 CubePoints[] = {Vec3(-50.0f, -50.0f, -50.0f), Vec3(50.0f, -50.0f, -50.0f),
                               Vec3(-50.0f, 50.0f, -50.0f),  Vec3(50.0f, 50.0f, -50.0f),
                               Vec3(-50.0f, -50.0f, 50.0f),  Vec3(50.0f, -50.0f, 50.0f),
                               Vec3(-50.0f, 50.0f, 50.0f),   Vec3(50.0f, 50.0f, 50.0f)};

constexpr CollisionKDop AllKDops[] = {CollisionKDop::TenX, CollisionKDop::TenY, CollisionKDop::TenZ,
                                      CollisionKDop::Eighteen, CollisionKDop::TwentySix};

bool Near(double a, double b, double tolerance = FitTolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

// 삼각형이 모두 바깥을 보는 닫힌 hull의 부피다(안쪽을 보는 삼각형이 있으면 준다).
double HullVolume(const ConvexGeometry& hull) noexcept {
    double volume = 0.0;
    for (usize corner = 0; corner + 2 < hull.indices.Size(); corner += 3) {
        const Vec3d& a = hull.vertices[hull.indices[corner]];
        const Vec3d& b = hull.vertices[hull.indices[corner + 1]];
        const Vec3d& c = hull.vertices[hull.indices[corner + 2]];
        volume -= Dot(a, Cross(b, c)) / 6.0;
    }

    return volume;
}

// 삼각형 평면마다 point가 안쪽(tolerance 안)인지다.
bool HullContains(const ConvexGeometry& hull, const Vec3d& point, double tolerance) noexcept {
    for (usize corner = 0; corner + 2 < hull.indices.Size(); corner += 3) {
        const Vec3d& a = hull.vertices[hull.indices[corner]];
        const Vec3d& b = hull.vertices[hull.indices[corner + 1]];
        const Vec3d& c = hull.vertices[hull.indices[corner + 2]];
        const Vec3d outward = Cross(c - a, b - a);
        const double length = outward.Length();
        if (length > 0.0 && Dot(outward, point - a) / length > tolerance) {
            return false;
        }
    }

    return true;
}

// 종류마다 형상 하나씩이다(k번째 형상의 중심은 (10k, 0, 0)).
bool FillShapes(SimpleCollision& collision) noexcept {
    CollisionSphere sphere;
    sphere.radius = 10.0f;
    CollisionBox box;
    box.center = Vec3d(10.0, 0.0, 0.0);
    box.size = Vec3d(20.0, 40.0, 60.0);
    CollisionCapsule capsule;
    capsule.center = Vec3d(20.0, 0.0, 0.0);
    capsule.rotation = Rotator<double>(90.0, 0.0, 0.0);
    capsule.radius = 5.0f;
    capsule.length = 30.0f;
    CollisionTaperedCapsule tapered;
    tapered.center = Vec3d(30.0, 0.0, 0.0);
    tapered.radius0 = 4.0f;
    tapered.radius1 = 8.0f;
    tapered.length = 20.0f;
    CollisionCylinder cylinder;
    cylinder.center = Vec3d(40.0, 0.0, 0.0);
    cylinder.radius = 6.0f;
    cylinder.length = 10.0f;
    CollisionConvex convex;
    convex.transform.translation = Vec3d(50.0, 0.0, 0.0);
    convex.transform.scale = Vec3d(1.0, 2.0, -1.0);
    return collision.spheres.TryPushBack(sphere) && collision.boxes.TryPushBack(box) &&
           collision.capsules.TryPushBack(capsule) &&
           collision.taperedCapsules.TryPushBack(tapered) &&
           collision.cylinders.TryPushBack(cylinder) && collision.convexes.TryPushBack(convex);
}

constexpr CollisionShapeRef AllShapes[] = {
    {SimpleCollisionShapeKind::Sphere, 0},   {SimpleCollisionShapeKind::Box, 0},
    {SimpleCollisionShapeKind::Capsule, 0},  {SimpleCollisionShapeKind::TaperedCapsule, 0},
    {SimpleCollisionShapeKind::Cylinder, 0}, {SimpleCollisionShapeKind::Convex, 0}};
constexpr CollisionShapeRef MissingShapes[] = {{SimpleCollisionShapeKind::None, 0},
                                               {SimpleCollisionShapeKind::Box, 1},
                                               {SimpleCollisionShapeKind::Convex, 1}};

bool IsBounds(const Optional<Box<double>>& bounds, const Vec3d& low, const Vec3d& high) noexcept {
    return bounds.HasValue() && bounds.Value().min.Equals(low, FitTolerance) &&
           bounds.Value().max.Equals(high, FitTolerance);
}

} // namespace

// 상자는 배율을 곱한 점의 경계다. 다른 필드는 그대로 두고, 두께 0은 하한으로 올린다.
TEST(CollisionFit_Box) {
    const Vec3 points[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(5.0f, -4.0f, 3.0f)};
    CollisionBox box;
    box.contributeToMass = false;
    box.rotation = Rotator<double>(10.0, 20.0, 30.0);
    REQUIRE(FitCollisionBox({.positions = points, .scale = Vec3d(2.0, -1.0, 1.0)}, box));
    CHECK(box.center == Vec3d(6.0, 1.0, 3.0));
    CHECK(box.rotation == Rotator<double>());
    CHECK(box.size.x == 8.0 && box.size.y == 6.0 && Near(box.size.z, 2.0e-4, 1.0e-12));
    CHECK(!box.contributeToMass);

    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(collision.boxes.TryPushBack(box));
    CHECK(ValidateSimpleCollision(collision));
}

// 점이 없거나, 유한하지 않거나, 크기를 정할 수 없는 입력은 거짓이고 결과는 그대로다.
TEST(CollisionFit_RejectsBadPoints) {
    SystemAllocator allocator;
    const float infinity = platform::PlatformMath::Infinity<float>();
    const Vec3 broken[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, infinity, 0.0f)};
    const Vec3 single[] = {Vec3(3.0f, 4.0f, 5.0f)};
    CollisionBox box;
    CollisionSphere sphere;
    CollisionCapsule capsule;
    ConvexGeometry hull(allocator);
    for (const Span<const Vec3> points : {Span<const Vec3>(), Span<const Vec3>(broken)}) {
        CHECK(!FitCollisionBox({.positions = points}, box));
        CHECK(!FitCollisionSphere({.positions = points}, sphere));
        CHECK(!FitCollisionCapsule({.positions = points}, capsule));
        auto built = FitCollisionKDop({.positions = points}, CollisionKDop::TenX, hull);
        CHECK(built && !built.Value() && hull.vertices.IsEmpty() && hull.indices.IsEmpty());
    }

    CHECK(!FitCollisionSphere({.positions = single}, sphere));
    CHECK(!FitCollisionCapsule({.positions = single}, capsule));
    CHECK(box.size == Vec3d(1.0, 1.0, 1.0) && sphere.radius == 1.0f && capsule.length == 1.0f);
    CHECK(FitCollisionBox({.positions = single}, box));
    CHECK(box.center == Vec3d(3.0, 4.0, 5.0));
}

// 두 방법 가운데 작은 구다.
TEST(CollisionFit_SphereTakesSmaller) {
    CollisionSphere sphere;
    // 정육면체는 상자 중심에서 재는 쪽이 꼭 맞는다(반지름 50√3).
    REQUIRE(FitCollisionSphere({.positions = CubePoints}, sphere));
    CHECK(sphere.center.Equals(Vec3d(), FitTolerance));
    CHECK(Near(static_cast<double>(sphere.radius), 50.0 * math::Sqrt(3.0)));

    // (0,0)·(6,0)·(3,3)·(3,−1): 상자 중심 (3, 1)에서는 √10이지만, Ritter는 X 끝 두 점에서 중심
    // (3, 0) 반지름 3으로 모두 덮는다.
    const Vec3 lopsided[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(6.0f, 0.0f, 0.0f), Vec3(3.0f, 3.0f, 0.0f),
                             Vec3(3.0f, -1.0f, 0.0f)};
    REQUIRE(FitCollisionSphere({.positions = lopsided}, sphere));
    CHECK(sphere.center.Equals(Vec3d(3.0, 0.0, 0.0), FitTolerance));
    CHECK(Near(static_cast<double>(sphere.radius), 3.0));
    // 배율도 같은 비율로 따라간다.
    REQUIRE(FitCollisionSphere({.positions = lopsided, .scale = Vec3d(2.0, 2.0, 2.0)}, sphere));
    CHECK(sphere.center.Equals(Vec3d(6.0, 0.0, 0.0), FitTolerance));
    CHECK(Near(static_cast<double>(sphere.radius), 6.0));
}

// 캡슐은 가장 긴 축을 따라 눕는다. 끝점이 축 위에 있으면 원기둥 길이는 전체 길이에서 지름을 뺀
// 값이다.
TEST(CollisionFit_CapsuleFollowsLongestAxis) {
    const Vec3 points[] = {Vec3(-40.0f, 0.0f, 0.0f), Vec3(40.0f, 0.0f, 0.0f),
                           Vec3(0.0f, 10.0f, 0.0f),  Vec3(0.0f, -10.0f, 0.0f),
                           Vec3(0.0f, 0.0f, 10.0f),  Vec3(0.0f, 0.0f, -10.0f)};
    CollisionCapsule capsule;
    REQUIRE(FitCollisionCapsule({.positions = points}, capsule));
    CHECK(capsule.center == Vec3d() && capsule.radius == 10.0f);
    CHECK(Near(static_cast<double>(capsule.length), 60.0));
    const Vec3d axisX = capsule.rotation.RotateVector(Vec3d(0.0, 0.0, 1.0));
    CHECK(Near(math::Abs(axisX.x), 1.0));

    Vec3 turned[6];
    for (usize index = 0; index < 6; ++index) {
        turned[index] = Vec3(points[index].y, points[index].x, points[index].z);
    }
    REQUIRE(FitCollisionCapsule({.positions = turned}, capsule));
    CHECK(Near(math::Abs(capsule.rotation.RotateVector(Vec3d(0.0, 0.0, 1.0)).y), 1.0));

    for (usize index = 0; index < 6; ++index) {
        turned[index] = Vec3(points[index].z, points[index].y, points[index].x);
    }
    REQUIRE(FitCollisionCapsule({.positions = turned}, capsule));
    CHECK(capsule.rotation == Rotator<double>());
    CHECK(Near(static_cast<double>(capsule.length), 60.0));

    // 정팔면체는 길이가 0인 캡슐(구)이다. 충돌 자료가 받는다.
    const Vec3 ball[] = {Vec3(-10.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                         Vec3(0.0f, 10.0f, 0.0f),  Vec3(0.0f, -10.0f, 0.0f),
                         Vec3(0.0f, 0.0f, 10.0f),  Vec3(0.0f, 0.0f, -10.0f)};
    REQUIRE(FitCollisionCapsule({.positions = ball}, capsule));
    CHECK(capsule.radius == 10.0f && Near(static_cast<double>(capsule.length), 0.0));

    // 중심에도 배율을 곱한다. X 20–180, Y −15–5, Z −10–10이다.
    const Vec3 offCenter[] = {Vec3(10.0f, 5.0f, 0.0f),  Vec3(90.0f, 5.0f, 0.0f),
                              Vec3(50.0f, 15.0f, 0.0f), Vec3(50.0f, -5.0f, 0.0f),
                              Vec3(50.0f, 5.0f, 10.0f), Vec3(50.0f, 5.0f, -10.0f)};
    REQUIRE(FitCollisionCapsule({.positions = offCenter, .scale = Vec3d(2.0, -1.0, 1.0)}, capsule));
    CHECK(capsule.center.Equals(Vec3d(100.0, -5.0, 0.0), FitTolerance));
    CHECK(capsule.radius == 10.0f && Near(static_cast<double>(capsule.length), 140.0));

    // 긴 축 끝의 모서리 점은 반구가 덮을 때까지 길이를 늘린다. 반지름 10에서 (40, 10)은 끝 반구의
    // 중심이 x = 40이어야 닿는다.
    const Vec3 corner[] = {Vec3(-40.0f, -10.0f, 0.0f), Vec3(40.0f, 10.0f, 0.0f),
                           Vec3(-40.0f, 10.0f, 0.0f), Vec3(40.0f, -10.0f, 0.0f)};
    REQUIRE(FitCollisionCapsule({.positions = corner}, capsule));
    CHECK(Near(static_cast<double>(capsule.radius), 10.0));
    CHECK(Near(static_cast<double>(capsule.length), 80.0));
}

// 구와 k-DOP은 흩어진 점을 모두 덮고, 결과가 충돌 자료 규칙을 지킨다.
TEST(CollisionFit_CoversPointCloud) {
    SystemAllocator allocator;
    RandomStream random(CloudSeed);
    Vec3 cloud[CloudPoints];
    for (Vec3& point : cloud) {
        point = Vec3(random.NextFloatInRange(-80.0f, 120.0f), random.NextFloatInRange(10.0f, 30.0f),
                     random.NextFloatInRange(-5.0f, 60.0f));
    }

    const CollisionFitPoints points{.positions = cloud, .scale = Vec3d(1.5, -2.0, 1.0)};
    CollisionSphere sphere;
    REQUIRE(FitCollisionSphere(points, sphere));
    for (const Vec3& point : cloud) {
        const Vec3d scaled = Vec3d(point) * points.scale;
        CHECK((scaled - sphere.center).Length() <=
              static_cast<double>(sphere.radius) + FitTolerance);
    }

    for (const CollisionKDop directions : AllKDops) {
        ConvexGeometry hull(allocator);
        auto built = FitCollisionKDop(points, directions, hull);
        REQUIRE(built && built.Value());
        CHECK(ValidateConvexGeometry(hull));
        CHECK(HullVolume(hull) > 0.0);
        bool contains = true;
        for (const Vec3& point : cloud) {
            contains = contains && HullContains(hull, Vec3d(point) * points.scale, FitTolerance);
        }
        CHECK(contains);
    }
}

// 정육면체의 k-DOP이다. 평면은 0.1 밖이다. 10·18DOP의 모서리 평면은 정육면체 모서리에서 0.1
// 밖이라 상자 모서리를 아주 조금 깎는다.
TEST(CollisionFit_KDopOfCube) {
    SystemAllocator allocator;
    for (const CollisionKDop directions : AllKDops) {
        ConvexGeometry hull(allocator);
        auto built = FitCollisionKDop({.positions = CubePoints}, directions, hull);
        REQUIRE(built && built.Value());
        Box<double> bounds = Box<double>::Empty();
        for (const Vec3d& vertex : hull.vertices) {
            bounds.min = ComponentMin(bounds.min, vertex);
            bounds.max = ComponentMax(bounds.max, vertex);
        }

        CHECK(bounds.max.Equals(Vec3d(50.1, 50.1, 50.1), KDopSnap));
        CHECK(bounds.min.Equals(Vec3d(-50.1, -50.1, -50.1), KDopSnap));
        const double volume = HullVolume(hull);
        CHECK(volume > 100.0 * 100.0 * 100.0 && volume < 100.2 * 100.2 * 100.2);
        CHECK(HullContains(hull, Vec3d(50.0, 50.0, 50.0), FitTolerance));
        CHECK(!HullContains(hull, Vec3d(50.2, 0.0, 0.0), 0.0));
        // 깎인 모서리의 점들은 0.1보다 가까워 하나로 합쳐진다.
        CHECK(hull.vertices.Size() == 8);
    }

    // X를 따라가는 마름모 기둥이다. 10DOP-X의 비스듬한 평면이 옆면과 나란하다.
    const Vec3 prism[] = {Vec3(-50.0f, 50.0f, 0.0f), Vec3(-50.0f, -50.0f, 0.0f),
                          Vec3(-50.0f, 0.0f, 50.0f), Vec3(-50.0f, 0.0f, -50.0f),
                          Vec3(50.0f, 50.0f, 0.0f),  Vec3(50.0f, -50.0f, 0.0f),
                          Vec3(50.0f, 0.0f, 50.0f),  Vec3(50.0f, 0.0f, -50.0f)};
    ConvexGeometry along(allocator);
    ConvexGeometry across(allocator);
    REQUIRE(FitCollisionKDop({.positions = prism}, CollisionKDop::TenX, along).Value());
    REQUIRE(FitCollisionKDop({.positions = prism}, CollisionKDop::TenY, across).Value());
    // 마름모 넓이 5000 × 길이 100이다. 10DOP-Y는 이 옆면을 따르지 못해 상자에 가깝다.
    CHECK(Near(HullVolume(along), 500000.0, 5000.0));
    CHECK(HullVolume(across) > 900000.0);
}

// 평평하거나 아주 작은 메시도 평면을 민 만큼 부피가 생긴다.
TEST(CollisionFit_KDopOfFlatAndTiny) {
    SystemAllocator allocator;
    const Vec3 flat[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(100.0f, 0.0f, 0.0f), Vec3(0.0f, 100.0f, 0.0f),
                         Vec3(100.0f, 100.0f, 0.0f)};
    const Vec3 tiny[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.01f, 0.0f, 0.0f), Vec3(0.0f, 0.01f, 0.0f)};
    for (const Span<const Vec3> points : {Span<const Vec3>(flat), Span<const Vec3>(tiny)}) {
        ConvexGeometry hull(allocator);
        auto built = FitCollisionKDop({.positions = points}, CollisionKDop::TenZ, hull);
        REQUIRE(built && built.Value());
        CHECK(ValidateConvexGeometry(hull));
        for (const Vec3& point : points) {
            CHECK(HullContains(hull, Vec3d(point), FitTolerance));
        }
    }
}

TEST(CollisionFit_KDopAllocationFailure) {
    SystemAllocator backing;
    bool finished = false;
    for (uint64 attempt = 1; attempt < 5000 && !finished; ++attempt) {
        test::NFailAllocator allocator(backing);
        ConvexGeometry hull(allocator);
        allocator.FailOnAttempt(attempt);
        auto built = FitCollisionKDop({.positions = CubePoints}, CollisionKDop::TwentySix, hull);
        finished = built.IsOk();
        if (!finished) {
            CHECK(built.Error() == ErrorCode::OutOfMemory);
            CHECK(hull.vertices.IsEmpty() && hull.indices.IsEmpty());
        }
    }

    CHECK(finished);
}

// 삼각형이 있으면 그대로 두고, 없으면 바깥을 보는 삼각형을 구한다. 먼 자리의 점도 같다.
TEST(CollisionHull_Complete) {
    SystemAllocator allocator;
    ConvexGeometry hull(allocator);
    const Vec3d far0(1.0e7, -2.0e7, 5.0e6);
    for (const Vec3& point : CubePoints) {
        REQUIRE(hull.vertices.TryPushBack(Vec3d(point) + far0));
    }
    // 안쪽 점은 쓰이지 않는다.
    REQUIRE(hull.vertices.TryPushBack(far0));
    auto completed = CompleteCollisionHull(hull);
    REQUIRE(completed && completed.Value());
    CHECK(hull.indices.Size() == 36 && ValidateConvexGeometry(hull));
    bool inner = false;
    for (const uint32 index : hull.indices) {
        inner = inner || index == 8;
    }
    CHECK(!inner);
    for (Vec3d& vertex : hull.vertices) {
        vertex -= far0;
    }
    CHECK(Near(HullVolume(hull), 1.0e6));

    REQUIRE(hull.indices.TryResize(3));
    completed = CompleteCollisionHull(hull);
    CHECK(completed && completed.Value() && hull.indices.Size() == 3);

    const Vec3d square[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                            Vec3d(1.0, 1.0, 0.0)};
    Array<uint32> triangles(allocator);
    REQUIRE(triangles.TryPushBack(7u));
    auto built = BuildCollisionHullTriangles(square, triangles);
    CHECK(built && !built.Value() && triangles.IsEmpty());
    built = BuildCollisionHullTriangles({}, triangles);
    CHECK(built && !built.Value());
}

TEST(CollisionHull_AllocationFailure) {
    SystemAllocator backing;
    bool finished = false;
    for (uint64 attempt = 1; attempt < 5000 && !finished; ++attempt) {
        test::NFailAllocator allocator(backing);
        ConvexGeometry hull(allocator);
        for (const Vec3& point : CubePoints) {
            REQUIRE(hull.vertices.TryPushBack(Vec3d(point)));
        }
        allocator.FailOnAttempt(attempt);
        auto completed = CompleteCollisionHull(hull);
        finished = completed.IsOk();
        if (!finished) {
            CHECK(completed.Error() == ErrorCode::OutOfMemory);
            CHECK(hull.vertices.Size() == 8 && hull.indices.IsEmpty());
        }
    }
    CHECK(finished);
}

// 종류마다 자세를 읽고 쓴다. 옮기기만 하면 각도 표현이 그대로다.
TEST(CollisionEditing_Transform) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(FillShapes(collision));
    const Quatd turn = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    double x = 0.0;
    for (const CollisionShapeRef& shape : AllShapes) {
        REQUIRE(HasCollisionShape(collision, shape));
        Optional<Transform> pose = CollisionShapeTransform(collision, shape);
        REQUIRE(pose.HasValue());
        CHECK(pose.Value().translation == Vec3d(x, 0.0, 0.0));
        x += 10.0;

        pose.Value().translation += Vec3d(0.0, 1.0, 2.0);
        REQUIRE(SetCollisionShapeTransform(collision, shape, pose.Value()));
        CHECK(CollisionShapeTransform(collision, shape).Value().translation ==
              pose.Value().translation);
    }
    CHECK(collision.capsules[0].rotation == Rotator<double>(90.0, 0.0, 0.0));
    CHECK(collision.convexes[0].transform.scale == Vec3d(1.0, 2.0, -1.0));

    for (const CollisionShapeRef& shape : AllShapes) {
        Transform pose = CollisionShapeTransform(collision, shape).Value();
        // 길이가 1이 아닌 회전도 단위로 고친다.
        pose.rotation = Quatd(turn.x * 2.0, turn.y * 2.0, turn.z * 2.0, turn.w * 2.0);
        REQUIRE(SetCollisionShapeTransform(collision, shape, pose));
    }
    CHECK(collision.boxes[0].rotation.Equals(Rotator<double>(0.0, 90.0, 0.0), 1.0e-6));
    const Quatd& stored = collision.convexes[0].transform.rotation;
    CHECK(Near(stored.z, turn.z, PoseTolerance) && Near(stored.w, turn.w, PoseTolerance));

    // convex의 크기는 0이 되지 않는다. 부호는 바꾸기 전 것이다.
    Transform flat = CollisionShapeTransform(collision, AllShapes[5]).Value();
    flat.scale = Vec3d(0.0, 1.0, 0.0);
    REQUIRE(SetCollisionShapeTransform(collision, AllShapes[5], flat));
    CHECK(collision.convexes[0].transform.scale == Vec3d(1.0e-4, 1.0, -1.0e-4));

    Transform bad;
    bad.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(!SetCollisionShapeTransform(collision, AllShapes[1], bad));
    bad = Transform();
    bad.translation.x = platform::PlatformMath::Infinity<double>();
    CHECK(!SetCollisionShapeTransform(collision, AllShapes[1], bad));
    for (const CollisionShapeRef& shape : MissingShapes) {
        CHECK(!HasCollisionShape(collision, shape));
        CHECK(!CollisionShapeTransform(collision, shape).HasValue());
        CHECK(!SetCollisionShapeTransform(collision, shape, Transform()));
        CHECK(!ScaleCollisionShape(collision, shape, Vec3d(1.0, 1.0, 1.0), 10.0));
        CHECK(!OverlapsCollisionShape(collision, shape));
        CHECK(!CollisionShapeBounds(collision, shape, {}).HasValue());
    }
}

// UE ScaleElem의 규칙이다. meshRadius 10이라 0.1이 1 cm다.
TEST(CollisionEditing_Scale) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(FillShapes(collision));
    const Vec3d delta(0.1, -0.2, 0.3);
    for (const CollisionShapeRef& shape : AllShapes) {
        REQUIRE(ScaleCollisionShape(collision, shape, delta, 10.0));
    }
    CHECK(Near(static_cast<double>(collision.spheres[0].radius), 13.0));
    CHECK(collision.boxes[0].size.Equals(Vec3d(22.0, 36.0, 66.0), PoseTolerance));
    // 반지름 5 − 2, 길이 30 + 3 + 2다.
    CHECK(Near(static_cast<double>(collision.capsules[0].radius), 3.0));
    CHECK(Near(static_cast<double>(collision.capsules[0].length), 35.0));
    // 반지름 4 + 1·8 − 2, 길이 20 + 3 + (−1 + 2) / 2다.
    CHECK(Near(static_cast<double>(collision.taperedCapsules[0].radius0), 5.0));
    CHECK(Near(static_cast<double>(collision.taperedCapsules[0].radius1), 6.0));
    CHECK(Near(static_cast<double>(collision.taperedCapsules[0].length), 23.5));
    CHECK(Near(static_cast<double>(collision.cylinders[0].radius), 4.0));
    CHECK(Near(static_cast<double>(collision.cylinders[0].length), 13.0));
    CHECK(collision.convexes[0].transform.scale.Equals(Vec3d(1.1, 1.8, -0.7), PoseTolerance));

    // 아주 줄이면 하한에서 멈춘다. convex는 부호가 바뀔 수 있지만 0은 되지 않는다.
    for (const CollisionShapeRef& shape : AllShapes) {
        REQUIRE(ScaleCollisionShape(collision, shape, Vec3d(-1.1, -100.0, -100.0), 10.0));
    }
    CHECK(collision.spheres[0].radius == CollisionShapeMinSize);
    CHECK(collision.capsules[0].radius == CollisionShapeMinSize);
    CHECK(collision.capsules[0].length == 0.0f);
    CHECK(collision.cylinders[0].length == CollisionShapeMinSize);
    CHECK(math::Abs(collision.convexes[0].transform.scale.x) >= 1.0e-4);
    CHECK(ValidateSimpleCollision(collision));

    // 세 번 더해 0에 닿으면 반올림 오차의 부호를 따르지 않는다.
    collision.convexes[0].transform.scale = Vec3d(0.3, 1.0, 1.0);
    for (uint32 step = 0; step < 3; ++step) {
        REQUIRE(ScaleCollisionShape(collision, AllShapes[5], Vec3d(-0.1, 0.0, 0.0), 10.0));
    }
    CHECK(collision.convexes[0].transform.scale.x == 1.0e-4);

    const float radius = collision.spheres[0].radius;
    CHECK(!ScaleCollisionShape(collision, AllShapes[0], delta,
                               platform::PlatformMath::Infinity<double>()));
    CHECK(!ScaleCollisionShape(collision, AllShapes[0], Vec3d(1.0, 0.0, 0.0), 1.0e300));
    CHECK(collision.spheres[0].radius == radius);
}

// 되돌리기는 가리킨 형상만 앞의 값으로 바꾼다. 어느 한쪽에 없으면 그대로다.
TEST(CollisionEditing_CopyAndRestore) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(FillShapes(collision));
    SimpleCollision saved(allocator);
    CollisionSphere extra;
    REQUIRE(saved.spheres.TryPushBack(extra) && saved.spheres.TryPushBack(extra));
    REQUIRE(CopySimpleCollision(collision, saved));
    CHECK(saved.spheres.Size() == 1 && saved.boxes.Size() == 1 && saved.capsules.Size() == 1 &&
          saved.taperedCapsules.Size() == 1 && saved.cylinders.Size() == 1 &&
          saved.convexes.Size() == 1);

    Transform moved[6];
    for (usize index = 0; index < 6; ++index) {
        const auto pose = CollisionShapeTransform(collision, AllShapes[index]);
        REQUIRE(pose.HasValue());
        moved[index] = pose.Value();
        moved[index].translation = moved[index].translation + Vec3d(5.0, 6.0, 7.0);
        REQUIRE(SetCollisionShapeTransform(collision, AllShapes[index], moved[index]));
    }

    for (usize index = 0; index < 6; ++index) {
        REQUIRE(RestoreCollisionShape(collision, saved, AllShapes[index]));
        for (usize other = 0; other < 6; ++other) {
            const Vec3d place = CollisionShapeTransform(collision, AllShapes[other])
                                    .ValueOr(Transform())
                                    .translation;
            const Vec3d expected = other <= index ? moved[other].translation - Vec3d(5.0, 6.0, 7.0)
                                                  : moved[other].translation;
            CHECK(place.Equals(expected, PoseTolerance));
        }
    }

    const SimpleCollision empty(allocator);
    CollisionShapeRef missing = AllShapes[0];
    missing.index = 1;
    CHECK(!RestoreCollisionShape(collision, empty, AllShapes[0]) &&
          !RestoreCollisionShape(collision, saved, missing) &&
          !RestoreCollisionShape(collision, saved, {}));
    CHECK(collision.spheres.Size() == 1);

    bool finished = false;
    for (uint64 attempt = 1; attempt < 20 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        SimpleCollision copy(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> copied = CopySimpleCollision(collision, copy);
        finished = copied.IsOk();
        if (!finished) {
            CHECK(copied.Error() == ErrorCode::OutOfMemory && copy.spheres.IsEmpty() &&
                  copy.convexes.IsEmpty());
        }
    }

    CHECK(finished);
}

// 같은 자세의 같은 종류만 겹친다. 새 형상은 빈 자리까지 밀린다.
TEST(CollisionEditing_OverlapAndSeparate) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    CollisionBox box;
    CollisionSphere sphere;
    REQUIRE(collision.spheres.TryPushBack(sphere) && collision.boxes.TryPushBack(box));
    CHECK(!OverlapsCollisionShape(collision, {SimpleCollisionShapeKind::Box, 0}));

    box.center = Vec3d(10.0, 10.0, 10.0);
    REQUIRE(collision.boxes.TryPushBack(box));
    box.center = Vec3d();
    // 크기가 달라도 자세가 같으면 겹친다.
    box.size = Vec3d(5.0, 5.0, 5.0);
    REQUIRE(collision.boxes.TryPushBack(box));
    const CollisionShapeRef added{SimpleCollisionShapeKind::Box, 2};
    CHECK(OverlapsCollisionShape(collision, added));
    CHECK(SeparateCollisionShape(collision, added, Vec3d(10.0, 10.0, 10.0)));
    CHECK(collision.boxes[2].center == Vec3d(20.0, 20.0, 20.0));
    CHECK(!OverlapsCollisionShape(collision, added));

    // 움직이지 않는 step도 끝나고, 아직 겹친다고 알린다.
    collision.boxes[2].center = Vec3d();
    CHECK(!SeparateCollisionShape(collision, added, Vec3d()));
    CHECK(!SeparateCollisionShape(collision, {SimpleCollisionShapeKind::Box, 9}, Vec3d::One()));
    CHECK(OverlapsCollisionShape(collision, added));

    collision.boxes[2].rotation.yaw = 45.0;
    CHECK(!OverlapsCollisionShape(collision, added));
}

TEST(CollisionEditing_Bounds) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(FillShapes(collision));
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[0], {}), Vec3d(-10.0, -10.0, -10.0),
                   Vec3d(10.0, 10.0, 10.0)));
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[1], {}), Vec3d(0.0, -20.0, -30.0),
                   Vec3d(20.0, 20.0, 30.0)));
    // 90도 돌리면 X와 Y가 바뀐다.
    collision.boxes[0].rotation.yaw = 90.0;
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[1], {}), Vec3d(-10.0, -10.0, -30.0),
                   Vec3d(30.0, 10.0, 30.0)));
    // X로 누운 캡슐이다.
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[2], {}), Vec3d(0.0, -5.0, -5.0),
                   Vec3d(40.0, 5.0, 5.0)));
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[3], {}), Vec3d(22.0, -8.0, -18.0),
                   Vec3d(38.0, 8.0, 14.0)));
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[4], {}), Vec3d(34.0, -6.0, -5.0),
                   Vec3d(46.0, 6.0, 5.0)));
    const Vec3d vertices[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)};
    CHECK(IsBounds(CollisionShapeBounds(collision, AllShapes[5], vertices), Vec3d(50.0, 0.0, -1.0),
                   Vec3d(51.0, 2.0, 0.0)));
    CHECK(!CollisionShapeBounds(collision, AllShapes[5], {}).HasValue());
}

// 여러 종류를 섞어 지운다. 겹친 참조와 없는 형상은 무시한다.
TEST(CollisionEditing_Delete) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    for (uint32 index = 0; index < 4; ++index) {
        CollisionBox box;
        box.center.x = static_cast<double>(index);
        REQUIRE(collision.boxes.TryPushBack(box));
    }
    REQUIRE(collision.spheres.TryPushBack(CollisionSphere()));
    const CollisionShapeRef shapes[] = {
        {SimpleCollisionShapeKind::Box, 0},    {SimpleCollisionShapeKind::Box, 2},
        {SimpleCollisionShapeKind::Sphere, 0}, {SimpleCollisionShapeKind::Box, 0},
        {SimpleCollisionShapeKind::Box, 9},    {SimpleCollisionShapeKind::None, 0}};
    CHECK(DeleteCollisionShapes(collision, shapes) == 3);
    CHECK(collision.spheres.IsEmpty());
    REQUIRE(collision.boxes.Size() == 2);
    CHECK(collision.boxes[0].center.x == 1.0 && collision.boxes[1].center.x == 3.0);
    CHECK(DeleteCollisionShapes(collision, {}) == 0);
}

// 복제는 끝에 더하고 참조가 새 형상을 따라간다. 없는 형상이 섞이면 아무것도 하지 않는다.
TEST(CollisionEditing_Duplicate) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    REQUIRE(FillShapes(collision));
    CollisionShapeRef shapes[6];
    for (usize index = 0; index < 6; ++index) {
        shapes[index] = AllShapes[index];
    }
    const Vec3d offset(20.0, 20.0, 20.0);
    REQUIRE(DuplicateCollisionShapes(collision, shapes, offset));
    CHECK(collision.ElementCount() == 12);
    for (usize index = 0; index < 6; ++index) {
        CHECK(shapes[index].kind == AllShapes[index].kind && shapes[index].index == 1);
        const Transform before = CollisionShapeTransform(collision, AllShapes[index]).Value();
        const Transform after = CollisionShapeTransform(collision, shapes[index]).Value();
        CHECK(after.translation == before.translation + offset && after.scale == before.scale);
    }
    CHECK(collision.capsules[1].rotation == collision.capsules[0].rotation);

    CollisionShapeRef broken[] = {{SimpleCollisionShapeKind::Box, 0},
                                  {SimpleCollisionShapeKind::Box, 7}};
    CHECK(DuplicateCollisionShapes(collision, broken, offset).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(collision.ElementCount() == 12 && broken[0].index == 0);
}

TEST(CollisionEditing_DuplicateFailuresKeepShapes) {
    SystemAllocator backing;
    bool finished = false;
    for (uint64 attempt = 1; attempt < 20 && !finished; ++attempt) {
        test::NFailAllocator allocator(backing);
        SimpleCollision collision(allocator);
        REQUIRE(FillShapes(collision));
        CollisionShapeRef shapes[] = {AllShapes[1], AllShapes[1], AllShapes[5]};
        allocator.FailOnAttempt(attempt);
        const Result<void> duplicated = DuplicateCollisionShapes(collision, shapes, Vec3d());
        allocator.DisableFailure();
        finished = duplicated.IsOk();
        if (finished) {
            CHECK(shapes[0].index == 1 && shapes[1].index == 2 && shapes[2].index == 1);
        } else {
            CHECK(duplicated.Error() == ErrorCode::OutOfMemory);
            CHECK(collision.ElementCount() == 6 && shapes[0] == AllShapes[1] &&
                  shapes[1] == AllShapes[1] && shapes[2] == AllShapes[5]);
        }
    }
    CHECK(finished);

    SimpleCollision full(backing);
    REQUIRE(full.spheres.TryResize(CollisionMaxElements));
    CollisionShapeRef last[] = {{SimpleCollisionShapeKind::Sphere, 0}};
    CHECK(DuplicateCollisionShapes(full, last, Vec3d()).Error() == ErrorCode::CapacityExceeded);
    CHECK(full.spheres.Size() == CollisionMaxElements);
}

// 상자와 같은 자리의 convex다. 자세와 충돌 설정이 옮겨지고 삼각형은 바깥을 본다.
TEST(CollisionEditing_BoxToConvex) {
    SystemAllocator allocator;
    SimpleCollision collision(allocator);
    CollisionBox box;
    box.center = Vec3d(1.0, 2.0, 3.0);
    box.rotation = Rotator<double>(10.0, 20.0, 30.0);
    box.size = Vec3d(2.0, 4.0, 6.0);
    box.contributeToMass = false;
    box.collisionEnabled = CollisionEnabled::QueryOnly;
    box.restOffset = 0.25f;
    ConvexGeometry geometry(allocator);
    CollisionConvex convex;
    REQUIRE(MakeBoxConvex(box, geometry, convex));
    CHECK(ValidateConvexGeometry(geometry));
    CHECK(geometry.vertices.Size() == 8 && geometry.indices.Size() == 36);
    CHECK(Near(HullVolume(geometry), 48.0, PoseTolerance));
    CHECK(HullContains(geometry, Vec3d(0.9, 1.9, 2.9), 0.0));
    CHECK(!convex.contributeToMass && convex.collisionEnabled == CollisionEnabled::QueryOnly);
    CHECK(convex.restOffset == 0.25f && convex.transform.translation == box.center);

    REQUIRE(collision.boxes.TryPushBack(box) && collision.convexes.TryPushBack(convex));
    const Box<double> before = CollisionShapeBounds(collision, AllShapes[1], {}).Value();
    const Box<double> after =
        CollisionShapeBounds(collision, AllShapes[5], geometry.vertices.View()).Value();
    CHECK(after.min.Equals(before.min, PoseTolerance) &&
          after.max.Equals(before.max, PoseTolerance));

    bool finished = false;
    for (uint64 attempt = 1; attempt < 20 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        ConvexGeometry hull(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> made = MakeBoxConvex(box, hull, convex);
        finished = made.IsOk();
        if (!finished) {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(hull.vertices.IsEmpty() && hull.indices.IsEmpty());
        }
    }
    CHECK(finished);
}

} // namespace collision_editing_tests_file
