#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothCollisionCcd.h"
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// CX5f1 외부 충돌 시험이다(Docs/Design/ClothSimulation 11.7.8절).
using namespace rocks;

namespace cloth_collision_external_tests_file {

namespace {

constexpr float ExternalDelta = 1.0f / 60.0f;
const Vec3 ExternalTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                 Vec3(1.0f, 12.0f, 3.0f)};
const uint32 ExternalTriangleIndices[] = {0, 1, 2};
const float ExternalFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 ExternalBoneMatrices[] = {Mat4::Identity()};
const Transform3f ExternalBones[] = {Transform3f::Identity()};

// 동적 삼각형 하나인 천이다(기준 본 0). 기준 공간 움직임을 모두 관성으로 둔다(그룹 변환 ≈ 항등).
bool ExternalCloth(ClothingData& data, Allocator& allocator) noexcept {
    data.config.linearVelocityScale = Vec3(1.0f, 1.0f, 1.0f);
    data.config.angularVelocityScale = 1.0f;
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(ExternalTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(ExternalTriangleIndices, 3))) {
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
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(ExternalFree, 3)));
}

ClothSolverFrame ExternalFrame(const ClothCollisionData* external) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = ExternalDelta;
    frame.boneMatrices = Span<const Mat4>(ExternalBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(ExternalBones, 1);
    frame.externalCollisions = external;
    return frame;
}

bool ExternalSphere(ClothCollisionData& collision, const Vec3d& center, float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.radius = radius;
    sphere.localPosition = center;
    return collision.spheres.TryPushBack(sphere).IsOk();
}

bool ExternalCapsule(ClothCollisionData& collision, const Vec3d& p0, const Vec3d& p1,
                     float radius) noexcept {
    ClothCollisionConnection connection;
    connection.sphere0 = static_cast<int32>(collision.spheres.Size());
    connection.sphere1 = connection.sphere0 + 1;
    return ExternalSphere(collision, p0, radius) && ExternalSphere(collision, p1, radius) &&
           collision.connections.TryPushBack(connection).IsOk();
}

bool ExternalBox(ClothCollisionData& collision, const Vec3d& center, const Vec3d& half) noexcept {
    ClothCollisionBox box;
    box.localPosition = center;
    box.localRotation = Quatd(0.0, 0.0, 0.6, 0.8);
    box.halfExtents = half;
    return collision.boxes.TryPushBack(box).IsOk();
}

// 중심 center·반폭 half인 정육면체 convex다(점 i의 축 부호는 i의 bit 0·1·2).
bool ExternalCube(ClothCollisionData& collision, const Vec3d& center, double half) noexcept {
    auto emplaced = collision.convexes.TryEmplaceBack(collision.convexes.GetAllocator());
    if (!emplaced) {
        return false;
    }

    ClothCollisionConvex& convex = *emplaced.Value();
    for (int32 i = 0; i < 8; ++i) {
        const Vec3d point(center.x + ((i & 1) != 0 ? half : -half),
                          center.y + ((i & 2) != 0 ? half : -half),
                          center.z + ((i & 4) != 0 ? half : -half));
        if (!convex.surfacePoints.TryPushBack(point)) {
            return false;
        }
    }

    const int32 faceIndices[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3},
                                     {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    const Vec3d normals[6] = {Vec3d(1.0, 0.0, 0.0),  Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                              Vec3d(0.0, -1.0, 0.0), Vec3d(0.0, 0.0, 1.0),  Vec3d(0.0, 0.0, -1.0)};
    for (usize face = 0; face < 6; ++face) {
        ClothCollisionConvexFace entry;
        entry.normal = normals[face];
        entry.w = Dot(normals[face], center) + half;
        entry.firstIndex = static_cast<uint32>(convex.faceIndices.Size());
        entry.indexCount = 4;
        if (!convex.faceIndices.TryAppend(Span<const int32>(faceIndices[face], 4)) ||
            !convex.faces.TryPushBack(entry)) {
            return false;
        }
    }

    return true;
}

const ClothSolverState& ExternalState(const ClothSolver& solver) noexcept {
    return ClothSolverTestAccess::State(solver);
}

bool ExternalSameFloat(float a, float b) noexcept {
    return platform::BitCast<uint32>(a) == platform::BitCast<uint32>(b);
}

bool ExternalSameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool ExternalSameVec(const Vec3& a, const Vec3& b) noexcept {
    return ExternalSameFloat(a.x, b.x) && ExternalSameFloat(a.y, b.y) &&
           ExternalSameFloat(a.z, b.z);
}

bool ExternalSameVecd(const Vec3d& a, const Vec3d& b) noexcept {
    return ExternalSameDouble(a.x, b.x) && ExternalSameDouble(a.y, b.y) &&
           ExternalSameDouble(a.z, b.z);
}

bool ExternalSameQuat(const Quat& a, const Quat& b) noexcept {
    return ExternalSameFloat(a.x, b.x) && ExternalSameFloat(a.y, b.y) &&
           ExternalSameFloat(a.z, b.z) && ExternalSameFloat(a.w, b.w);
}

bool ExternalSameShape(const ClothCollisionShape& a, const ClothCollisionShape& b) noexcept {
    return a.kind == b.kind && a.convex == b.convex &&
           ExternalSameVec(a.baseTranslation, b.baseTranslation) &&
           ExternalSameQuat(a.baseRotation, b.baseRotation) &&
           ExternalSameVecd(a.point0, b.point0) && ExternalSameVecd(a.point1, b.point1) &&
           ExternalSameDouble(a.radius0, b.radius0) && ExternalSameDouble(a.radius1, b.radius1) &&
           ExternalSameVec(a.segmentOrigin, b.segmentOrigin) &&
           ExternalSameVec(a.segmentAxis, b.segmentAxis) &&
           ExternalSameFloat(a.segmentLength, b.segmentLength) &&
           ExternalSameFloat(a.radiusf0, b.radiusf0) && ExternalSameFloat(a.radiusf1, b.radiusf1);
}

// 천 0의 외부 형상 j에 대한 입자 i의 φ다.
float ExternalPhi(const ClothSolver& solver, uint32 i, usize j) noexcept {
    const ClothSolverState& state = ExternalState(solver);
    const ClothCollisionParticles& particles = state.cloths[0].externalParticles;
    const Vec3 local = particles.r[j].UnrotateVector(solver.Positions(0)[i] - particles.x[j]);
    Vec3d normal;
    return static_cast<float>(cloth_solver::ClothCollisionPhi(state.externalShapes[j],
                                                              Vec3d(static_cast<double>(local.x),
                                                                    static_cast<double>(local.y),
                                                                    static_cast<double>(local.z)),
                                                              normal));
}

bool ExternalRun(ClothSolver& solver, const ClothSolverFrame& frame, int32 steps) noexcept {
    for (int32 step = 0; step < steps; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    return true;
}

float ExternalSpeed(const Vec3& velocity) noexcept {
    return math::Sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
}

} // namespace

// 11.7.2절: 외부 구 위에 떨어진 천은 두께만큼 떨어져 멈추고, 형상은 solver 배율 1/s를 받는다.
TEST(ClothCollisionExternal_Sphere) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    ClothCollisionData external(allocator);
    REQUIRE(ExternalSphere(external, Vec3d(5.0, 5.0, -100.0), 100.0f));
    ClothSolverFrame frame = ExternalFrame(&external);
    frame.solverScale = 2.0;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const ClothSolverState& state = ExternalState(solver);
    REQUIRE(state.externalShapes.Size() == 1);
    const ClothCollisionShape& shape = state.externalShapes[0];
    CHECK(shape.kind == ClothCollisionShapeKind::Sphere);
    CHECK(shape.bone == -1);
    CHECK(ExternalSameVecd(shape.point0, Vec3d(5.0, 5.0, -100.0) * (1.0 / 2.0)));
    CHECK(ExternalSameDouble(shape.radius0, 100.0 * (1.0 / 2.0)));
    // 첫 Step은 시작 pose 뒤 substep이라 X = 이번 변환 이동이다.
    const ClothCollisionParticles& particles = state.cloths[0].externalParticles;
    REQUIRE(particles.x.Size() == 1);
    CHECK(ExternalSameVec(particles.x[0], particles.transforms[0].translation));
    REQUIRE(ExternalRun(solver, frame, 60));
    for (uint32 i = 0; i < 3; ++i) {
        // 두께 1(solver 공간 — meshScale 1)만큼 떨어져 멈춘다.
        CHECK(ExternalPhi(solver, i, 0) >= 1.0f - 1.0e-3f);
        CHECK(ExternalPhi(solver, i, 0) < 1.5f);
    }
}

// 11.7.2절: 형상 차례(캡슐 → 홀로 선 구 → convex → 상자)와 값은 형상 목록 식(배율 1/s)과 bit가
// 같고 본 번호는 모두 −1이다. usedBones·rootBoneScale·원소 bone은 읽지 않는다.
TEST(ClothCollisionExternal_ShapeOrder) {
    SystemAllocator allocator;
    ClothCollisionData external(allocator);
    REQUIRE(ExternalBox(external, Vec3d(3.0, -2.0, 1.0), Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(ExternalCube(external, Vec3d(0.0, 0.0, 0.0), 1.5));
    REQUIRE(ExternalSphere(external, Vec3d(-4.0, 1.0, 2.0), 0.75f));
    REQUIRE(ExternalCapsule(external, Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 4.0), 0.5f));
    REQUIRE(ExternalCapsule(external, Vec3d(1.0, 0.0, 0.0), Vec3d(1.0, 0.0, 3.0), 0.25f));
    // 테이퍼드 캡슐(반경이 다른 두 구)이다.
    REQUIRE(ExternalSphere(external, Vec3d(2.0, 2.0, 0.0), 1.0f));
    REQUIRE(ExternalSphere(external, Vec3d(2.0, 2.0, 5.0), 2.0f));
    ClothCollisionConnection tapered;
    tapered.sphere0 = static_cast<int32>(external.spheres.Size()) - 2;
    tapered.sphere1 = tapered.sphere0 + 1;
    REQUIRE(external.connections.TryPushBack(tapered));
    constexpr double solverScale = 4.0;

    Array<ClothCollisionShape> expected(allocator);
    Array<cloth_convex::ClothConvexFaces> expectedConvexes(allocator);
    REQUIRE(cloth_solver::BuildClothCollisionShapes(external, Vec3d(1.0, 1.0, 1.0), solverScale,
                                                    expected, expectedConvexes));
    REQUIRE(expected.Size() == 6);
    const ClothCollisionShapeKind kinds[] = {
        ClothCollisionShapeKind::Capsule,        ClothCollisionShapeKind::Capsule,
        ClothCollisionShapeKind::TaperedCapsule, ClothCollisionShapeKind::Sphere,
        ClothCollisionShapeKind::Convex,         ClothCollisionShapeKind::Box};

    // 원소 bone·usedBones·rootBoneScale을 넣어도 외부 형상은 같다.
    ClothCollisionData noisy(allocator);
    REQUIRE(noisy.spheres.TryAppend(
        Span<const ClothCollisionSphere>(external.spheres.Data(), external.spheres.Size())));
    REQUIRE(noisy.connections.TryAppend(Span<const ClothCollisionConnection>(
        external.connections.Data(), external.connections.Size())));
    REQUIRE(noisy.boxes.TryAppend(
        Span<const ClothCollisionBox>(external.boxes.Data(), external.boxes.Size())));
    REQUIRE(ExternalCube(noisy, Vec3d(0.0, 0.0, 0.0), 1.5));
    REQUIRE(noisy.usedBones.TryPushBack(0));
    noisy.rootBoneScale = 3.0;
    for (ClothCollisionSphere& sphere : noisy.spheres) {
        sphere.bone = 0;
    }

    noisy.spheres[0].bone = 5;
    noisy.boxes[0].bone = 0;
    noisy.convexes[0].bone = 0;

    const ClothCollisionData* const lists[] = {&external, &noisy};
    for (const ClothCollisionData* list : lists) {
        Array<ClothCollisionShape> shapes(allocator);
        Array<cloth_convex::ClothConvexFaces> convexes(allocator);
        REQUIRE(cloth_solver::ValidExternalCollisions(*list));
        REQUIRE(cloth_solver::BuildClothExternalShapes(*list, solverScale, shapes, convexes));
        REQUIRE(shapes.Size() == expected.Size());
        REQUIRE(convexes.Size() == 1);
        for (usize index = 0; index < shapes.Size(); ++index) {
            CHECK(shapes[index].kind == kinds[index]);
            CHECK(shapes[index].bone == -1);
            CHECK(ExternalSameShape(shapes[index], expected[index]));
        }

        REQUIRE(convexes[0].planes.Size() == expectedConvexes[0].planes.Size());
        for (usize plane = 0; plane < convexes[0].planes.Size(); ++plane) {
            CHECK(ExternalSameVec(convexes[0].planes[plane].point,
                                  expectedConvexes[0].planes[plane].point));
            CHECK(ExternalSameVec(convexes[0].planes[plane].normal,
                                  expectedConvexes[0].planes[plane].normal));
        }
    }
}

// 11.7.3절: 수가 같은 목록은 시작 pose를 두지 않고(움직이는 컴포넌트를 따라 속도가 있다), 수가
// 바뀌면(0 → 1, 1 → 2, 2 → 0) 시작 pose라 속도가 ≈ 0이다.
TEST(ClothCollisionExternal_Changed) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    ClothCollisionData one(allocator);
    REQUIRE(ExternalSphere(one, Vec3d(0.0, 0.0, -50.0), 1.0f));
    ClothCollisionData two(allocator);
    REQUIRE(ExternalSphere(two, Vec3d(0.0, 0.0, -50.0), 1.0f));
    REQUIRE(ExternalSphere(two, Vec3d(10.0, 0.0, -50.0), 1.0f));
    ClothCollisionData empty(allocator);
    ClothSolverFrame frame = ExternalFrame(nullptr);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const ClothCollisionParticles& particles = ExternalState(solver).cloths[0].externalParticles;
    CHECK(particles.x.Size() == 0);

    // 컴포넌트가 Step마다 x로 1 cm 움직인다(외부 형상은 컴포넌트 공간에 매여 따라간다).
    struct ExternalChangeStep {
        const ClothCollisionData* list;
        usize count;
        bool reset;
    };

    const ExternalChangeStep steps[] = {{&one, 1, true},  {&one, 1, false}, {&two, 2, true},
                                        {&two, 2, false}, {&two, 2, false}, {&empty, 0, true},
                                        {&one, 1, true}};
    for (const ExternalChangeStep& step : steps) {
        frame.componentToWorld.translation.x += 1.0;
        frame.externalCollisions = step.list;
        REQUIRE(solver.Step(frame));
        REQUIRE(particles.x.Size() == step.count);
        for (usize index = 0; index < step.count; ++index) {
            const float speed = ExternalSpeed(particles.v[index]);
            if (step.reset) {
                CHECK(speed < 1.0e-2f);
            } else {
                CHECK(speed > 10.0f);
            }
        }
    }
}

// 11.7.3절: AddCloth 뒤 기존 천의 외부 입자는 다음 Step에서 시작 pose다.
TEST(ClothCollisionExternal_AddCloth) {
    for (int32 pass = 0; pass < 2; ++pass) {
        const bool adds = pass == 1;
        SystemAllocator allocator;
        ClothingData data(allocator);
        REQUIRE(ExternalCloth(data, allocator));
        ClothCollisionData external(allocator);
        REQUIRE(ExternalSphere(external, Vec3d(0.0, 0.0, -50.0), 1.0f));
        ClothSolverFrame frame = ExternalFrame(&external);
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        for (int32 step = 0; step < 3; ++step) {
            frame.componentToWorld.translation.x += 1.0;
            REQUIRE(solver.Step(frame));
        }

        if (adds) {
            REQUIRE(solver.AddCloth(data, frame));
        }

        frame.componentToWorld.translation.x += 1.0;
        REQUIRE(solver.Step(frame));
        const ClothSolverState& state = ExternalState(solver);
        const float speed = ExternalSpeed(state.cloths[0].externalParticles.v[0]);
        if (adds) {
            CHECK(speed < 1.0e-2f);
            CHECK(!state.cloths[0].externalRangeReset);
            // 새 천은 활성 LOD가 없어 외부 입자가 없고 표지도 없다.
            CHECK(state.cloths[1].externalParticles.x.Size() == 0);
            CHECK(!state.cloths[1].externalRangeReset);
        } else {
            CHECK(speed > 10.0f);
        }
    }
}

// 11.7.2절: 컴포넌트 scale 2면 외부 구 위치는 scale을 받지 않고 외부 상자 위치만 2배다(UE 성질).
TEST(ClothCollisionExternal_ComponentScale) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    ClothCollisionData external(allocator);
    REQUIRE(ExternalSphere(external, Vec3d(10.0, 0.0, -50.0), 1.0f));
    ClothCollisionBox box;
    box.localPosition = Vec3d(10.0, 0.0, -50.0);
    box.halfExtents = Vec3d(1.0, 1.0, 1.0);
    REQUIRE(external.boxes.TryPushBack(box));
    ClothSolverFrame frame = ExternalFrame(&external);
    frame.componentToWorld =
        Transform(Quatd::Identity(), Vec3d(3.0, 4.0, 5.0), Vec3d(2.0, 2.0, 2.0));
    frame.solverOrigin = Vec3d(3.0, 4.0, 5.0);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const ClothSolverState& state = ExternalState(solver);
    REQUIRE(state.externalShapes.Size() == 2);
    const ClothCollisionParticles& particles = state.cloths[0].externalParticles;
    // 구: 형상 점은 (10, 0, −50), 입자 이동은 컴포넌트 이동(solver 공간 0)이다.
    CHECK(ExternalSameVecd(state.externalShapes[0].point0, Vec3d(10.0, 0.0, -50.0)));
    CHECK(ExternalSameVec(particles.transforms[0].translation, Vec3(0.0f, 0.0f, 0.0f)));
    // 상자: 기준 이동 (10, 0, −50)에 컴포넌트 scale 2가 걸린다.
    CHECK(ExternalSameVec(particles.transforms[1].translation, Vec3(20.0f, 0.0f, -100.0f)));
}

// 11.7.5절: 규칙은 physics asset 형상 뒤 외부 형상이다(입자·CCD 규칙 모두). asset [A] + 외부 [B]는
// asset [A, B]와 bit가 같다.
TEST(ClothCollisionExternal_RuleOrder) {
    SystemAllocator allocator;
    ClothCollisionData first(allocator);
    REQUIRE(ExternalSphere(first, Vec3d(0.0, 0.0, 0.0), 2.0f));
    ClothCollisionData second(allocator);
    REQUIRE(ExternalBox(second, Vec3d(0.0, 0.0, 0.0), Vec3d(1.5, 1.0, 2.5)));
    Array<ClothCollisionShape> shapesA(allocator);
    Array<ClothCollisionShape> shapesB(allocator);
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    REQUIRE(cloth_solver::BuildClothExternalShapes(first, 1.0, shapesA, convexes));
    REQUIRE(cloth_solver::BuildClothExternalShapes(second, 1.0, shapesB, convexes));
    const Vec3 positions[] = {Vec3(0.5f, 0.3f, 0.1f), Vec3(1.2f, -0.4f, 0.9f),
                              Vec3(-0.2f, 0.8f, -1.1f)};
    const Vec3 previous[] = {Vec3(3.0f, 0.3f, 0.1f), Vec3(3.2f, -0.4f, 0.9f),
                             Vec3(-0.2f, 3.0f, -1.1f)};
    const Quat rotations[] = {Quat::Identity(), Quat(0.0f, 0.0f, 0.6f, 0.8f)};
    const Vec3 origins[] = {Vec3(0.1f, 0.0f, 0.0f), Vec3(0.0f, 0.2f, 0.0f)};

    for (int32 ccd = 0; ccd < 2; ++ccd) {
        Vec3 results[2][3];
        for (int32 variant = 0; variant < 2; ++variant) {
            ClothSolverState state(allocator);
            for (usize i = 0; i < 3; ++i) {
                REQUIRE(state.p.TryPushBack(positions[i]));
                REQUIRE(state.x.TryPushBack(previous[i]));
                REQUIRE(state.invM.TryPushBack(1.0f));
            }

            ClothSolverCloth cloth(allocator);
            REQUIRE(cloth.collisionShapes.TryPushBack(shapesA[0]));
            ClothCollisionParticles* const ranges[] = {&cloth.collisionParticles,
                                                       &cloth.externalParticles};
            if (variant == 0) {
                REQUIRE(state.externalShapes.TryPushBack(shapesB[0]));
            } else {
                REQUIRE(cloth.collisionShapes.TryPushBack(shapesB[0]));
            }

            for (usize j = 0; j < 2; ++j) {
                ClothCollisionParticles& particles =
                    variant == 0 ? *ranges[j] : cloth.collisionParticles;
                const Transform3f frameTransform(rotations[j], origins[j], Vec3(1.0f, 1.0f, 1.0f));
                REQUIRE(particles.x.TryPushBack(origins[j]));
                REQUIRE(particles.r.TryPushBack(rotations[j]));
                REQUIRE(particles.v.TryPushBack(Vec3(0.3f, -0.1f, 0.2f)));
                REQUIRE(particles.w.TryPushBack(Vec3(0.1f, 0.4f, -0.2f)));
                REQUIRE(particles.lastSubframeTransforms.TryPushBack(frameTransform));
                REQUIRE(particles.transforms.TryPushBack(frameTransform));
                REQUIRE(particles.oldTransforms.TryPushBack(frameTransform));
            }

            ClothSolverLod lod(allocator);
            lod.offset = 0;
            lod.count = 3;
            if (ccd == 1) {
                cloth_solver::ApplyClothCcdCollisions(state, cloth, lod, ExternalDelta, 0.5f, 0.3f);
            } else {
                cloth_solver::ApplyClothCollisions(state, cloth, lod, ExternalDelta, 0.5f, 0.3f);
            }

            for (usize i = 0; i < 3; ++i) {
                results[variant][i] = state.p[i];
            }
        }

        for (usize i = 0; i < 3; ++i) {
            CHECK(ExternalSameVec(results[0][i], results[1][i]));
        }

        // 두 형상이 모두 민 입자가 있다(차례가 결과를 가른다).
        CHECK(!ExternalSameVec(results[0][0], positions[0]));
    }
}

// 11.7.5절: 외부 convex 평면이 천 convex보다 많아도 CCD 작업 배열 용량이 덮여 천이 그 위에 선다.
TEST(ClothCollisionExternal_CcdCapacity) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    data.config.useCcd = true;
    ClothCollisionData external(allocator);
    // 윗면이 z = 0인 정육면체다(천은 z = 3에서 떨어진다).
    REQUIRE(ExternalCube(external, Vec3d(5.0, 5.0, -50.0), 50.0));
    const ClothSolverFrame frame = ExternalFrame(&external);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    CHECK(ExternalState(solver).ccdHits.Capacity() == 0);
    REQUIRE(ExternalRun(solver, frame, 40));
    CHECK(ExternalState(solver).ccdHits.Capacity() >= 6);
    for (uint32 i = 0; i < 3; ++i) {
        CHECK(solver.Positions(0)[i].z > 0.9f);
        CHECK(solver.Positions(0)[i].z < 1.5f);
    }
}

// 11.7.4절: 활성 LOD가 없는 천의 외부 상태는 그대로이고, 다시 켜면 reset이 외부 입자도 덮는다.
TEST(ClothCollisionExternal_NoLod) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    ClothCollisionData external(allocator);
    REQUIRE(ExternalSphere(external, Vec3d(0.0, 0.0, -50.0), 1.0f));
    REQUIRE(ExternalSphere(external, Vec3d(5.0, 0.0, -50.0), 1.0f));
    ClothSolverFrame frame = ExternalFrame(&external);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(1, 0));
    for (int32 step = 0; step < 3; ++step) {
        frame.componentToWorld.translation.x += 1.0;
        REQUIRE(solver.Step(frame));
    }

    const ClothSolverState& state = ExternalState(solver);
    CHECK(state.cloths[0].externalParticles.x.Size() == 0);
    CHECK(state.cloths[1].externalParticles.x.Size() == 2);
    REQUIRE(solver.SetActiveLod(0, 0));
    frame.componentToWorld.translation.x += 1.0;
    REQUIRE(solver.Step(frame));
    const ClothCollisionParticles& particles = state.cloths[0].externalParticles;
    REQUIRE(particles.x.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        CHECK(ExternalSpeed(particles.v[index]) < 1.0e-2f);
    }
}

// 11.7.1절: 잘못된 외부 목록은 모든 Step에서 InvalidArgument이고 상태가 그대로다.
TEST(ClothCollisionExternal_Invalid) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ExternalCloth(data, allocator));
    ClothCollisionData good(allocator);
    REQUIRE(ExternalSphere(good, Vec3d(0.0, 0.0, -50.0), 1.0f));
    ClothSolverFrame frame = ExternalFrame(&good);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(ExternalRun(solver, frame, 3));
    const ClothSolverState& state = ExternalState(solver);
    const Vec3 before = solver.Positions(0)[0];
    const Transform3f transformBefore = state.cloths[0].externalParticles.transforms[0];

    constexpr usize caseCount = 8;
    const float infinity = platform::PlatformMath::Infinity<float>();
    for (usize index = 0; index < caseCount; ++index) {
        ClothCollisionData bad(allocator);
        REQUIRE(ExternalSphere(bad, Vec3d(0.0, 0.0, -50.0), 1.0f));
        REQUIRE(ExternalSphere(bad, Vec3d(0.0, 0.0, -40.0), 1.0f));
        ClothCollisionConnection connection;
        connection.sphere0 = 0;
        connection.sphere1 = 1;
        switch (index) {
        case 0:
            connection.sphere1 = 2;
            break;
        case 1:
            connection.sphere1 = 0;
            break;
        case 2:
            connection.sphere0 = -1;
            break;
        case 3:
            bad.spheres[0].radius = infinity;
            break;
        case 4:
            bad.spheres[1].localPosition.z = static_cast<double>(infinity);
            break;
        case 5:
            REQUIRE(ExternalBox(bad, Vec3d(0.0, static_cast<double>(infinity), 0.0),
                                Vec3d(1.0, 1.0, 1.0)));
            break;
        case 6:
            REQUIRE(ExternalBox(bad, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)));
            bad.boxes[0].localRotation = Quatd(0.0, 0.0, 0.6, 0.9);
            break;
        default:
            REQUIRE(ExternalCube(bad, Vec3d(0.0, 0.0, 0.0), 1.0));
            bad.convexes[0].surfacePoints[3].x = static_cast<double>(infinity);
            break;
        }

        REQUIRE(bad.connections.TryPushBack(connection));
        CHECK(!cloth_solver::ValidExternalCollisions(bad));
        ClothSolverFrame broken = frame;
        broken.externalCollisions = &bad;
        const auto stepped = solver.Step(broken);
        CHECK(!stepped);
        CHECK(stepped.Error() == ErrorCode::InvalidArgument);
        // Update 자리가 아닌 delta 0 Step도 검사한다.
        broken.deltaTime = 0.0f;
        const auto idle = solver.Step(broken);
        CHECK(!idle);
        CHECK(ExternalSameVec(solver.Positions(0)[0], before));
        CHECK(state.externalShapes.Size() == 1);
        CHECK(ExternalSameVec(state.cloths[0].externalParticles.transforms[0].translation,
                              transformBefore.translation));
    }

    // 쓸 수 없는 convex 모양은 검사 오류가 아니라 Warning과 단위 구다(11.5.9절).
    ClothCollisionData degenerate(allocator);
    REQUIRE(ExternalCube(degenerate, Vec3d(0.0, 0.0, 0.0), 1.0));
    degenerate.convexes[0].faces[2].indexCount = 0;
    CHECK(cloth_solver::ValidExternalCollisions(degenerate));
    frame.externalCollisions = &degenerate;
    REQUIRE(solver.Step(frame));
    REQUIRE(state.externalShapes.Size() == 1);
    CHECK(state.externalShapes[0].kind == ClothCollisionShapeKind::Sphere);
    CHECK(state.externalShapes[0].radius0 == 1.0);
}

// 11.7.1절: null 목록과 빈 목록은 같다.
TEST(ClothCollisionExternal_Null) {
    Vec3 results[2][3];
    for (int32 pass = 0; pass < 2; ++pass) {
        SystemAllocator allocator;
        ClothingData data(allocator);
        REQUIRE(ExternalCloth(data, allocator));
        ClothCollisionData empty(allocator);
        const ClothSolverFrame frame = ExternalFrame(pass == 0 ? nullptr : &empty);
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(ExternalRun(solver, frame, 10));
        for (uint32 i = 0; i < 3; ++i) {
            results[pass][i] = solver.Positions(0)[i];
        }
    }

    for (usize i = 0; i < 3; ++i) {
        CHECK(ExternalSameVec(results[0][i], results[1][i]));
    }
}

} // namespace cloth_collision_external_tests_file
