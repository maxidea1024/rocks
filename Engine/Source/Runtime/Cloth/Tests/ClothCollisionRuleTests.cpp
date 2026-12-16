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
    Array<cloth_convex::ClothConvexFaces> convexes(allocator);
    if (!cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes,
                                                 convexes) ||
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

Vec3 RuleNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec3d RuleWiden(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

bool RuleSameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool RuleSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

// 단위 규칙 대조의 충돌 입자 틀이다.
struct RuleShapeFrame {
    Vec3 x;
    Quat r;
    Vec3 v;
    Vec3 w;
};

// 시험 안 모델이 지난 마찰 갈래다.
struct RuleBranches {
    bool partial = false;
    bool full = false;
    bool skipped = false;
};

// 11.4.4절 식을 시험 안에서 따로 계산한다(역회전은 켤레 회전, cross는 UE CrossProduct 차례).
void RuleReference(Vec3* p, const Vec3* x, const float* invM, usize count,
                   const ClothCollisionShape* shapes, const RuleShapeFrame* frames,
                   usize shapeCount, float dt, float thickness, float friction,
                   RuleBranches& branches) noexcept {
    for (usize i = 0; i < count; ++i) {
        if (invM[i] == 0.0f) {
            continue;
        }

        for (usize j = 0; j < shapeCount; ++j) {
            const RuleShapeFrame& frame = frames[j];
            const Vec3 local = frame.r.Conjugate().RotateVector(p[i] - frame.x);
            Vec3d normal;
            const float phi = static_cast<float>(
                cloth_solver::ClothCollisionPhi(shapes[j], RuleWiden(local), normal));
            const float penetration = thickness - phi;
            if (!(penetration > 0.0f)) {
                continue;
            }

            const Vec3 n = frame.r.RotateVector(RuleNarrow(normal));
            p[i] = p[i] + n * penetration;
            if (!(friction > 1.0e-4f)) {
                continue;
            }

            const Vec3 arm = p[i] - frame.x;
            const Vec3 cross(frame.w.y * arm.z - frame.w.z * arm.y,
                             frame.w.z * arm.x - frame.w.x * arm.z,
                             frame.w.x * arm.y - frame.w.y * arm.x);
            const Vec3 delta = (p[i] - x[i]) - (frame.v + cross) * dt;
            const float along = delta.x * n.x + delta.y * n.y + delta.z * n.z;
            const Vec3 tangent = delta - n * along;
            const float length =
                math::Sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
            if (!(length >= 1.0e-8f)) {
                branches.skipped = true;
                continue;
            }

            const float limit = penetration * friction;
            if (limit <= length) {
                branches.partial = true;
            } else {
                branches.full = true;
            }

            const float correction = limit <= length ? limit : length;
            p[i] = p[i] - tangent * (correction / length);
        }
    }
}

// 상태를 직접 세워 제품 규칙을 한 번 부르고 입자 위치를 out에 둔다.
bool RuleApply(const Vec3* p, const Vec3* x, const float* invM, usize count,
               const ClothCollisionShape* shapes, const RuleShapeFrame* frames, usize shapeCount,
               float dt, float thickness, float friction, Vec3* out) noexcept {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    for (usize i = 0; i < count; ++i) {
        if (!state.p.TryPushBack(p[i]) || !state.x.TryPushBack(x[i]) ||
            !state.invM.TryPushBack(invM[i])) {
            return false;
        }
    }

    ClothSolverCloth cloth(allocator);
    ClothCollisionParticles& particles = cloth.collisionParticles;
    for (usize j = 0; j < shapeCount; ++j) {
        if (!cloth.collisionShapes.TryPushBack(shapes[j]) ||
            !particles.x.TryPushBack(frames[j].x) || !particles.r.TryPushBack(frames[j].r) ||
            !particles.v.TryPushBack(frames[j].v) || !particles.w.TryPushBack(frames[j].w)) {
            return false;
        }
    }

    ClothSolverLod lod(allocator);
    lod.offset = 0;
    lod.count = static_cast<uint32>(count);
    cloth_solver::ApplyClothCollisions(state, cloth, lod, dt, thickness, friction);
    for (usize i = 0; i < count; ++i) {
        out[i] = state.p[i];
    }

    return true;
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

    // 높이가 1e-8f 이하면 큰 반경이다(경계 1e-8f는 큰 반경, 그 위는 t = 0의 r1).
    ClothCollisionShape flat = tapered;
    flat.segmentLength = 0.0f;
    CHECK(cloth_solver::ClothCollisionPhi(flat, Vec3d(5.0, 0.0, 0.0), normal) == 3.0);
    flat.segmentLength = 1.0e-8f;
    CHECK(cloth_solver::ClothCollisionPhi(flat, Vec3d(5.0, 0.0, 0.0), normal) == 3.0);
    flat.segmentLength = 2.0e-8f;
    CHECK(cloth_solver::ClothCollisionPhi(flat, Vec3d(5.0, 0.0, 0.0), normal) == 4.0);
}

// 저장 정밀도(11.4.2–11.4.3절): 기울어진 캡슐·테이퍼드 캡슐은 float 끝점·축 단계를 따로 계산한
// bit와 같고, 모두 double로 한 계산과 다르다.
TEST(ClothCollisionRule_PhiPrecision) {
    const Vec3d start(0.1, 0.2, 0.3);
    const Vec3d end(1.7, -2.3, 4.1);
    const Vec3d point(2.3, 0.7, 1.9);
    Vec3d normal;

    // 캡슐: X1f = float(P0), 축 = Chaos float SafeNormalize(float(P1) − X1f)(성분 나눗셈).
    const ClothCollisionShape capsule = RuleConnected(start, 0.5f, end, 0.5f);
    REQUIRE(capsule.kind == ClothCollisionShapeKind::Capsule);
    {
        const Vec3 origin = RuleNarrow(capsule.point0);
        const Vec3 span = RuleNarrow(capsule.point1) - origin;
        const float length = math::Sqrt(span.x * span.x + span.y * span.y + span.z * span.z);
        const Vec3 axis(span.x / length, span.y / length, span.z / length);
        const Vec3 offset = RuleNarrow(point - RuleWiden(origin));
        float along = offset.x * axis.x + offset.y * axis.y + offset.z * axis.z;
        along = along < 0.0f ? 0.0f : (along < length ? along : length);
        Vec3d expectedNormal = point - RuleWiden(axis * along + origin);
        const double size =
            math::Sqrt(expectedNormal.x * expectedNormal.x + expectedNormal.y * expectedNormal.y +
                       expectedNormal.z * expectedNormal.z);
        const double expected = size - 0.5;
        const double phi = cloth_solver::ClothCollisionPhi(capsule, point, normal);
        CHECK(RuleSameDouble(phi, expected));
        CHECK(RuleSameDouble(normal.x, expectedNormal.x / size));

        // 모두 double이면 다른 값이다.
        const Vec3d direction = capsule.point1 - capsule.point0;
        const double fullLength = math::Sqrt(direction.x * direction.x + direction.y * direction.y +
                                             direction.z * direction.z);
        const Vec3d unit(direction.x / fullLength, direction.y / fullLength,
                         direction.z / fullLength);
        const Vec3d relative = point - capsule.point0;
        const double t = relative.x * unit.x + relative.y * unit.y + relative.z * unit.z;
        const Vec3d gap = point - (capsule.point0 + unit * t);
        const double doublePhi = math::Sqrt(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z) - 0.5;
        CHECK(!RuleSameDouble(phi, doublePhi));
    }

    // 테이퍼드: 축 = float(GetSafeNormal_d(P1 − P0))(1/√ 곱), 높이 = float(‖·‖_d).
    const ClothCollisionShape tapered = RuleConnected(start, 0.5f, end, 0.8f);
    REQUIRE(tapered.kind == ClothCollisionShapeKind::TaperedCapsule);
    {
        const Vec3d difference = tapered.point1 - tapered.point0;
        const double squared =
            difference.x * difference.x + difference.y * difference.y + difference.z * difference.z;
        const double scale = 1.0 / math::Sqrt(squared);
        const Vec3 axis =
            RuleNarrow(Vec3d(difference.x * scale, difference.y * scale, difference.z * scale));
        const float height = static_cast<float>(math::Sqrt(squared));
        CHECK(RuleSameVec(tapered.segmentAxis, axis));
        CHECK(platform::BitCast<uint32>(tapered.segmentLength) ==
              platform::BitCast<uint32>(height));
        const Vec3 origin = RuleNarrow(tapered.point0);
        const Vec3 offset = RuleNarrow(point - RuleWiden(origin));
        float along = offset.x * axis.x + offset.y * axis.y + offset.z * axis.z;
        along = along < 0.0f ? 0.0f : (along < height ? along : height);
        const float radius = 0.5f + (along / height) * (0.8f - 0.5f);
        const Vec3d expectedNormal = point - RuleWiden(origin + axis * along);
        const double size =
            math::Sqrt(expectedNormal.x * expectedNormal.x + expectedNormal.y * expectedNormal.y +
                       expectedNormal.z * expectedNormal.z);
        CHECK(RuleSameDouble(cloth_solver::ClothCollisionPhi(tapered, point, normal),
                             size - static_cast<double>(radius)));
    }
}

// 규칙 단위 대조(11.4.4절): 회전·이동하는 충돌 틀 둘을 차례로 건 결과가 시험 안 계산과 bit로
// 같다. 역질량 0·침투 없는 입자는 그대로이고, 마찰은 부분 보정·완전 정지 두 갈래를 모두 지난다.
TEST(ClothCollisionRule_Direct) {
    SystemAllocator allocator;
    ClothCollisionData first(allocator);
    REQUIRE(RuleBox(first, -1, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 2.0, 3.0)));
    ClothCollisionData second(allocator);
    REQUIRE(RuleBox(second, -1, Vec3d(0.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0)));
    const ClothCollisionShape shapes[] = {RuleShape(first), RuleShape(second)};
    REQUIRE(shapes[0].kind == ClothCollisionShapeKind::Box);
    REQUIRE(shapes[1].kind == ClothCollisionShapeKind::Box);

    // 첫 틀은 z축 90° 회전·선속도·각속도가 있고, 둘째 틀은 첫 틀이 민 점을 다시 민다.
    const float half = 0.70710677f;
    const RuleShapeFrame frames[] = {{Vec3(10.0f, 0.0f, 0.0f), Quat(0.0f, 0.0f, half, half),
                                      Vec3(0.3f, -0.2f, 0.1f), Vec3(0.5f, -1.0f, 2.0f)},
                                     {Vec3(10.5f, 0.2f, 0.1f), Quat::Identity(),
                                      Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)}};
    const Vec3 positions[] = {Vec3(10.2f, 0.3f, 0.1f), Vec3(30.0f, 30.0f, 30.0f),
                              Vec3(10.3f, 0.4f, 0.2f), Vec3(10.1f, -0.2f, 0.5f)};
    const Vec3 previous[] = {Vec3(10.2f, 0.3f, 0.1f), Vec3(30.0f, 30.0f, 30.0f),
                             Vec3(10.0f, 0.1f, 0.25f), Vec3(10.1f, -0.25f, 0.5f)};
    const float invM[] = {0.0f, 1.0f, 1.0f, 1.0f};
    constexpr usize count = 4;
    constexpr float dt = 1.0f / 60.0f;
    constexpr float thickness = 0.5f;
    const float frictions[] = {0.0f, 0.01f, 100.0f};
    RuleBranches branches;
    for (const float friction : frictions) {
        Vec3 actual[count];
        REQUIRE(RuleApply(positions, previous, invM, count, shapes, frames, 2, dt, thickness,
                          friction, actual));
        Vec3 expected[count] = {positions[0], positions[1], positions[2], positions[3]};
        RuleReference(expected, previous, invM, count, shapes, frames, 2, dt, thickness, friction,
                      branches);
        for (usize i = 0; i < count; ++i) {
            CHECK(RuleSameVec(actual[i], expected[i]));
        }

        CHECK(RuleSameVec(actual[0], positions[0]));
        CHECK(RuleSameVec(actual[1], positions[1]));
        CHECK(!RuleSameVec(actual[2], positions[2]));
    }

    CHECK(branches.partial);
    CHECK(branches.full);

    // 접선이 정확히 0(ℓ < 1e-8f)이면 마찰을 건너뛰고 법선으로만 민다.
    const RuleShapeFrame still[] = {
        {Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)}};
    const Vec3 inside[] = {Vec3(0.5f, 0.0f, 0.0f)};
    const float moving[] = {1.0f};
    Vec3 pushed[1];
    REQUIRE(RuleApply(inside, inside, moving, 1, shapes, still, 1, dt, thickness, 0.8f, pushed));
    CHECK(RuleSameVec(pushed[0], Vec3(1.5f, 0.0f, 0.0f)));
    RuleBranches skip;
    Vec3 model[] = {inside[0]};
    RuleReference(model, inside, moving, 1, shapes, still, 1, dt, thickness, 0.8f, skip);
    CHECK(skip.skipped);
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
    // UE −AxisVector(k)라 다른 두 성분은 −0이다.
    CHECK(RuleSameDouble(normal.y, -0.0));
    CHECK(RuleSameDouble(normal.z, -0.0));
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(2.0, 3.0, 0.0), normal) == math::Sqrt(2.0));
    const double diagonal = 1.0 / math::Sqrt(2.0);
    CHECK(math::Abs(normal.x - diagonal) <= 1.0e-15);
    CHECK(math::Abs(normal.y - diagonal) <= 1.0e-15);

    // 면 바로 밖: 길이² < (double)1e-4f라 (1, 0, 0)·0이고 부호 갈래도 (1, 0, 0)이다.
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(1.00001, 2.00001, 0.0), normal) == 0.0);
    CHECK(normal == Vec3d(1.0, 0.0, 0.0));
    // −x 면 바로 밖도 n = +X, φ = 0이다(UE 그대로인 특이 동작 — 11.4.3절).
    CHECK(cloth_solver::ClothCollisionPhi(box, Vec3d(-1.005, 0.0, 0.0), normal) == 0.0);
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

// useCcd(11.4.1절·11.6.1절): CCD 천에는 이 규칙 대신 CCD 규칙을 걸어 상자 위에 머문다.
TEST(ClothCollisionRule_CcdCloth) {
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
    for (uint32 i = 0; i < 3; ++i) {
        CHECK(solver.Positions(0)[i].z > 0.9f);
        CHECK(solver.Positions(0)[i].z < 1.5f);
    }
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
