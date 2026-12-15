#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// CX5b 충돌 입자 상태 시험이다(Docs/Design/ClothSimulation 11.3.8절). 상태는 11.3절 식을 시험
// 안에서 다시 계산한 모델과 bit로 맞춘다(맞바꾸기·시작 pose·시뮬레이션 전 변환·float 누적 시간
// 순서).
using namespace rocks;

namespace cloth_collision_particle_tests_file {

namespace {

constexpr float ParticleDelta = 1.0f / 60.0f;
constexpr int32 ParticleSubsteps = 3;
constexpr uint32 ParticleShapeCount = 3;
const Vec3 ParticleTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                 Vec3(1.0f, 12.0f, 3.0f)};
const uint32 ParticleTriangleIndices[] = {0, 1, 2};
const float ParticleFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 ParticleBoneMatrices[] = {Mat4::Identity()};
const uint16 ParticleSource[] = {2, 0, 1};

bool ParticleAddLod(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(ParticleTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(ParticleTriangleIndices, 3))) {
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
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(ParticleFree, 3)));
}

bool ParticleFillTransition(Array<ClothRenderMapping>& skin) noexcept {
    for (usize j = 0; j < 3; ++j) {
        ClothRenderMapping mapping;
        mapping.positionBaryCoordsAndDist = Vec4(1.0f, 0.0f, 0.0f, 0.5f);
        for (usize k = 0; k < 3; ++k) {
            mapping.sourceIndices[k] = ParticleSource[j];
        }

        mapping.sourceIndices[3] = 0;
        if (!skin.TryPushBack(mapping)) {
            return false;
        }
    }

    return true;
}

// 삼각형 LOD lodCount개(이웃 사이 전환 자료 포함), substep 3인 천이다.
bool ParticleCloth(ClothingData& data, Allocator& allocator, uint32 lodCount) noexcept {
    data.sharedConfig.subdivisionCount = ParticleSubsteps;
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (!ParticleAddLod(data, allocator)) {
            return false;
        }
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (lod > 0 && !ParticleFillTransition(data.lods[lod].transitionUpSkinData)) {
            return false;
        }

        if (lod + 1 < lodCount && !ParticleFillTransition(data.lods[lod].transitionDownSkinData)) {
            return false;
        }
    }

    return true;
}

// 형상 셋: 본 −1 구, 범위 밖 본(7) 구, 본 0에 매인 상자(기준 회전·이동).
bool ParticleCollision(ClothCollisionData& collision, int32 boxBone) noexcept {
    ClothCollisionSphere free;
    free.bone = 1;
    free.radius = 1.0f;
    free.localPosition = Vec3d(1.0, 0.0, 0.0);
    ClothCollisionSphere outside = free;
    outside.bone = 2;
    ClothCollisionBox box;
    box.bone = 0;
    box.localPosition = Vec3d(0.5, -1.0, 2.0);
    box.localRotation = Quatd(0.0, 0.0, 0.6, 0.8);
    box.halfExtents = Vec3d(1.0, 2.0, 3.0);
    return collision.usedBones.TryPushBack(boxBone).IsOk() &&
           collision.usedBones.TryPushBack(-1).IsOk() &&
           collision.usedBones.TryPushBack(7).IsOk() &&
           collision.spheres.TryPushBack(free).IsOk() &&
           collision.spheres.TryPushBack(outside).IsOk() && collision.boxes.TryPushBack(box).IsOk();
}

// 본 pose 둘이다(단위 회전 — 0.6² + 0.8²).
const Transform3f ParticlePoseA(Quat(0.0f, 0.0f, 0.6f, 0.8f), Vec3(1.0f, 2.0f, 3.0f),
                                Vec3(1.0f, 1.0f, 1.0f));
const Transform3f ParticlePoseB(Quat(0.6f, 0.0f, 0.0f, 0.8f), Vec3(2.5f, -1.0f, 4.0f),
                                Vec3(1.0f, 1.0f, 1.0f));

ClothSolverFrame ParticleFrame(const Transform3f* bones) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = ParticleDelta;
    frame.boneMatrices = Span<const Mat4>(ParticleBoneMatrices, 1);
    frame.boneTransforms = Span<const Transform3f>(bones, 1);
    frame.componentToWorld =
        Transform(Quatd(0.0, 0.6, 0.0, 0.8), Vec3d(5.0, 6.0, 7.0), Vec3d(1.5, 1.5, 1.5));
    frame.solverOrigin = Vec3d(1.0, 1.0, 1.0);
    frame.solverScale = 2.0;
    return frame;
}

const ClothCollisionParticles& ParticleState(const ClothSolver& solver) noexcept {
    return ClothSolverTestAccess::State(solver).cloths[0].collisionParticles;
}

const ClothSolverCloth& ParticleClothState(const ClothSolver& solver) noexcept {
    return ClothSolverTestAccess::State(solver).cloths[0];
}

bool ParticleSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

bool ParticleSameQuat(const Quat& a, const Quat& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z) &&
           platform::BitCast<uint32>(a.w) == platform::BitCast<uint32>(b.w);
}

bool ParticleSameTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return ParticleSameQuat(a.rotation, b.rotation) &&
           ParticleSameVec(a.translation, b.translation) && ParticleSameVec(a.scale, b.scale);
}

// 11.3.3절 변환이다(시험이 따로 만든 사슬).
Transform3f ParticleExpectedTransform(const ClothCollisionShape& shape,
                                      const ClothSolverFrame& frame) noexcept {
    const Transform3f component = cloth_solver::ComponentToSolver(
        frame.componentToWorld, frame.solverOrigin, frame.solverScale);
    const Transform3f base(shape.baseRotation, shape.baseTranslation, Vec3(1.0f, 1.0f, 1.0f));
    if (shape.bone >= 0 && static_cast<usize>(shape.bone) < frame.boneTransforms.Size()) {
        return Transform3f::MultiplyDiscardShear(
            Transform3f::MultiplyDiscardShear(base,
                                              frame.boneTransforms[static_cast<usize>(shape.bone)]),
            component);
    }

    return Transform3f::MultiplyDiscardShear(base, component);
}

float ParticleAcos(float value) noexcept {
    const float clamped = value < -1.0f ? -1.0f : (value < 1.0f ? value : 1.0f);
    return static_cast<float>(deterministic::Acos(static_cast<double>(clamped)));
}

Vec3 ParticleAxis(const Quat& q) noexcept {
    const float squareSum = (q.x * q.x + q.y * q.y) + q.z * q.z;
    if (!(squareSum >= 1.0e-8f)) {
        return Vec3(1.0f, 0.0f, 0.0f);
    }

    const float inverseLength = 1.0f / math::Sqrt(squareSum);
    return Vec3(inverseLength * q.x, inverseLength * q.y, inverseLength * q.z);
}

struct ParticleExpected {
    Transform3f old;
    Transform3f lastSubframe;
    Vec3 x;
    Quat r;
    Vec3 v;
    Vec3 w;
    float time = 0.0f;
};

// 11.3.4–11.3.6절 모델이다: previous는 맞바꾼 뒤의 지난 변환(reset이면 쓰지 않는다), time은 Step
// 앞의 상태 time이다.
ParticleExpected ParticleModel(const Transform3f& current, const Transform3f& previous, bool reset,
                               const ClothSolverCloth& cloth, const Vec3& deltaLocation,
                               float time) noexcept {
    ParticleExpected out;
    out.old = reset ? current : previous;
    const Transform3f group(cloth.groupRotation, cloth.groupTranslation, Vec3(1.0f, 1.0f, 1.0f));
    out.old = Transform3f::MultiplyDiscardShear(out.old, group);
    out.old.translation = out.old.translation + (-deltaLocation);
    out.x = out.old.translation;
    out.r = out.old.rotation;
    const float substep = ParticleDelta / static_cast<float>(ParticleSubsteps);
    float evolution = time;
    for (int32 k = 0; k < ParticleSubsteps; ++k) {
        evolution += substep;
        const float alpha = (evolution - time) / ParticleDelta;
        out.lastSubframe = Transform3f(out.r, out.x, Vec3(1.0f, 1.0f, 1.0f));
        const Vec3 position = current.translation * alpha + out.old.translation * (1.0f - alpha);
        out.v = (position - out.x) / substep;
        out.x = position;
        const Quat rotation =
            cloth_solver::ClothCollisionSlerp(out.old.rotation, current.rotation, alpha);
        const Quat delta = rotation * out.r.Conjugate();
        out.w = (ParticleAxis(delta) * (2.0f * ParticleAcos(delta.w))) / substep;
        out.r = rotation;
    }

    out.time = evolution;
    return out;
}

bool ParticleMatches(const ClothCollisionParticles& particles, usize index,
                     const ParticleExpected& expected) noexcept {
    return ParticleSameTransform(particles.oldTransforms[index], expected.old) &&
           ParticleSameTransform(particles.lastSubframeTransforms[index], expected.lastSubframe) &&
           ParticleSameVec(particles.x[index], expected.x) &&
           ParticleSameQuat(particles.r[index], expected.r) &&
           ParticleSameVec(particles.v[index], expected.v) &&
           ParticleSameVec(particles.w[index], expected.w);
}

// 한 진행 뒤 형상마다 이번 변환·모델을 맞춘다. previous는 Step 앞의 이번 변환이다.
void ParticleCheckStep(const ClothSolver& solver, const ClothSolverFrame& frame,
                       const Transform3f (&previous)[ParticleShapeCount], bool reset,
                       const Vec3& deltaLocation, float time) noexcept {
    const ClothSolverCloth& cloth = ParticleClothState(solver);
    const ClothCollisionParticles& particles = cloth.collisionParticles;
    REQUIRE(particles.transforms.Size() == ParticleShapeCount);
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        const Transform3f current = ParticleExpectedTransform(cloth.collisionShapes[index], frame);
        CHECK(ParticleSameTransform(particles.transforms[index], current));
        const ParticleExpected expected =
            ParticleModel(current, previous[index], reset, cloth, deltaLocation, time);
        CHECK(ParticleMatches(particles, index, expected));
        CHECK(ClothSolverTestAccess::State(solver).time == expected.time);
    }
}

void ParticleCapture(const ClothSolver& solver, Transform3f (&out)[ParticleShapeCount]) noexcept {
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        out[index] = ParticleState(solver).transforms[index];
    }
}

// 천 하나를 더하고 LOD lod를 켠다.
bool ParticleStart(ClothSolver& solver, const ClothingData& data,
                   const ClothCollisionData& collision, const ClothSolverFrame& frame,
                   int32 lod) noexcept {
    return solver.AddCloth(data, frame, &collision).IsOk() && solver.SetActiveLod(0, lod).IsOk();
}

} // namespace

// 변환(11.3.3절)과 첫 진행(11.3.4절 reset): 본 −1과 범위 밖 본은 기준 × 컴포넌트 → solver,
// 상자는 (기준 × 본) × 컴포넌트 → solver다.
TEST(ClothCollisionParticles_FirstStep) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    const ClothSolverFrame frame = ParticleFrame(&ParticlePoseA);
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, frame, 0));
    const ClothCollisionParticles& particles = ParticleState(solver);
    REQUIRE(particles.transforms.Size() == ParticleShapeCount);
    CHECK(ParticleSameVec(particles.x[0], Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(ParticleSameQuat(particles.r[0], Quat::Identity()));

    REQUIRE(solver.Step(frame));
    Transform3f unused[ParticleShapeCount];
    ParticleCheckStep(solver, frame, unused, true, Vec3(0.0f, 0.0f, 0.0f), 0.0f);
    CHECK(ParticleSameTransform(particles.transforms[0], particles.transforms[1]));
    CHECK(!ParticleSameTransform(particles.transforms[0], particles.transforms[2]));
}

// 보간(11.3.6절): 두 번째 진행은 지난 변환(첫 진행의 이번 변환)에서 이번 변환으로 substep 셋에
// 걸쳐 옮긴다.
TEST(ClothCollisionParticles_Interpolate) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
    Transform3f previous[ParticleShapeCount];
    ParticleCapture(solver, previous);
    const float time = ClothSolverTestAccess::State(solver).time;
    CHECK(time > 0.0f);

    const ClothSolverFrame moved = ParticleFrame(&ParticlePoseB);
    REQUIRE(solver.Step(moved));
    ParticleCheckStep(solver, moved, previous, false, Vec3(0.0f, 0.0f, 0.0f), time);
    CHECK(!ParticleSameVec(ParticleState(solver).w[2], Vec3(0.0f, 0.0f, 0.0f)));
}

// float 누적 시간(11.3.6절 2): 마지막 substep의 α가 1이 아닌 진행을 찾아 그 진행도 모델과 같다.
TEST(ClothCollisionParticles_AccumulatedTime) {
    constexpr int32 maxSteps = 400;
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
    const float substep = ParticleDelta / static_cast<float>(ParticleSubsteps);
    bool found = false;
    for (int32 step = 0; step < maxSteps && !found; ++step) {
        const float time = ClothSolverTestAccess::State(solver).time;
        float evolution = time;
        for (int32 k = 0; k < ParticleSubsteps; ++k) {
            evolution += substep;
        }

        found = !((evolution - time) / ParticleDelta == 1.0f);
        Transform3f previous[ParticleShapeCount];
        ParticleCapture(solver, previous);
        const ClothSolverFrame frame =
            ParticleFrame(step % 2 == 0 ? &ParticlePoseB : &ParticlePoseA);
        REQUIRE(solver.Step(frame));
        if (found) {
            ParticleCheckStep(solver, frame, previous, false, Vec3(0.0f, 0.0f, 0.0f), time);
        }
    }

    CHECK(found);
}

// teleport(11.3.5절): 그룹 변환이 지난 변환에 걸린다. TeleportAndReset은 시작 pose다.
TEST(ClothCollisionParticles_TeleportReset) {
    const ClothTeleportMode modes[] = {ClothTeleportMode::Teleport,
                                       ClothTeleportMode::TeleportAndReset};
    for (const ClothTeleportMode mode : modes) {
        SystemAllocator allocator;
        ClothingData data(allocator);
        REQUIRE(ParticleCloth(data, allocator, 1));
        ClothCollisionData collision(allocator);
        REQUIRE(ParticleCollision(collision, 0));
        ClothSolver solver(allocator);
        REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
        REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
        Transform3f previous[ParticleShapeCount];
        ParticleCapture(solver, previous);
        const float time = ClothSolverTestAccess::State(solver).time;
        ClothSolverFrame frame = ParticleFrame(&ParticlePoseB);
        frame.componentToWorld.translation = Vec3d(45.0, -6.0, 7.0);
        frame.teleportMode = mode;
        REQUIRE(solver.Step(frame));
        const bool reset = mode == ClothTeleportMode::TeleportAndReset;
        ParticleCheckStep(solver, frame, previous, reset, Vec3(0.0f, 0.0f, 0.0f), time);
        if (!reset) {
            CHECK(!ParticleSameVec(ParticleClothState(solver).groupTranslation,
                                   Vec3(0.0f, 0.0f, 0.0f)));
        }
    }
}

// solver 원점 이동(11.3.5절 2): 지난 변환 이동에서 ΔL = float((L − L_old) / s)를 뺀다.
TEST(ClothCollisionParticles_OriginShift) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    const ClothSolverFrame first = ParticleFrame(&ParticlePoseA);
    REQUIRE(ParticleStart(solver, data, collision, first, 0));
    REQUIRE(solver.Step(first));
    Transform3f previous[ParticleShapeCount];
    ParticleCapture(solver, previous);
    const float time = ClothSolverTestAccess::State(solver).time;
    ClothSolverFrame shifted = ParticleFrame(&ParticlePoseA);
    shifted.solverOrigin = Vec3d(4.0, -2.0, 1.5);
    REQUIRE(solver.Step(shifted));
    const Vec3d delta = (shifted.solverOrigin - first.solverOrigin) / shifted.solverScale;
    const Vec3 deltaLocation(static_cast<float>(delta.x), static_cast<float>(delta.y),
                             static_cast<float>(delta.z));
    ParticleCheckStep(solver, shifted, previous, false, deltaLocation, time);
}

// LOD 전환(11.3.2절): 얹기에 성공한 전환은 충돌 시작 pose를 두지 않는다.
TEST(ClothCollisionParticles_LodSwitch) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 2));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
    Transform3f previous[ParticleShapeCount];
    ParticleCapture(solver, previous);
    const float time = ClothSolverTestAccess::State(solver).time;
    REQUIRE(solver.SetActiveLod(0, 1));
    const ClothSolverFrame moved = ParticleFrame(&ParticlePoseB);
    REQUIRE(solver.Step(moved));
    ParticleCheckStep(solver, moved, previous, false, Vec3(0.0f, 0.0f, 0.0f), time);
}

// 없음 LOD 천(11.3.2절): 충돌 상태를 건드리지 않는다.
TEST(ClothCollisionParticles_NoLod) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    const ClothSolverFrame frame = ParticleFrame(&ParticlePoseA);
    REQUIRE(solver.AddCloth(data, frame, &collision));
    REQUIRE(solver.Step(frame));
    const ClothCollisionParticles& particles = ParticleState(solver);
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        CHECK(ParticleSameTransform(particles.transforms[index], Transform3f::Identity()));
        CHECK(ParticleSameTransform(particles.oldTransforms[index], Transform3f::Identity()));
        CHECK(ParticleSameVec(particles.x[index], Vec3(0.0f, 0.0f, 0.0f)));
    }
}

// 검사(11.3.3절): 활성 천의 충돌 형상이 읽는 본 transform이 IsValid가 아니면 InvalidArgument이고
// 상태가 그대로다. 기준 본(0)은 유효하고 상자만 본 1을 읽는다.
TEST(ClothCollisionParticles_InvalidBone) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 1));
    const Transform3f valid[] = {ParticlePoseA, ParticlePoseB};
    ClothSolverFrame frame = ParticleFrame(valid);
    frame.boneTransforms = Span<const Transform3f>(valid, 2);
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, frame, 0));
    REQUIRE(solver.Step(frame));
    Transform3f before[ParticleShapeCount];
    ParticleCapture(solver, before);
    const Vec3 x = ParticleState(solver).x[2];

    // 길이 2인 쿼터니언과 NaN 이동 둘 다 거절한다.
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const Transform3f brokenBones[] = {
        Transform3f(Quat(0.0f, 0.0f, 0.0f, 2.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f)),
        Transform3f(Quat::Identity(), Vec3(nan, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    for (const Transform3f& brokenBone : brokenBones) {
        const Transform3f broken[] = {ParticlePoseA, brokenBone};
        frame.boneTransforms = Span<const Transform3f>(broken, 2);
        CHECK(solver.Step(frame).Error() == ErrorCode::InvalidArgument);
        for (usize index = 0; index < ParticleShapeCount; ++index) {
            CHECK(ParticleSameTransform(ParticleState(solver).transforms[index], before[index]));
        }

        CHECK(ParticleSameVec(ParticleState(solver).x[2], x));
    }
}

// 다시 켜기(11.3.2절): M → 없음(본을 옮기며 몇 Step) → M의 reset이 지난·이번·X·R·lastSubframe을
// 모두 이번 변환으로 덮는다. 없음 동안에도 시간은 전역으로 는다.
TEST(ClothCollisionParticles_Reenable) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
    REQUIRE(solver.SetActiveLod(0, ClothNoLod));
    float time = ClothSolverTestAccess::State(solver).time;
    for (int32 step = 0; step < 2; ++step) {
        REQUIRE(solver.Step(ParticleFrame(step == 0 ? &ParticlePoseB : &ParticlePoseA)));
        CHECK(ClothSolverTestAccess::State(solver).time > time);
        time = ClothSolverTestAccess::State(solver).time;
    }

    REQUIRE(solver.SetActiveLod(0, 0));
    const ClothSolverFrame moved = ParticleFrame(&ParticlePoseB);
    REQUIRE(solver.Step(moved));
    Transform3f unused[ParticleShapeCount];
    ParticleCheckStep(solver, moved, unused, true, Vec3(0.0f, 0.0f, 0.0f), time);
}

// delta 0 Step(11.3.2절): 맞바꾸기와 시뮬레이션 전 변환만 하고 substep이 없어 시간·속도·
// lastSubframe이 그대로다. LOD 전환과 첫 활성화(시작 pose) 둘 다 본다.
TEST(ClothCollisionParticles_ZeroDelta) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 2));
    ClothCollisionData collision(allocator);
    REQUIRE(ParticleCollision(collision, 0));

    // 첫 활성화를 delta 0으로: 시작 pose 뒤 지난 = 이번 × G, lastSubframe = 이번이다.
    ClothSolver first(allocator);
    ClothSolverFrame idle = ParticleFrame(&ParticlePoseA);
    idle.deltaTime = 0.0f;
    REQUIRE(ParticleStart(first, data, collision, idle, 0));
    REQUIRE(first.Step(idle));
    CHECK(ClothSolverTestAccess::State(first).time == 0.0f);
    CHECK(ClothSolverTestAccess::State(first).evolutionTime == 0.0f);
    {
        const ClothSolverCloth& cloth = ParticleClothState(first);
        const ClothCollisionParticles& particles = cloth.collisionParticles;
        const Transform3f group(cloth.groupRotation, cloth.groupTranslation,
                                Vec3(1.0f, 1.0f, 1.0f));
        for (usize index = 0; index < ParticleShapeCount; ++index) {
            const Transform3f current =
                ParticleExpectedTransform(cloth.collisionShapes[index], idle);
            const Transform3f old = Transform3f::MultiplyDiscardShear(current, group);
            CHECK(ParticleSameTransform(particles.transforms[index], current));
            CHECK(ParticleSameTransform(particles.oldTransforms[index], old));
            CHECK(ParticleSameTransform(particles.lastSubframeTransforms[index], current));
            CHECK(ParticleSameVec(particles.x[index], old.translation));
            CHECK(ParticleSameQuat(particles.r[index], old.rotation));
        }
    }

    // LOD 전환 delta 0 Step: 지난 = 맞바꾼 이번 × G이고 V·W·lastSubframe·시간은 그대로다.
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, collision, ParticleFrame(&ParticlePoseA), 0));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseA)));
    REQUIRE(solver.Step(ParticleFrame(&ParticlePoseB)));
    Transform3f previous[ParticleShapeCount];
    ParticleCapture(solver, previous);
    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    const float time = state.time;
    const float evolution = state.evolutionTime;
    Vec3 velocities[ParticleShapeCount];
    Vec3 spins[ParticleShapeCount];
    Transform3f subframes[ParticleShapeCount];
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        velocities[index] = ParticleState(solver).v[index];
        spins[index] = ParticleState(solver).w[index];
        subframes[index] = ParticleState(solver).lastSubframeTransforms[index];
    }

    REQUIRE(solver.SetActiveLod(0, 1));
    ClothSolverFrame paused = ParticleFrame(&ParticlePoseA);
    paused.deltaTime = 0.0f;
    REQUIRE(solver.Step(paused));
    CHECK(state.time == time);
    CHECK(state.evolutionTime == evolution);
    const ClothSolverCloth& cloth = ParticleClothState(solver);
    const ClothCollisionParticles& particles = cloth.collisionParticles;
    const Transform3f group(cloth.groupRotation, cloth.groupTranslation, Vec3(1.0f, 1.0f, 1.0f));
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        const Transform3f current = ParticleExpectedTransform(cloth.collisionShapes[index], paused);
        const Transform3f old = Transform3f::MultiplyDiscardShear(previous[index], group);
        CHECK(ParticleSameTransform(particles.transforms[index], current));
        CHECK(ParticleSameTransform(particles.oldTransforms[index], old));
        CHECK(ParticleSameVec(particles.x[index], old.translation));
        CHECK(ParticleSameQuat(particles.r[index], old.rotation));
        CHECK(ParticleSameVec(particles.v[index], velocities[index]));
        CHECK(ParticleSameVec(particles.w[index], spins[index]));
        CHECK(ParticleSameTransform(particles.lastSubframeTransforms[index], subframes[index]));
    }
}

// 천 둘(11.3.2절): 없음 천의 충돌 상태는 그대로이고, 없음 천만 읽는 본이 망가져도 Step은
// 성공한다. 시간은 활성 천과 무관하게 전역으로 는다.
TEST(ClothCollisionParticles_TwoCloths) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ParticleCloth(data, allocator, 1));
    ClothCollisionData active(allocator);
    REQUIRE(ParticleCollision(active, 0));
    ClothCollisionData idle(allocator);
    REQUIRE(ParticleCollision(idle, 1));
    const Transform3f valid[] = {ParticlePoseA, ParticlePoseB};
    ClothSolverFrame frame = ParticleFrame(valid);
    frame.boneTransforms = Span<const Transform3f>(valid, 2);
    ClothSolver solver(allocator);
    REQUIRE(ParticleStart(solver, data, active, frame, 0));
    REQUIRE(solver.AddCloth(data, frame, &idle));
    REQUIRE(solver.Step(frame));

    const float nan = platform::PlatformMath::QuietNaN<float>();
    const Transform3f broken[] = {
        ParticlePoseA,
        Transform3f(Quat::Identity(), Vec3(nan, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    frame.boneTransforms = Span<const Transform3f>(broken, 2);
    const float time = ClothSolverTestAccess::State(solver).time;
    REQUIRE(solver.Step(frame));
    CHECK(ClothSolverTestAccess::State(solver).time > time);
    const ClothCollisionParticles& particles =
        ClothSolverTestAccess::State(solver).cloths[1].collisionParticles;
    REQUIRE(particles.transforms.Size() == ParticleShapeCount);
    for (usize index = 0; index < ParticleShapeCount; ++index) {
        CHECK(ParticleSameTransform(particles.transforms[index], Transform3f::Identity()));
        CHECK(ParticleSameTransform(particles.oldTransforms[index], Transform3f::Identity()));
        CHECK(ParticleSameVec(particles.x[index], Vec3(0.0f, 0.0f, 0.0f)));
        CHECK(ParticleSameQuat(particles.r[index], Quat::Identity()));
    }
}

// UE float Slerp(11.3.7절): 끝값, 반대 반구, 선형·sin 갈래, 0 길이의 항등.
TEST(ClothCollisionParticles_Slerp) {
    const Quat a(0.0f, 0.0f, 0.6f, 0.8f);
    const Quat b(0.6f, 0.0f, 0.0f, 0.8f);
    const Quat start = cloth_solver::ClothCollisionSlerp(a, b, 0.0f);
    const Quat end = cloth_solver::ClothCollisionSlerp(a, b, 1.0f);
    CHECK(math::Abs(start.z - 0.6f) < 1.0e-6f);
    CHECK(math::Abs(start.w - 0.8f) < 1.0e-6f);
    CHECK(math::Abs(end.x - 0.6f) < 1.0e-6f);
    CHECK(math::Abs(end.w - 0.8f) < 1.0e-6f);

    // 반대 반구: q와 −q 사이는 q 그대로다(부호를 맞춘 뒤 선형 갈래).
    const Quat negated(-a.x, -a.y, -a.z, -a.w);
    const Quat same = cloth_solver::ClothCollisionSlerp(a, negated, 0.5f);
    CHECK(math::Abs(same.z - 0.6f) < 1.0e-6f);
    CHECK(math::Abs(same.w - 0.8f) < 1.0e-6f);

    // sin 갈래: 반각 θ = acos(0.64)의 절반이면 결과 w = cos(θ/2) 방향이다.
    const Quat middle = cloth_solver::ClothCollisionSlerp(a, b, 0.5f);
    CHECK(math::Abs(middle.x - middle.z) < 1.0e-6f);
    const float length = math::Sqrt((middle.x * middle.x + middle.y * middle.y) +
                                    (middle.z * middle.z + middle.w * middle.w));
    CHECK(math::Abs(length - 1.0f) < 1.0e-6f);

    // 0 길이 결과는 항등이다.
    const Quat zero(0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(ParticleSameQuat(cloth_solver::ClothCollisionSlerp(zero, zero, 0.5f), Quat::Identity()));
}

// UE Slerp 문턱(11.3.7절 — 0.9999f, `<` 비교): cos 0.9997은 Core 문턱(0.9995) 위지만 UE에선 sin
// 갈래이고, cos = 0.9999f 정확히는 선형 갈래다. 기대값은 시험 안에서 식을 따로 계산한다.
TEST(ClothCollisionParticles_SlerpThreshold) {
    constexpr float alpha = 0.3f;
    const Quat from = Quat::Identity();
    const Quat sinTo(0.0244f, 0.0f, 0.0f, 0.9997f);
    const Quat linearTo(0.01414f, 0.0f, 0.0f, 0.9999f);
    const Quat sinResult = cloth_solver::ClothCollisionSlerp(from, sinTo, alpha);
    const Quat linearResult = cloth_solver::ClothCollisionSlerp(from, linearTo, alpha);

    // 내적은 0 성분 셋 뒤 w·w라 cos 그대로다.
    const float omega = static_cast<float>(deterministic::Acos(static_cast<double>(sinTo.w)));
    const float inverseSine =
        1.0f / static_cast<float>(deterministic::Sin(static_cast<double>(omega)));
    const float sinFrom =
        static_cast<float>(deterministic::Sin(static_cast<double>((1.0f - alpha) * omega))) *
        inverseSine;
    const float sinScale =
        static_cast<float>(deterministic::Sin(static_cast<double>(alpha * omega))) * inverseSine;
    const auto normalize = [](const Quat& q) noexcept {
        const float squareSum = (q.x * q.x + q.y * q.y) + (q.z * q.z + q.w * q.w);
        const float inverseLength = 1.0f / math::Sqrt(squareSum);
        return Quat(q.x * inverseLength, q.y * inverseLength, q.z * inverseLength,
                    q.w * inverseLength);
    };
    const auto blend = [](const Quat& a, const Quat& b, float scaleA, float scaleB) noexcept {
        return Quat(scaleA * a.x + scaleB * b.x, scaleA * a.y + scaleB * b.y,
                    scaleA * a.z + scaleB * b.z, scaleA * a.w + scaleB * b.w);
    };
    const Quat expectedSin = normalize(blend(from, sinTo, sinFrom, sinScale));
    const Quat linearForSin = normalize(blend(from, sinTo, 1.0f - alpha, alpha));
    CHECK(ParticleSameQuat(sinResult, expectedSin));
    CHECK(!ParticleSameQuat(sinResult, linearForSin));

    const Quat expectedLinear = normalize(blend(from, linearTo, 1.0f - alpha, alpha));
    CHECK(ParticleSameQuat(linearResult, expectedLinear));
}

} // namespace cloth_collision_particle_tests_file
