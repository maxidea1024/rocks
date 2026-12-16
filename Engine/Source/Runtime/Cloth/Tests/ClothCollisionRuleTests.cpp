#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// CX5c 입자 충돌 규칙 시험이다(Docs/Design/ClothSimulation 11.4.6절).
using namespace rocks;

namespace cloth_collision_rule_tests_file {

namespace {

constexpr float RuleDelta = 1.0f / 60.0f;
const Vec3 RuleTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                             Vec3(1.0f, 12.0f, 3.0f)};
const uint32 RuleTriangleIndices[] = {0, 1, 2};
const float RuleFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 RuleBoneMatrices[] = {Mat4::Identity()};

// 동적 삼각형 하나인 천이다(기준 본 0).
bool RuleCloth(ClothingData& data, Allocator& allocator) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(RuleTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(RuleTriangleIndices, 3))) {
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
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(RuleFree, 3)));
}

// 본 bone(usedBones 0)에 매인 상자 하나다(중심 center, 반 크기 half).
bool RuleBox(ClothCollisionData& collision, int32 bone, const Vec3d& center,
             const Vec3d& half) noexcept {
    ClothCollisionBox box;
    box.bone = 0;
    box.localPosition = center;
    box.halfExtents = half;
    return collision.usedBones.TryPushBack(bone).IsOk() && collision.boxes.TryPushBack(box).IsOk();
}

// 본 없는 구 하나다.
bool RuleSphere(ClothCollisionData& collision, const Vec3d& center, float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = 0;
    sphere.radius = radius;
    sphere.localPosition = center;
    return collision.usedBones.TryPushBack(-1).IsOk() &&
           collision.spheres.TryPushBack(sphere).IsOk();
}

ClothSolverFrame RuleFrame(const Transform3f* bones, usize boneCount) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = RuleDelta;
    frame.boneMatrices = Span<const Mat4>(RuleBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(bones, boneCount);
    return frame;
}

const Transform3f RuleIdentityBones[] = {Transform3f::Identity(), Transform3f::Identity()};

// 천 cloth의 입자 i를 형상 j에 대한 (φ_f, n) 값으로 본다(11.4.4절 1–3).
float RulePhi(const ClothSolver& solver, uint32 cloth, uint32 i, usize j) noexcept {
    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    const ClothSolverCloth& target = state.cloths[cloth];
    const Vec3 point = solver.Positions(cloth)[i];
    const Vec3 local =
        target.collisionParticles.r[j].UnrotateVector(point - target.collisionParticles.x[j]);
    Vec3d normal;
    return static_cast<float>(cloth_solver::ClothCollisionPhi(target.collisionShapes[j],
                                                              Vec3d(static_cast<double>(local.x),
                                                                    static_cast<double>(local.y),
                                                                    static_cast<double>(local.z)),
                                                              normal));
}

bool RuleRun(ClothSolver& solver, const ClothSolverFrame& frame, int32 steps) noexcept {
    for (int32 step = 0; step < steps; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    return true;
}

// 형상 하나를 형상 목록 규칙으로 만든다(배율 1).
ClothCollisionShape RuleShape(const ClothCollisionData& collision) noexcept {
    SystemAllocator allocator;
    Array<ClothCollisionShape> shapes(allocator);
    if (!cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes) ||
        shapes.Size() != 1) {
        return ClothCollisionShape{};
    }

    return shapes[0];
}

ClothCollisionShape RuleConnected(const Vec3d& p0, float r0, const Vec3d& p1, float r1) noexcept {
    SystemAllocator allocator;
    ClothCollisionData collision(allocator);
    ClothCollisionSphere sphere;
    sphere.bone = 0;
    sphere.localPosition = p0;
    sphere.radius = r0;
    (void)collision.spheres.TryPushBack(sphere);
    sphere.localPosition = p1;
    sphere.radius = r1;
    (void)collision.spheres.TryPushBack(sphere);
    ClothCollisionConnection connection;
    connection.sphere0 = 0;
    connection.sphere1 = 1;
    (void)collision.connections.TryPushBack(connection);
    return RuleShape(collision);
}

} // namespace

// 구·캡슐·테이퍼드 캡슐 거리 식(11.4.3절): 밖 점, 중심 가까이(법선 (1, 0, 0)), 0 길이 캡슐.
TEST(ClothCollisionRule_PhiRound) {
    SystemAllocator allocator;
    ClothCollisionData sphereData(allocator);
    REQUIRE(RuleSphere(sphereData, Vec3d(0.0, 0.0, 0.0), 1.0f));
    const ClothCollisionShape sphere = RuleShape(sphereData);
    REQUIRE(sphere.kind == ClothCollisionShapeKind::Sphere);
    Vec3d normal;
    CHECK(cloth_solver::ClothCollisionPhi(sphere, Vec3d(3.0, 4.0, 0.0), normal) == 4.0);
    CHECK(normal == Vec3d(0.6, 0.8, 0.0));
    CHECK(cloth_solver::ClothCollisionPhi(sphere, Vec3d(0.001, 0.0, 0.0), normal) == -1.0);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));

    const ClothCollisionShape capsule =
        RuleConnected(Vec3d(0.0, 0.0, 0.0), 1.0f, Vec3d(0.0, 0.0, 10.0), 1.0f);
    REQUIRE(capsule.kind == ClothCollisionShapeKind::Capsule);
    CHECK(capsule.segmentLength == 10.0f);
    CHECK(cloth_solver::ClothCollisionPhi(capsule, Vec3d(2.0, 0.0, 5.0), normal) == 1.0);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));
    CHECK(cloth_solver::ClothCollisionPhi(capsule, Vec3d(0.0, 0.0, 13.0), normal) == 2.0);
    CHECK(normal == Vec3d(0.0, 0.0, 1.0));

    // 전체 길이 0.005: float SafeNormalize 길이²(2.5e-5) < 1e-4f라 길이 0, P0 중심 구다.
    const ClothCollisionShape stub =
        RuleConnected(Vec3d(0.0, 0.0, 0.0), 1.0f, Vec3d(0.0, 0.0, 0.005), 1.0f);
    REQUIRE(stub.kind == ClothCollisionShapeKind::Capsule);
    CHECK(stub.segmentLength == 0.0f);
    CHECK(stub.segmentAxis == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(cloth_solver::ClothCollisionPhi(stub, Vec3d(0.0, 0.0, 2.0), normal) == 1.0);

    const ClothCollisionShape tapered =
        RuleConnected(Vec3d(0.0, 0.0, 0.0), 1.0f, Vec3d(0.0, 0.0, 10.0), 2.0f);
    REQUIRE(tapered.kind == ClothCollisionShapeKind::TaperedCapsule);
    CHECK(tapered.segmentAxis == Vec3(0.0f, 0.0f, 1.0f));
    CHECK(tapered.segmentLength == 10.0f);
    CHECK(cloth_solver::ClothCollisionPhi(tapered, Vec3d(5.0, 0.0, 5.0), normal) == 3.5);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));

    // 높이가 1e-8f 이하면 큰 반경이다.
    ClothCollisionShape flat = tapered;
    flat.segmentLength = 0.0f;
    CHECK(cloth_solver::ClothCollisionPhi(flat, Vec3d(5.0, 0.0, 0.0), normal) == 3.0);
}

// 상자 거리 식(11.4.3절): 안쪽 축·동점 축, 밖 모서리, 면 바로 밖의 부호 갈래.
TEST(ClothCollisionRule_PhiBox) {
    SystemAllocator allocator;
    ClothCollisionData data(allocator);
    REQUIRE(RuleBox(data, -1, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 2.0, 3.0)));
    const ClothCollisionShape box = RuleShape(data);
    REQUIRE(box.kind == ClothCollisionShapeKind::Box);
    Vec3d normal;
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(0.5, 0.0, 0.0), normal) == -0.5);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(-0.5, 0.0, 0.0), normal) == -0.5);
    CHECK(normal == Vec3d(-1.0, 0.0, 0.0));
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(2.0, 3.0, 0.0), normal) == math::Sqrt(2.0));
    const double diagonal = 1.0 / math::Sqrt(2.0);
    CHECK(math::Abs(normal.x - diagonal) <= 1.0e-15);
    CHECK(math::Abs(normal.y - diagonal) <= 1.0e-15);

    // 면 바로 밖: 길이² < (double)1e-4f라 (1, 0, 0)·0이고 부호 갈래도 (1, 0, 0)이다.
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(1.00001, 2.00001, 0.0), normal) == 0.0);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));

    // 정육면체 중심의 동점: x > y도 y > z도 아니라 z축, D⁺_z > D⁻_z가 아니라 −z다.
    ClothCollisionData cube(allocator);
    REQUIRE(RuleBox(cube, -1, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)));
    CHECK(cloth_solver::ClothCollisionPhi(RuleShape(cube), Vec3d(0.0, 0.0, 0.0), normal) == -1.0);
    CHECK(normal == Vec3d(0.0, 0.0, -1.0));
}

// 규칙(11.4.4절): 구 위에 떨어진 천은 두께만큼 떨어져 멈추고, 충돌이 없으면 지나 떨어진다.
TEST(ClothCollisionRule_RestOnSphere) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuleCloth(data, allocator));
    ClothCollisionData collision(allocator);
    REQUIRE(RuleSphere(collision, Vec3d(5.0, 5.0, -100.0), 100.0f));
    const ClothSolverFrame frame = RuleFrame(RuleIdentityBones, 1);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame, &collision));
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.SetActiveLod(1, 0));
    REQUIRE(RuleRun(solver, frame, 40));
    for (uint32 i = 0; i < 3; ++i) {
        CHECK(RulePhi(solver, 0, i, 0) >= 1.0f - 1.0e-3f);
        CHECK(RulePhi(solver, 0, i, 0) < 1.5f);
        // 충돌 없는 천(다른 그룹)은 구를 지나 떨어진다.
        CHECK(solver.Positions(1)[i].z < -2.0f);
    }
}

// 두께(11.4.1절): collisionThickness × meshScale만큼 떨어져 멈춘다.
TEST(ClothCollisionRule_Thickness) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuleCloth(data, allocator));
    data.config.collisionThickness = 1.5f;
    ClothCollisionData collision(allocator);
    REQUIRE(RuleBox(collision, -1, Vec3d(0.0, 0.0, -10.0), Vec3d(100.0, 100.0, 10.0)));
    ClothSolverFrame frame = RuleFrame(RuleIdentityBones, 1);
    frame.meshScale = 2.0f;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame, &collision));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(RuleRun(solver, frame, 40));
    for (uint32 i = 0; i < 3; ++i) {
        CHECK(math::Abs(solver.Positions(0)[i].z - 3.0f) < 1.0e-3f);
    }
}

// useCcd(11.4.1절): CCD 천에는 이 규칙을 걸지 않는다(CX5e 전까지 충돌 없음).
TEST(ClothCollisionRule_SkipCcd) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(RuleCloth(data, allocator));
    data.config.useCcd = true;
    ClothCollisionData collision(allocator);
    REQUIRE(RuleBox(collision, -1, Vec3d(0.0, 0.0, -10.0), Vec3d(100.0, 100.0, 10.0)));
    const ClothSolverFrame frame = RuleFrame(RuleIdentityBones, 1);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame, &collision));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(RuleRun(solver, frame, 40));
    CHECK(solver.Positions(0)[0].z < -2.0f);
}

// 마찰(11.4.4절 7): 옆으로 움직이는 상자 위 천은 μ > 1e-4f면 끌려가고, μ = 0·1e-4f면 x가 그대로다.
TEST(ClothCollisionRule_Friction) {
    const float frictions[] = {0.0f, 1.0e-4f, 2.0e-4f, 0.8f};
    float movedX[4] = {};
    for (usize index = 0; index < 4; ++index) {
        SystemAllocator allocator;
        ClothingData data(allocator);
        REQUIRE(RuleCloth(data, allocator));
        data.config.frictionCoefficient = frictions[index];
        ClothCollisionData collision(allocator);
        REQUIRE(RuleBox(collision, 1, Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 100.0, 1.0)));
        Transform3f bones[] = {Transform3f::Identity(), Transform3f::Identity()};
        ClothSolverFrame frame = RuleFrame(bones, 2);
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame, &collision));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(RuleRun(solver, frame, 20));
        for (int32 step = 0; step < 20; ++step) {
            bones[1].translation.x += 0.5f;
            REQUIRE(solver.Step(frame));
        }

        movedX[index] = solver.Positions(0)[0].x;
    }

    CHECK(movedX[0] == RuleTriangle[0].x);
    CHECK(platform::BitCast<uint32>(movedX[1]) == platform::BitCast<uint32>(movedX[0]));
    CHECK(movedX[2] > movedX[0]);
    CHECK(movedX[3] > movedX[2]);
}

} // namespace cloth_collision_rule_tests_file
