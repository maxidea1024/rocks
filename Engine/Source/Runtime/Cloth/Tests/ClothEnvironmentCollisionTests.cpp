#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothEnvironmentCollision.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothConvexBuilder.h"
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// CX5f3 환경 충돌 시험이다(Docs/Design/ClothSimulation 11.7.8절).
using namespace rocks;

namespace cloth_environment_collision_tests_file {

namespace {

constexpr usize EnvCubeCorners = 8;
constexpr usize EnvCubeFaces = 6;
// 할당 실패 시험의 시도 상한이다.
constexpr uint64 EnvMaxAllocationAttempts = 64;

bool EnvNear(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

bool EnvSame(const Vec3d& a, const Vec3d& b) noexcept {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

Transform EnvTransform(const Vec3d& translation, const Vec3d& scale) noexcept {
    return Transform(Quatd::Identity(), translation, scale);
}

// body 하나(convex 없음)다.
ClothEnvironmentBody EnvBody(const SimpleCollision& geometry, const Transform& toWorld) noexcept {
    ClothEnvironmentBody body;
    body.geometry = &geometry;
    body.complexity = CollisionComplexity::SimpleAndComplex;
    body.componentToWorld = toWorld;
    return body;
}

// 반폭 half인 정육면체 꼭짓점 8개다(원소 공간).
bool EnvCube(ConvexGeometry& geometry, double half) noexcept {
    for (usize index = 0; index < EnvCubeCorners; ++index) {
        const Vec3d corner((index & 1) != 0 ? half : -half, (index & 2) != 0 ? half : -half,
                           (index & 4) != 0 ? half : -half);
        if (!geometry.vertices.TryPushBack(corner)) {
            return false;
        }
    }

    return true;
}

// 표면 점이 모두 x ∈ {xLow, xHigh}, |y| = |z| = yz인가.
bool EnvCorners(const ClothCollisionConvex& convex, double xLow, double xHigh, double yz) noexcept {
    if (convex.surfacePoints.Size() != EnvCubeCorners) {
        return false;
    }

    for (const Vec3d& point : convex.surfacePoints) {
        if ((point.x != xLow && point.x != xHigh) || math::Abs(point.y) != yz ||
            math::Abs(point.z) != yz) {
            return false;
        }
    }

    return true;
}

// 면 법선 n인 면의 w다(없으면 NaN).
double EnvFaceW(const ClothCollisionConvex& convex, const Vec3d& normal) noexcept {
    for (const ClothCollisionConvexFace& face : convex.faces) {
        if (EnvSame(face.normal, normal)) {
            return face.w;
        }
    }

    return platform::PlatformMath::QuietNaN<double>();
}

constexpr float EnvDelta = 1.0f / 60.0f;
const Vec3 EnvTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                            Vec3(1.0f, 12.0f, 3.0f)};
const uint32 EnvTriangleIndices[] = {0, 1, 2};
const float EnvFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 EnvBoneMatrices[] = {Mat4::Identity()};
const Transform3f EnvIdentityBones[] = {Transform3f::Identity()};

bool EnvCloth(ClothingData& data, Allocator& allocator) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(EnvTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(EnvTriangleIndices, 3))) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = ClothWeightTarget::MaxDistance;
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(EnvFree, 3)));
}

} // namespace

// 구: 반경은 min |S|, 중심은 S를 한 번만 받는다(UE 컴포넌트 갈래는 두 번), 천 scale은 쓰지
// 않는다. 회전이 있는 body는 회전한 위치다.
TEST(ClothEnvironmentCollision_Sphere) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionSphere sphere;
    sphere.center = Vec3d(1.0, 2.0, 3.0);
    sphere.radius = 5.0f;
    REQUIRE(geometry.spheres.TryPushBack(sphere));
    sphere.center = Vec3d(5.0, 0.0, 0.0);
    sphere.radius = 1.0f;
    REQUIRE(geometry.spheres.TryPushBack(sphere));
    const ClothEnvironmentBody body =
        EnvBody(geometry, EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    const Transform cloth = EnvTransform(Vec3d(10.0, 0.0, 0.0), Vec3d(3.0, 3.0, 3.0));
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, cloth, ClothEnvironmentSettings(), out));
    REQUIRE(out.spheres.Size() == 2);
    CHECK(out.connections.IsEmpty() && out.boxes.IsEmpty() && out.convexes.IsEmpty());
    CHECK(out.spheres[0].bone == -1);
    CHECK(out.spheres[0].radius == 10.0f);
    CHECK(EnvSame(out.spheres[0].localPosition, Vec3d(92.0, 4.0, 6.0)));
    // S = 2인 중심 (5, 0, 0)은 (10, 0, 0)이다(UE 컴포넌트 갈래는 (20, 0, 0)).
    CHECK(EnvSame(out.spheres[1].localPosition, Vec3d(100.0, 0.0, 0.0)));
    CHECK(out.spheres[1].radius == 2.0f);

    // 비균일 S는 가장 작은 |성분|이다.
    ClothEnvironmentBody uneven =
        EnvBody(geometry, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(3.0, -0.5, 2.0)));
    ClothCollisionData unevenOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(uneven, Transform::Identity(),
                                            ClothEnvironmentSettings(), unevenOut));
    REQUIRE(unevenOut.spheres.Size() == 2);
    CHECK(unevenOut.spheres[0].radius == 2.5f);
    CHECK(EnvSame(unevenOut.spheres[0].localPosition, Vec3d(3.0, -1.0, 6.0)));

    // body yaw 90°: (2, 4, 6) → (−4, 2, 6).
    const double half = 0.70710678118654752440;
    ClothEnvironmentBody turned =
        EnvBody(geometry,
                Transform(Quatd(0.0, 0.0, half, half), Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    ClothCollisionData turnedOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(turned, Transform::Identity(),
                                            ClothEnvironmentSettings(), turnedOut));
    REQUIRE(turnedOut.spheres.Size() == 2);
    CHECK(EnvNear(turnedOut.spheres[0].localPosition, Vec3d(-4.0, 2.0, 6.0), 1.0e-12));
}

// 상자: 축 정렬은 AABB 중심·반폭 + 두께, 비균일 S의 크기, 작은 크기의 1e-4 하한, 회전 상자는
// BoxTransform × 기준의 회전·이동이다.
TEST(ClothEnvironmentCollision_Box) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionBox box;
    box.center = Vec3d(1.0, 2.0, 3.0);
    box.size = Vec3d(10.0, 20.0, 30.0);
    REQUIRE(geometry.boxes.TryPushBack(box));
    const ClothEnvironmentBody body =
        EnvBody(geometry, EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        body, EnvTransform(Vec3d(10.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)), ClothEnvironmentSettings(),
        out));
    REQUIRE(out.boxes.Size() == 1);
    CHECK(out.boxes[0].bone == -1);
    CHECK(EnvSame(out.boxes[0].localPosition, Vec3d(92.0, 4.0, 6.0)));
    CHECK(EnvSame(out.boxes[0].halfExtents, Vec3d(12.0, 22.0, 32.0)));
    CHECK(out.boxes[0].localRotation.w == 1.0);

    SimpleCollision cubes(allocator);
    box.center = Vec3d(0.0, 0.0, 0.0);
    box.size = Vec3d(10.0, 10.0, 10.0);
    REQUIRE(cubes.boxes.TryPushBack(box));
    box.size = Vec3d(1.0e-5, 1.0e-5, 1.0e-5);
    REQUIRE(cubes.boxes.TryPushBack(box));
    ClothEnvironmentSettings settings;
    settings.thickness = 0.0f;
    ClothCollisionData unevenOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(cubes, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 2.0, 3.0))),
        Transform::Identity(), settings, unevenOut));
    REQUIRE(unevenOut.boxes.Size() == 2);
    CHECK(EnvSame(unevenOut.boxes[0].halfExtents, Vec3d(5.0, 10.0, 15.0)));
    const double floor = static_cast<double>(1.0e-4f);
    CHECK(EnvSame(unevenOut.boxes[1].halfExtents, Vec3d(floor, floor, floor)));

    // 회전 상자: 위치 = 기준(T_b), 회전 = 원소 회전.
    SimpleCollision turned(allocator);
    box.center = Vec3d(4.0, 0.0, 0.0);
    box.size = Vec3d(10.0, 20.0, 30.0);
    box.rotation = Rotator<double>(0.0, 90.0, 0.0);
    REQUIRE(turned.boxes.TryPushBack(box));
    ClothCollisionData turnedOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(turned, EnvTransform(Vec3d(0.0, 50.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), turnedOut));
    REQUIRE(turnedOut.boxes.Size() == 1);
    CHECK(EnvSame(turnedOut.boxes[0].localPosition, Vec3d(4.0, 50.0, 0.0)));
    CHECK(EnvSame(turnedOut.boxes[0].halfExtents, Vec3d(7.0, 12.0, 17.0)));
    const Quatd expected = box.rotation.ToQuaternion();
    const Quatd& actual = turnedOut.boxes[0].localRotation;
    const double alignment = actual.x * expected.x + actual.y * expected.y + actual.z * expected.z +
                             actual.w * expected.w;
    CHECK(math::Abs(math::Abs(alignment) - 1.0) < 1.0e-12);

    // 회전은 UE FKBoxElem처럼 FRotator 왕복을 거친다(BoxElem.h:107–110): 기준 회전이 단위라 bit가
    // 같다.
    SimpleCollision skewed(allocator);
    box.center = Vec3d(0.0, 0.0, 0.0);
    box.rotation = Rotator<double>(17.0, 33.0, 71.0);
    REQUIRE(skewed.boxes.TryPushBack(box));
    ClothCollisionData skewedOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(skewed, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), skewedOut));
    REQUIRE(skewedOut.boxes.Size() == 1);
    auto roundTrip = Rotator<double>::TryFromQuaternion(box.rotation.ToQuaternion());
    REQUIRE(roundTrip);
    const Quatd stored = roundTrip.Value().ToQuaternion();
    const Quatd& skewedRotation = skewedOut.boxes[0].localRotation;
    CHECK(skewedRotation.x == stored.x && skewedRotation.y == stored.y &&
          skewedRotation.z == stored.z && skewedRotation.w == stored.w);
}

// 캡슐·테이퍼드 캡슐: 비균일 S의 반경·길이 clamp, 0.1 하한, 구 둘의 차례(+축 먼저)와 연결, 평균
// 반경.
TEST(ClothEnvironmentCollision_Capsule) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionCapsule capsule;
    capsule.center = Vec3d(0.0, 0.0, 10.0);
    capsule.radius = 5.0f;
    capsule.length = 20.0f;
    REQUIRE(geometry.capsules.TryPushBack(capsule));
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(geometry, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), out));
    REQUIRE(out.spheres.Size() == 2 && out.connections.Size() == 1);
    CHECK(out.connections[0].sphere0 == 0 && out.connections[0].sphere1 == 1);
    CHECK(out.spheres[0].radius == 5.0f && out.spheres[1].radius == 5.0f);
    CHECK(EnvSame(out.spheres[0].localPosition, Vec3d(0.0, 0.0, 20.0)));
    CHECK(EnvSame(out.spheres[1].localPosition, Vec3d(0.0, 0.0, 0.0)));

    // S = (2, 1, 3): 반경 = 5 × 2 = 10, 반길이 = (20 + 10) × 3 / 2 = 45, 길이 = (45 − 10) × 2 = 70,
    // 중심 z = 30.
    ClothCollisionData uneven(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(geometry, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 1.0, 3.0))),
        Transform::Identity(), ClothEnvironmentSettings(), uneven));
    REQUIRE(uneven.spheres.Size() == 2);
    CHECK(uneven.spheres[0].radius == 10.0f);
    CHECK(EnvSame(uneven.spheres[0].localPosition, Vec3d(0.0, 0.0, 65.0)));
    CHECK(EnvSame(uneven.spheres[1].localPosition, Vec3d(0.0, 0.0, -5.0)));

    // 0.1 하한: 반경 0.01·길이 0 → 반경 0.1, 길이 0.1(반높이 0.05).
    SimpleCollision tiny(allocator);
    capsule.center = Vec3d(0.0, 0.0, 0.0);
    capsule.radius = 0.01f;
    capsule.length = 0.0f;
    REQUIRE(tiny.capsules.TryPushBack(capsule));
    ClothCollisionData tinyOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(tiny, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), tinyOut));
    REQUIRE(tinyOut.spheres.Size() == 2);
    CHECK(tinyOut.spheres[0].radius == 0.1f);
    const double halfHeight = static_cast<double>(0.1f * 0.5f);
    CHECK(EnvNear(tinyOut.spheres[0].localPosition, Vec3d(0.0, 0.0, halfHeight), 1.0e-8));
    CHECK(EnvNear(tinyOut.spheres[1].localPosition, Vec3d(0.0, 0.0, -halfHeight), 1.0e-8));

    // 테이퍼드: 반경 3·5, 길이 10 → 평균 반경 4, 반높이 5.
    SimpleCollision tapered(allocator);
    CollisionTaperedCapsule element;
    element.center = Vec3d(0.0, 0.0, 10.0);
    element.radius0 = 3.0f;
    element.radius1 = 5.0f;
    element.length = 10.0f;
    REQUIRE(tapered.taperedCapsules.TryPushBack(element));
    ClothCollisionData taperedOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(tapered, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), taperedOut));
    REQUIRE(taperedOut.spheres.Size() == 2 && taperedOut.connections.Size() == 1);
    CHECK(taperedOut.spheres[0].radius == 4.0f && taperedOut.spheres[1].radius == 4.0f);
    CHECK(EnvSame(taperedOut.spheres[0].localPosition, Vec3d(0.0, 0.0, 15.0)));
    CHECK(EnvSame(taperedOut.spheres[1].localPosition, Vec3d(0.0, 0.0, 5.0)));
}

// 차례: 구 원소 → 캡슐 → 테이퍼드 캡슐의 구, 비어 있지 않은 목록에 붙이면 연결 번호에 구 수를
// 더한다.
TEST(ClothEnvironmentCollision_Order) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionTaperedCapsule tapered;
    tapered.radius0 = 2.0f;
    tapered.radius1 = 2.0f;
    tapered.length = 4.0f;
    REQUIRE(geometry.taperedCapsules.TryPushBack(tapered));
    CollisionCapsule capsule;
    capsule.radius = 1.0f;
    capsule.length = 4.0f;
    REQUIRE(geometry.capsules.TryPushBack(capsule));
    CollisionSphere sphere;
    sphere.radius = 7.0f;
    REQUIRE(geometry.spheres.TryPushBack(sphere));
    ClothCollisionData out(allocator);
    ClothCollisionSphere existing;
    existing.radius = 9.0f;
    REQUIRE(out.spheres.TryPushBack(existing));
    REQUIRE(out.spheres.TryPushBack(existing));
    ClothCollisionConnection connection;
    connection.sphere0 = 0;
    connection.sphere1 = 1;
    REQUIRE(out.connections.TryPushBack(connection));
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(geometry, EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), out));
    REQUIRE(out.spheres.Size() == 7 && out.connections.Size() == 3);
    CHECK(out.spheres[2].radius == 7.0f);
    CHECK(out.spheres[3].radius == 1.0f && out.spheres[4].radius == 1.0f);
    CHECK(out.spheres[5].radius == 2.0f && out.spheres[6].radius == 2.0f);
    CHECK(out.connections[1].sphere0 == 3 && out.connections[1].sphere1 == 4);
    CHECK(out.connections[2].sphere0 == 5 && out.connections[2].sphere1 == 6);
}

// convex 캐시: 원소 transform을 굽고 Chaos 면(정육면체 면 6·점 8)이다. 덧붙이기는 두께 평면과
// 세 평면 교점이고, S = 2는 scale 있는 행렬, 음수 S는 행렬식 부호로 법선을 뒤집는다.
TEST(ClothEnvironmentCollision_Convex) {
    SystemAllocator allocator;
    ConvexGeometry points(allocator);
    REQUIRE(EnvCube(points, 10.0));
    CollisionConvex element;
    element.transform = EnvTransform(Vec3d(0.0, 0.0, 5.0), Vec3d(1.0, 1.0, 1.0));
    ClothEnvironmentConvex cache(allocator);
    REQUIRE(BuildClothEnvironmentConvex(element, points, cache));
    REQUIRE(cache.faces.Size() == EnvCubeFaces && cache.points.Size() == EnvCubeCorners);
    for (const Vec3& point : cache.points) {
        CHECK(point.z == -5.0f || point.z == 15.0f);
    }

    // 덧붙이기는 원소 transform이 없는 캐시로 본다.
    element.transform = Transform::Identity();
    REQUIRE(BuildClothEnvironmentConvex(element, points, cache));
    SimpleCollision geometry(allocator);
    REQUIRE(geometry.convexes.TryPushBack(element));
    ClothEnvironmentBody body =
        EnvBody(geometry, EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)));
    body.convexes = Span<const ClothEnvironmentConvex>(&cache, 1);
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), ClothEnvironmentSettings(),
                                            out));
    REQUIRE(out.convexes.Size() == 1);
    const ClothCollisionConvex& convex = out.convexes[0];
    CHECK(convex.bone == -1);
    REQUIRE(convex.faces.Size() == EnvCubeFaces);
    CHECK(convex.faceIndices.Size() == cache.faceIndices.Size());
    CHECK(EnvCorners(convex, 88.0, 112.0, 12.0));
    CHECK(EnvFaceW(convex, Vec3d(1.0, 0.0, 0.0)) == 112.0);
    CHECK(EnvFaceW(convex, Vec3d(-1.0, 0.0, 0.0)) == -88.0);
    CHECK(EnvFaceW(convex, Vec3d(0.0, 0.0, 1.0)) == 12.0);

    body.componentToWorld = EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0));
    ClothCollisionData scaled(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), ClothEnvironmentSettings(),
                                            scaled));
    REQUIRE(scaled.convexes.Size() == 1);
    CHECK(EnvCorners(scaled.convexes[0], 76.0, 124.0, 24.0));
    CHECK(EnvFaceW(scaled.convexes[0], Vec3d(1.0, 0.0, 0.0)) == 124.0);

    // S = (−1, 1, 1): +X 면은 −X 쪽 바깥 면이 된다.
    body.componentToWorld = EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(-1.0, 1.0, 1.0));
    ClothCollisionData mirrored(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), ClothEnvironmentSettings(),
                                            mirrored));
    REQUIRE(mirrored.convexes.Size() == 1);
    CHECK(EnvCorners(mirrored.convexes[0], 88.0, 112.0, 12.0));
    CHECK(EnvFaceW(mirrored.convexes[0], Vec3d(-1.0, 0.0, 0.0)) == -88.0);
    CHECK(EnvFaceW(mirrored.convexes[0], Vec3d(1.0, 0.0, 0.0)) == 112.0);
    CHECK(EnvFaceW(mirrored.convexes[0], Vec3d(0.0, 1.0, 0.0)) == 12.0);
}

// 셋 미만 면의 점과 평행 평면 교점 실패는 변환한 정점이고, present가 아닌 캐시는 건너뛰며 present인
// 빈 캐시는 면 없는 convex다.
TEST(ClothEnvironmentCollision_ConvexFallback) {
    SystemAllocator allocator;
    ClothEnvironmentConvex cache(allocator);
    cache.present = true;
    const Vec3 corners[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                            Vec3(0.0f, 0.0f, 5.0f)};
    REQUIRE(cache.points.TryAppend(Span<const Vec3>(corners, 4)));
    // 점 0은 평행한 세 면, 점 1·2는 한 면, 점 3은 면이 없다.
    const int32 indices[] = {0, 1, 2, 0, 0};
    REQUIRE(cache.faceIndices.TryAppend(Span<const int32>(indices, 5)));
    ClothEnvironmentConvexFace face;
    face.normal = Vec3(0.0f, 0.0f, 1.0f);
    face.firstIndex = 0;
    face.indexCount = 3;
    REQUIRE(cache.faces.TryPushBack(face));
    face.firstIndex = 3;
    face.indexCount = 1;
    REQUIRE(cache.faces.TryPushBack(face));
    face.firstIndex = 4;
    REQUIRE(cache.faces.TryPushBack(face));
    ClothEnvironmentConvex empty(allocator);
    ClothEnvironmentConvex hollow(allocator);
    hollow.present = true;

    SimpleCollision geometry(allocator);
    CollisionConvex element;
    REQUIRE(geometry.convexes.TryPushBack(element));
    REQUIRE(geometry.convexes.TryPushBack(element));
    REQUIRE(geometry.convexes.TryPushBack(element));
    const ClothEnvironmentConvex* caches[] = {&cache, &empty, &hollow};
    Array<ClothEnvironmentConvex> list(allocator);
    for (const ClothEnvironmentConvex* source : caches) {
        auto added = list.TryEmplaceBack(allocator);
        REQUIRE(added);
        added.Value()->present = source->present;
        REQUIRE(added.Value()->faces.TryAppend(
            Span<const ClothEnvironmentConvexFace>(source->faces.Data(), source->faces.Size())));
        REQUIRE(added.Value()->faceIndices.TryAppend(
            Span<const int32>(source->faceIndices.Data(), source->faceIndices.Size())));
        REQUIRE(added.Value()->points.TryAppend(
            Span<const Vec3>(source->points.Data(), source->points.Size())));
    }

    ClothEnvironmentBody body =
        EnvBody(geometry, EnvTransform(Vec3d(0.0, 0.0, 100.0), Vec3d(1.0, 1.0, 1.0)));
    body.convexes = Span<const ClothEnvironmentConvex>(list.Data(), list.Size());
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), ClothEnvironmentSettings(),
                                            out));
    REQUIRE(out.convexes.Size() == 2);
    CHECK(out.convexes[1].bone == -1);
    CHECK(out.convexes[1].faces.IsEmpty() && out.convexes[1].faceIndices.IsEmpty() &&
          out.convexes[1].surfacePoints.IsEmpty());
    const ClothCollisionConvex& convex = out.convexes[0];
    REQUIRE(convex.surfacePoints.Size() == 4);
    CHECK(EnvSame(convex.surfacePoints[0], Vec3d(0.0, 0.0, 100.0)));
    CHECK(EnvSame(convex.surfacePoints[1], Vec3d(1.0, 0.0, 100.0)));
    CHECK(EnvSame(convex.surfacePoints[3], Vec3d(0.0, 0.0, 105.0)));
    CHECK(convex.faces[0].w == 102.0);

    // 빌더: 점이 없는 원소는 present가 아니고, 점이 있으면 present다.
    ConvexGeometry nothing(allocator);
    ClothEnvironmentConvex built(allocator);
    REQUIRE(BuildClothEnvironmentConvex(element, nothing, built));
    CHECK(!built.present && built.faces.IsEmpty() && built.points.IsEmpty());
    ConvexGeometry cube(allocator);
    REQUIRE(EnvCube(cube, 1.0));
    REQUIRE(BuildClothEnvironmentConvex(element, cube, built));
    CHECK(built.present && built.faces.Size() == EnvCubeFaces);
    REQUIRE(BuildClothEnvironmentConvex(element, nothing, built));
    CHECK(!built.present && built.faces.IsEmpty() && built.faceIndices.IsEmpty() &&
          built.points.IsEmpty());
}

// 형상 수: 32는 붙이고 33은 건너뛴다. 삼각형 메시 수가 든다(SimpleAndComplex·Default),
// ComplexAsSimple + 메시는 없음, 메시가 없으면 단순, SimpleAsComplex는 메시를 세지 않는다,
// 실린더는 세지만 붙이지 않는다, 0이면 없다.
TEST(ClothEnvironmentCollision_ShapeCount) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionSphere sphere;
    for (int32 index = 0; index < 32; ++index) {
        REQUIRE(geometry.spheres.TryPushBack(sphere));
    }

    const Transform toWorld = EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    const ClothEnvironmentSettings settings;
    ClothEnvironmentBody body = EnvBody(geometry, toWorld);
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), settings, out));
    CHECK(out.spheres.Size() == 32);

    out.spheres.Clear();
    body.triangleMeshCount = 1;
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), settings, out));
    CHECK(out.spheres.IsEmpty());
    body.complexity = CollisionComplexity::Default;
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), settings, out));
    CHECK(out.spheres.IsEmpty());
    body.complexity = CollisionComplexity::SimpleAsComplex;
    REQUIRE(AppendClothEnvironmentCollision(body, Transform::Identity(), settings, out));
    CHECK(out.spheres.Size() == 32);

    SimpleCollision single(allocator);
    REQUIRE(single.spheres.TryPushBack(sphere));
    ClothEnvironmentBody one = EnvBody(single, toWorld);
    one.complexity = CollisionComplexity::ComplexAsSimple;
    one.triangleMeshCount = 1;
    ClothCollisionData oneOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(one, Transform::Identity(), settings, oneOut));
    CHECK(oneOut.spheres.IsEmpty());
    one.triangleMeshCount = 0;
    REQUIRE(AppendClothEnvironmentCollision(one, Transform::Identity(), settings, oneOut));
    CHECK(oneOut.spheres.Size() == 1);

    REQUIRE(geometry.spheres.TryPushBack(sphere));
    ClothCollisionData tooMany(allocator);
    REQUIRE(AppendClothEnvironmentCollision(EnvBody(geometry, toWorld), Transform::Identity(),
                                            settings, tooMany));
    CHECK(tooMany.spheres.IsEmpty());

    // 실린더: 구 하나 + 실린더 하나는 상한 1이면 없음, 2면 구만.
    CollisionCylinder cylinder;
    REQUIRE(single.cylinders.TryPushBack(cylinder));
    ClothEnvironmentSettings limited;
    limited.maxShapes = 1;
    ClothCollisionData cylinderOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(EnvBody(single, toWorld), Transform::Identity(),
                                            limited, cylinderOut));
    CHECK(cylinderOut.spheres.IsEmpty());
    limited.maxShapes = 2;
    REQUIRE(AppendClothEnvironmentCollision(EnvBody(single, toWorld), Transform::Identity(),
                                            limited, cylinderOut));
    CHECK(cylinderOut.spheres.Size() == 1 && cylinderOut.boxes.IsEmpty());

    // 점이 없는 convex 원소는 shape가 아니다: 구 32 + 그 convex 하나는 붙인다.
    SimpleCollision withAbsent(allocator);
    for (int32 index = 0; index < 32; ++index) {
        REQUIRE(withAbsent.spheres.TryPushBack(sphere));
    }

    CollisionConvex absentElement;
    REQUIRE(withAbsent.convexes.TryPushBack(absentElement));
    ClothEnvironmentConvex absent(allocator);
    ClothEnvironmentBody absentBody = EnvBody(withAbsent, toWorld);
    absentBody.convexes = Span<const ClothEnvironmentConvex>(&absent, 1);
    ClothCollisionData absentOut(allocator);
    REQUIRE(
        AppendClothEnvironmentCollision(absentBody, Transform::Identity(), settings, absentOut));
    CHECK(absentOut.spheres.Size() == 32 && absentOut.convexes.IsEmpty());
    // present면 shape라 33이 되어 건너뛴다.
    absent.present = true;
    ClothCollisionData presentOut(allocator);
    REQUIRE(
        AppendClothEnvironmentCollision(absentBody, Transform::Identity(), settings, presentOut));
    CHECK(presentOut.spheres.IsEmpty() && presentOut.convexes.IsEmpty());

    SimpleCollision none(allocator);
    ClothCollisionData noneOut(allocator);
    REQUIRE(AppendClothEnvironmentCollision(EnvBody(none, toWorld), Transform::Identity(), settings,
                                            noneOut));
    CHECK(noneOut.spheres.IsEmpty());
}

// 검사 음성: 무효 transform, convex 캐시 수 다름, 캐시 번호 범위 밖, 두께 비유한, 형상 수 상한
// 음수는 InvalidArgument이고 목록이 그대로다.
TEST(ClothEnvironmentCollision_Invalid) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionSphere sphere;
    REQUIRE(geometry.spheres.TryPushBack(sphere));
    const Transform toWorld = EnvTransform(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    ClothCollisionData out(allocator);
    ClothCollisionSphere existing;
    existing.radius = 3.0f;
    REQUIRE(out.spheres.TryPushBack(existing));
    const auto invalid = [&](const ClothEnvironmentBody& body, const Transform& cloth,
                             const ClothEnvironmentSettings& settings) noexcept {
        const Result<void> result = AppendClothEnvironmentCollision(body, cloth, settings, out);
        return !result && result.Error() == ErrorCode::InvalidArgument && out.spheres.Size() == 1 &&
               out.connections.IsEmpty() && out.boxes.IsEmpty() && out.convexes.IsEmpty();
    };

    const ClothEnvironmentSettings settings;
    const Transform bad(Quatd(0.0, 0.0, 0.0, 2.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    CHECK(invalid(EnvBody(geometry, bad), Transform::Identity(), settings));
    CHECK(invalid(EnvBody(geometry, toWorld), bad, settings));
    ClothEnvironmentSettings thick;
    thick.thickness = platform::PlatformMath::QuietNaN<float>();
    CHECK(invalid(EnvBody(geometry, toWorld), Transform::Identity(), thick));
    ClothEnvironmentSettings negative;
    negative.maxShapes = -1;
    CHECK(invalid(EnvBody(geometry, toWorld), Transform::Identity(), negative));

    CollisionConvex element;
    REQUIRE(geometry.convexes.TryPushBack(element));
    CHECK(invalid(EnvBody(geometry, toWorld), Transform::Identity(), settings));
    ClothEnvironmentConvex cache(allocator);
    REQUIRE(cache.points.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)));
    ClothEnvironmentBody absentWithPoints = EnvBody(geometry, toWorld);
    absentWithPoints.convexes = Span<const ClothEnvironmentConvex>(&cache, 1);
    CHECK(invalid(absentWithPoints, Transform::Identity(), settings));
    cache.present = true;
    REQUIRE(cache.faceIndices.TryPushBack(1));
    ClothEnvironmentConvexFace face;
    face.indexCount = 1;
    REQUIRE(cache.faces.TryPushBack(face));
    ClothEnvironmentBody badCache = EnvBody(geometry, toWorld);
    badCache.convexes = Span<const ClothEnvironmentConvex>(&cache, 1);
    CHECK(invalid(badCache, Transform::Identity(), settings));
    cache.faceIndices[0] = 0;
    cache.faces[0].indexCount = 2;
    CHECK(invalid(badCache, Transform::Identity(), settings));
}

// 부분 목록(13.4.8절 weld body): 부분 둘의 결과는 body 하나 판을 차례로 부른 것과 bit가 같다(두
// 번째 부분 캡슐 연결이 첫 부분 구 수만큼 밀린다). 형상 수는 부분 합이라 부분마다는 상한 안이어도
// 합이 넘으면 없다. 두 번째 부분 검사 실패는 목록을 그대로 두고, 빈 목록은 성공이다.
TEST(ClothEnvironmentCollision_Parts) {
    SystemAllocator allocator;
    SimpleCollision sphereGeometry(allocator);
    CollisionSphere sphere;
    sphere.center = Vec3d(1.0, 2.0, 3.0);
    sphere.radius = 4.0f;
    REQUIRE(sphereGeometry.spheres.TryPushBack(sphere));
    SimpleCollision boxCapsuleGeometry(allocator);
    CollisionBox box;
    box.center = Vec3d(0.0, 0.0, 5.0);
    box.size = Vec3d(4.0, 6.0, 8.0);
    REQUIRE(boxCapsuleGeometry.boxes.TryPushBack(box));
    CollisionCapsule capsule;
    capsule.radius = 2.0f;
    capsule.length = 10.0f;
    REQUIRE(boxCapsuleGeometry.capsules.TryPushBack(capsule));
    const ClothEnvironmentBody parts[] = {
        EnvBody(sphereGeometry, EnvTransform(Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0))),
        EnvBody(boxCapsuleGeometry, EnvTransform(Vec3d(0.0, 50.0, 0.0), Vec3d(1.0, 1.0, 3.0)))};
    const Span<const ClothEnvironmentBody> both(parts, 2);
    const Transform cloth = EnvTransform(Vec3d(10.0, 0.0, 0.0), Vec3d(3.0, 3.0, 3.0));
    const ClothEnvironmentSettings settings;
    ClothCollisionData expected(allocator);
    REQUIRE(AppendClothEnvironmentCollision(parts[0], cloth, settings, expected));
    REQUIRE(AppendClothEnvironmentCollision(parts[1], cloth, settings, expected));
    ClothCollisionData out(allocator);
    REQUIRE(AppendClothEnvironmentCollision(both, cloth, settings, out));
    REQUIRE(out.spheres.Size() == 3 && expected.spheres.Size() == 3);
    for (usize index = 0; index < out.spheres.Size(); ++index) {
        CHECK(out.spheres[index].radius == expected.spheres[index].radius);
        CHECK(EnvSame(out.spheres[index].localPosition, expected.spheres[index].localPosition));
    }

    REQUIRE(out.connections.Size() == 1 && expected.connections.Size() == 1);
    CHECK(out.connections[0].sphere0 == 1 && out.connections[0].sphere1 == 2);
    CHECK(expected.connections[0].sphere0 == 1 && expected.connections[0].sphere1 == 2);
    REQUIRE(out.boxes.Size() == 1 && expected.boxes.Size() == 1);
    CHECK(EnvSame(out.boxes[0].localPosition, expected.boxes[0].localPosition));
    CHECK(EnvSame(out.boxes[0].halfExtents, expected.boxes[0].halfExtents));
    CHECK(out.boxes[0].localRotation.x == expected.boxes[0].localRotation.x &&
          out.boxes[0].localRotation.y == expected.boxes[0].localRotation.y &&
          out.boxes[0].localRotation.z == expected.boxes[0].localRotation.z &&
          out.boxes[0].localRotation.w == expected.boxes[0].localRotation.w);

    // 형상 수 1 + 2 = 3 > 2: 부분마다는 2 이하지만 아무것도 붙이지 않는다.
    ClothEnvironmentSettings tight;
    tight.maxShapes = 2;
    ClothCollisionData capped(allocator);
    REQUIRE(AppendClothEnvironmentCollision(both, cloth, tight, capped));
    CHECK(capped.spheres.IsEmpty() && capped.connections.IsEmpty() && capped.boxes.IsEmpty());
    ClothCollisionData single(allocator);
    REQUIRE(AppendClothEnvironmentCollision(parts[1], cloth, tight, single));
    CHECK(single.boxes.Size() == 1);

    // 두 번째 부분이 무효 transform이면 첫 부분 몫도 붙지 않는다.
    ClothEnvironmentBody broken[] = {parts[0], parts[1]};
    broken[1].componentToWorld =
        Transform(Quatd(0.0, 0.0, 0.0, 2.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    ClothCollisionData untouched(allocator);
    const Result<void> rejected = AppendClothEnvironmentCollision(
        Span<const ClothEnvironmentBody>(broken, 2), cloth, settings, untouched);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(untouched.spheres.IsEmpty() && untouched.boxes.IsEmpty());

    // n번째 할당이 실패하면 OutOfMemory이고, 첫 부분 몫을 붙인 뒤의 실패도 모두 되돌려 앞 내용만
    // 남는다.
    test::NFailAllocator failing(allocator);
    bool appendedAll = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < EnvMaxAllocationAttempts && !appendedAll; ++attempt) {
        failing.DisableFailure();
        ClothCollisionData prefilled(failing);
        ClothCollisionSphere existing;
        existing.radius = 7.0f;
        REQUIRE(prefilled.spheres.TryPushBack(existing));
        failing.FailOnAttempt(attempt);
        const Result<void> result =
            AppendClothEnvironmentCollision(both, cloth, settings, prefilled);
        if (result) {
            appendedAll = true;
            CHECK(prefilled.spheres.Size() == 4 && prefilled.boxes.Size() == 1);
            continue;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(prefilled.spheres.Size() == 1 && prefilled.spheres[0].radius == 7.0f);
        CHECK(prefilled.connections.IsEmpty() && prefilled.boxes.IsEmpty() &&
              prefilled.convexes.IsEmpty());
    }

    CHECK(appendedAll);
    // 구 목록 늘리기(첫 부분) 뒤에도 실패 자리(상자·캡슐 구·연결)가 있다.
    CHECK(failures >= 2);

    ClothCollisionData empty(allocator);
    REQUIRE(AppendClothEnvironmentCollision(Span<const ClothEnvironmentBody>(), cloth, settings,
                                            empty));
    CHECK(empty.spheres.IsEmpty() && empty.boxes.IsEmpty() && empty.convexes.IsEmpty());
}

// 끝에서 끝: 환경 상자(윗면 z = 2)를 외부 목록으로 넣어 천이 그 위에 멈춘다.
TEST(ClothEnvironmentCollision_EndToEnd) {
    SystemAllocator allocator;
    SimpleCollision geometry(allocator);
    CollisionBox box;
    box.center = Vec3d(0.0, 0.0, -10.0);
    box.size = Vec3d(100.0, 100.0, 20.0);
    REQUIRE(geometry.boxes.TryPushBack(box));
    ClothCollisionData external(allocator);
    REQUIRE(AppendClothEnvironmentCollision(
        EnvBody(geometry, EnvTransform(Vec3d(6.0, 7.0, 0.0), Vec3d(1.0, 1.0, 1.0))),
        Transform::Identity(), ClothEnvironmentSettings(), external));
    REQUIRE(external.boxes.Size() == 1);

    ClothingData data(allocator);
    REQUIRE(EnvCloth(data, allocator));
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = EnvDelta;
    frame.boneMatrices = Span<const Mat4>(EnvBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(EnvIdentityBones, 1);
    frame.externalCollisions = &external;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (int32 step = 0; step < 60; ++step) {
        REQUIRE(solver.Step(frame));
    }

    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    REQUIRE(state.externalShapes.Size() == 1);
    CHECK(state.externalShapes[0].kind == ClothCollisionShapeKind::Box);
    for (uint32 i = 0; i < 3; ++i) {
        const float z = solver.Positions(0)[i].z;
        CHECK(z > 2.9f);
        CHECK(z < 3.5f);
    }
}

} // namespace cloth_environment_collision_tests_file
