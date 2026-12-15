#include <Platform/Memory.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX4c 시험이다(Docs/Design/ClothSimulation 10.4.4절): 가상 각속도 모델·배율, 회전 중심,
// 원심력 golden(x − c float 빼기), 켜짐 문턱, 바깥으로 밀림(압력 경로 포함), reset·teleport, 고정
// 입자, 결정성.
using namespace rocks;
namespace cloth_fictitious_tests_file {

namespace {

constexpr float FictitiousTestDelta = 1.0f / 60.0f;
constexpr float FictitiousTestExactDelta = 0.015625f;
const Vec3 FictitiousTestTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                       Vec3(1.0f, 12.0f, 3.0f)};
const uint32 FictitiousTestTriangleIndices[] = {0, 1, 2};
// 동적 입자의 MaxDistance 값이다(map이 없으면 모두 고정 입자다).
const float FictitiousTestFree[] = {10000.0f, 10000.0f, 10000.0f};
// 입자 0만 고정(MaxDistance 0)이고 나머지는 동적이다.
const float FictitiousTestMixed[] = {0.0f, 10000.0f, 10000.0f};
const Mat4 FictitiousTestBones[] = {Mat4::Identity()};

// maxDistances가 nullptr이면 MaxDistance map이 없어 모두 고정 입자다.
bool FictitiousTestAddLod(ClothingData& data, Allocator& allocator,
                          const float* maxDistances) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(FictitiousTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(FictitiousTestTriangleIndices, 3))) {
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

    if (maxDistances == nullptr) {
        return true;
    }

    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = ClothWeightTarget::MaxDistance;
    return static_cast<bool>(weights.Value()->values.TryAppend(Span<const float>(maxDistances, 3)));
}

// 천 본 0 하나에 묶인 삼각형 LOD 하나를 가진 천이다(MaxDistance 값은 maxDistances).
bool FictitiousTestCloth(ClothingData& data, Allocator& allocator, ClothFictitiousForces model,
                         const float* maxDistances) noexcept {
    data.config.fictitiousForcesModel = model;
    return data.usedBoneIndices.TryPushBack(0) &&
           FictitiousTestAddLod(data, allocator, maxDistances);
}

// 중력 0, smoothing 끔이다.
ClothSolverFrame FictitiousTestFrame() noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = FictitiousTestDelta;
    frame.boneMatrices = Span<const Mat4>(FictitiousTestBones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

Quatd FictitiousTestTurn(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), degrees * math::Pi<double> / 180.0);
}

// 천 하나를 더하고 시작한 뒤, 컴포넌트를 z축으로 매 Step 30°씩 steps번 돌린다. 마지막 Step의
// teleport 모드는 lastMode다. 결과 위치를 out에 담는다.
bool FictitiousTestSpin(Allocator& allocator, const ClothingData& data, int32 steps,
                        ClothTeleportMode lastMode, Vec3 (&out)[3]) noexcept {
    ClothSolver solver(allocator);
    ClothSolverFrame frame = FictitiousTestFrame();
    if (!solver.AddCloth(data, frame) || !solver.SetActiveLod(0, 0) || !solver.Step(frame)) {
        return false;
    }

    for (int32 step = 1; step <= steps; ++step) {
        frame.componentToWorld.rotation = FictitiousTestTurn(30.0 * step);
        frame.teleportMode = step == steps ? lastMode : ClothTeleportMode::None;
        if (!solver.Step(frame)) {
            return false;
        }
    }

    const Span<const Vec3> positions = solver.Positions(0);
    for (usize i = 0; i < 3; ++i) {
        out[i] = positions[i];
    }

    return true;
}

bool FictitiousTestSame(const Vec3 (&a)[3], const Vec3 (&b)[3]) noexcept {
    for (usize i = 0; i < 3; ++i) {
        if (!(a[i] == b[i])) {
            return false;
        }
    }

    return true;
}

float FictitiousTestRadius(const Vec3& position) noexcept {
    return math::Sqrt(position.x * position.x + position.y * position.y);
}

// z축 90° 변화(dt 1/64, 각 비율 0.75)의 가상 각속도를 계산한다.
ClothSolverCloth FictitiousTestOmega(Allocator& allocator, ClothFictitiousForces model,
                                     float scale) noexcept {
    ClothSolverState state(allocator);
    state.deltaTime = FictitiousTestExactDelta;
    ClothSolverCloth cloth(allocator);
    cloth.referenceSpace =
        Transform3d(FictitiousTestTurn(90.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::ClothReferenceMotion motion;
    motion.linearScale = Vec3(0.75f, 0.75f, 0.75f);
    motion.angularScale = 0.75f;
    motion.fictitiousModel = model;
    motion.fictitiousAngularScale = scale;
    cloth_solver::SetReferenceVelocityScale(state, cloth, Transform3d::Identity(), motion);
    return cloth;
}

} // namespace

// 모델(10.4.1절): 남는·적용·전체 회전의 0.25·0.75·1 몫이고 None은 0이다. 회전 변위는 새 기준
// 회전으로 돌리지만 z축 벡터라 그대로다.
TEST(ClothFictitious_Models) {
    SystemAllocator allocator;
    const ClothFictitiousForces models[] = {
        ClothFictitiousForces::None, ClothFictitiousForces::Legacy,
        ClothFictitiousForces::AppliedScale, ClothFictitiousForces::FullScale};
    const double shares[] = {0.0, 0.25, 0.75, 1.0};
    const double full = (math::Pi<double> / 2.0) / static_cast<double>(FictitiousTestExactDelta);
    for (usize index = 0; index < 4; ++index) {
        const ClothSolverCloth cloth = FictitiousTestOmega(allocator, models[index], 1.0f);
        const Vec3& omega = cloth.fictitiousAngularVelocity;
        CHECK(math::Abs(omega.x) < 1.0e-5f);
        CHECK(math::Abs(omega.y) < 1.0e-5f);
        CHECK(math::Abs(static_cast<double>(omega.z) - shares[index] * full) < 1.0e-3);
    }

    // dt 0이면 0이다.
    ClothSolverState state(allocator);
    state.deltaTime = 0.0f;
    ClothSolverCloth paused(allocator);
    paused.referenceSpace =
        Transform3d(FictitiousTestTurn(90.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::ClothReferenceMotion motion;
    motion.fictitiousModel = ClothFictitiousForces::FullScale;
    cloth_solver::SetReferenceVelocityScale(state, paused, Transform3d::Identity(), motion);
    CHECK(paused.fictitiousAngularVelocity == Vec3(0.0f, 0.0f, 0.0f));
}

// 배율(10.4.1절): min(2, f)라 3은 2와 같은 bit이고 0은 힘이 없다.
TEST(ClothFictitious_Scale) {
    SystemAllocator allocator;
    const ClothSolverCloth two =
        FictitiousTestOmega(allocator, ClothFictitiousForces::FullScale, 2.0f);
    const ClothSolverCloth three =
        FictitiousTestOmega(allocator, ClothFictitiousForces::FullScale, 3.0f);
    const ClothSolverCloth zero =
        FictitiousTestOmega(allocator, ClothFictitiousForces::FullScale, 0.0f);
    CHECK(platform::BitCast<uint32>(two.fictitiousAngularVelocity.z) ==
          platform::BitCast<uint32>(three.fictitiousAngularVelocity.z));
    CHECK(zero.fictitiousAngularVelocity == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(!cloth_solver::MakeClothFictitiousForce(zero).enabled);
    CHECK(cloth_solver::MakeClothFictitiousForce(two).enabled);
}

// 회전 중심(10.4.1절): c = (1 / s) × (R.t − L)다. L = (5, 0, 0), s = 2, R.t = (9, 4, 0)이면 (2, 2,
// 0)이다.
TEST(ClothFictitious_ReferenceLocation) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    state.deltaTime = FictitiousTestExactDelta;
    state.solverOrigin = Vec3d(5.0, 0.0, 0.0);
    // 지난 원점과 다르게 두어 이번 Update의 원점 L을 쓰는지 본다.
    state.oldSolverOrigin = Vec3d(1.0, 0.0, 0.0);
    state.solverScale = 2.0;
    ClothSolverCloth cloth(allocator);
    cloth.referenceSpace =
        Transform3d(Quatd::Identity(), Vec3d(9.0, 4.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::ClothReferenceMotion motion;
    motion.fictitiousModel = ClothFictitiousForces::FullScale;
    cloth_solver::SetReferenceVelocityScale(state, cloth, cloth.referenceSpace, motion);
    CHECK(cloth.referenceLocation == Vec3(2.0f, 2.0f, 0.0f));
}

// golden(10.4.2절): 따로 계산한 bit 값이다. x − c는 float 빼기다(double 빼기면 y·z가 1 ulp 갈린다).
TEST(ClothFictitious_Golden) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    REQUIRE(state.x.TryResize(1));
    REQUIRE(state.m.TryResize(1));
    REQUIRE(state.invM.TryResize(1));
    state.x[0] = Vec3(1000.3f, -3.7f, 2.2f);
    state.m[0] = 0.7f;
    state.invM[0] = 1.4285715f;
    ClothSolverCloth cloth(allocator);
    cloth.fictitiousAngularVelocity = Vec3(0.3f, -1.2f, 2.5f);
    cloth.referenceLocation = Vec3(0.3f, 1.1f, -0.6f);
    const cloth_solver::ClothFictitiousForce force = cloth_solver::MakeClothFictitiousForce(cloth);
    REQUIRE(force.enabled);
    const Vec3 acceleration =
        cloth_solver::ClothBaseAcceleration(state, 0, Vec3(0.0f, 0.0f, -980.0f), force);
    CHECK(platform::BitCast<uint32>(acceleration.x) == 0x45F03160u);
    CHECK(platform::BitCast<uint32>(acceleration.y) == 0x43A8FBE9u);
    CHECK(platform::BitCast<uint32>(acceleration.z) == 0xC4D983B7u);
}

// 문턱(10.4.2절): 성분 셋 모두 |ω| ≤ (double)1e-4f면 꺼짐이고 가속도는 중력 + 0이다(−0 성분은
// +0이 된다). 하나라도 넘거나 NaN이면 켜짐이다.
TEST(ClothFictitious_Threshold) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    REQUIRE(state.x.TryResize(1));
    REQUIRE(state.m.TryResize(1));
    REQUIRE(state.invM.TryResize(1));
    state.x[0] = Vec3(50.0f, 0.0f, 0.0f);
    state.m[0] = 1.0f;
    state.invM[0] = 1.0f;
    ClothSolverCloth cloth(allocator);
    cloth.fictitiousAngularVelocity = Vec3(1.0e-4f, -1.0e-4f, 1.0e-4f);
    const cloth_solver::ClothFictitiousForce off = cloth_solver::MakeClothFictitiousForce(cloth);
    CHECK(!off.enabled);
    const Vec3 gravity(-0.0f, 0.0f, -980.0f);
    const Vec3 still = cloth_solver::ClothBaseAcceleration(state, 0, gravity, off);
    CHECK(platform::BitCast<uint32>(still.x) == 0u);
    CHECK(still.z == -980.0f);

    cloth.fictitiousAngularVelocity = Vec3(0.0f, 0.0f, 1.0001e-4f);
    CHECK(cloth_solver::MakeClothFictitiousForce(cloth).enabled);
    cloth.fictitiousAngularVelocity = Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f);
    CHECK(cloth_solver::MakeClothFictitiousForce(cloth).enabled);
}

// 바깥으로 밀림(10.4.2절): 컴포넌트가 z축(회전 중심 = 원점)으로 돌면 FullScale 천의 입자가 None보다
// 축에서 멀다. 압력이 켜진 천(압력 경로 가속도)도 같다.
TEST(ClothFictitious_PushesOutward) {
    SystemAllocator allocator;
    const float pressures[] = {0.0f, 1.0f};
    for (const float pressure : pressures) {
        ClothingData full(allocator);
        REQUIRE(FictitiousTestCloth(full, allocator, ClothFictitiousForces::FullScale,
                                    FictitiousTestFree));
        full.config.pressure = ClothWeightedValue{pressure, pressure};
        ClothingData none(allocator);
        REQUIRE(
            FictitiousTestCloth(none, allocator, ClothFictitiousForces::None, FictitiousTestFree));
        none.config.pressure = ClothWeightedValue{pressure, pressure};
        Vec3 pushed[3];
        Vec3 plain[3];
        REQUIRE(FictitiousTestSpin(allocator, full, 3, ClothTeleportMode::None, pushed));
        REQUIRE(FictitiousTestSpin(allocator, none, 3, ClothTeleportMode::None, plain));
        for (usize i = 0; i < 3; ++i) {
            CHECK(FictitiousTestRadius(pushed[i]) > FictitiousTestRadius(plain[i]) + 1.0e-4f);
        }
    }
}

// reset·teleport(10.4.1절): 그 Step의 모델은 None이라 teleport로 끝난 진행은 None 천과 같은 bit다
// (앞 진행의 원심력을 빼려고 teleport 한 번만 돌린다).
TEST(ClothFictitious_TeleportHasNoForce) {
    SystemAllocator allocator;
    ClothingData full(allocator);
    REQUIRE(
        FictitiousTestCloth(full, allocator, ClothFictitiousForces::FullScale, FictitiousTestFree));
    ClothingData none(allocator);
    REQUIRE(FictitiousTestCloth(none, allocator, ClothFictitiousForces::None, FictitiousTestFree));
    Vec3 a[3];
    Vec3 b[3];
    REQUIRE(FictitiousTestSpin(allocator, full, 1, ClothTeleportMode::Teleport, a));
    REQUIRE(FictitiousTestSpin(allocator, none, 1, ClothTeleportMode::Teleport, b));
    CHECK(FictitiousTestSame(a, b));
    // reset 갈래는 지난 기준 = 지금 기준이라 D = 0이어서 모델과 무관하게 같으므로 따로 보지 않는다.
}

// 고정 입자(9.7.4절): 동적·고정이 섞이고 압력이 켜진 천에서 고정 입자 0은 원심력을 받지 않아
// 모델과 무관하게 같은 bit이고 skin(90° 돈 꼭짓점)을 따른다. 동적 입자는 갈린다.
TEST(ClothFictitious_KinematicUnchanged) {
    SystemAllocator allocator;
    ClothingData full(allocator);
    REQUIRE(FictitiousTestCloth(full, allocator, ClothFictitiousForces::FullScale,
                                FictitiousTestMixed));
    full.config.pressure = ClothWeightedValue{1.0f, 1.0f};
    ClothingData none(allocator);
    REQUIRE(FictitiousTestCloth(none, allocator, ClothFictitiousForces::None, FictitiousTestMixed));
    none.config.pressure = ClothWeightedValue{1.0f, 1.0f};
    Vec3 a[3];
    Vec3 b[3];
    REQUIRE(FictitiousTestSpin(allocator, full, 3, ClothTeleportMode::None, a));
    REQUIRE(FictitiousTestSpin(allocator, none, 3, ClothTeleportMode::None, b));
    CHECK(a[0] == b[0]);
    CHECK(math::Abs(a[0].x - (-2.0f)) < 1.0e-4f);
    CHECK(math::Abs(a[0].y - 1.0f) < 1.0e-4f);
    CHECK(math::Abs(a[0].z - 3.0f) < 1.0e-4f);
    CHECK(!(a[1] == b[1]));
    CHECK(!(a[2] == b[2]));
}

// 배율 0과 None(10.4.4절): 둘 다 외력이 없어 같은 bit다(CX4b 결과와 같다).
TEST(ClothFictitious_NoneMatchesZeroScale) {
    SystemAllocator allocator;
    ClothingData zero(allocator);
    REQUIRE(
        FictitiousTestCloth(zero, allocator, ClothFictitiousForces::FullScale, FictitiousTestFree));
    zero.config.fictitiousAngularScale = 0.0f;
    ClothingData none(allocator);
    REQUIRE(FictitiousTestCloth(none, allocator, ClothFictitiousForces::None, FictitiousTestFree));
    Vec3 a[3];
    Vec3 b[3];
    REQUIRE(FictitiousTestSpin(allocator, zero, 3, ClothTeleportMode::None, a));
    REQUIRE(FictitiousTestSpin(allocator, none, 3, ClothTeleportMode::None, b));
    CHECK(FictitiousTestSame(a, b));
}

// 가상 각속도 golden(10.4.1절): z축 180°(dt = float(1/60))의 FullScale ω = float3(D) / dt다.
// float3(D / dt)면 0x433C7EDC로 갈린다.
TEST(ClothFictitious_AngularVelocityGolden) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    state.deltaTime = static_cast<float>(1.0 / 60.0);
    ClothSolverCloth cloth(allocator);
    cloth.referenceSpace =
        Transform3d(Quatd(0.0, 0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::ClothReferenceMotion motion;
    motion.angularScale = 1.0f;
    motion.fictitiousModel = ClothFictitiousForces::FullScale;
    cloth_solver::SetReferenceVelocityScale(state, cloth, Transform3d::Identity(), motion);
    CHECK(cloth.fictitiousAngularVelocity.x == 0.0f);
    CHECK(cloth.fictitiousAngularVelocity.y == 0.0f);
    CHECK(platform::BitCast<uint32>(cloth.fictitiousAngularVelocity.z) == 0x433C7EDDu);
}

// 회전 변위의 방향(10.4.1절): 지난 기준이 x축 90°이고 그 위에서 국소 z축 90° 돌면 전체 회전 F는
// 지난 기준 공간의 z축이고, ω는 그것을 기준 회전으로 돌린 월드 방향(−y)이다(돌리지 않으면 z).
TEST(ClothFictitious_DisplacementDirection) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    state.deltaTime = FictitiousTestExactDelta;
    const Quatd old = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> / 2.0);
    ClothSolverCloth cloth(allocator);
    cloth.referenceSpace =
        Transform3d(old * FictitiousTestTurn(90.0), Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::ClothReferenceMotion motion;
    motion.angularScale = 1.0f;
    motion.fictitiousModel = ClothFictitiousForces::FullScale;
    cloth_solver::SetReferenceVelocityScale(
        state, cloth, Transform3d(old, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)), motion);
    const Vec3d expected = old.RotateVector(Vec3d(0.0, 0.0, math::Pi<double> / 2.0)) /
                           static_cast<double>(FictitiousTestExactDelta);
    const Vec3& omega = cloth.fictitiousAngularVelocity;
    CHECK(math::Abs(static_cast<double>(omega.x) - expected.x) < 1.0e-3);
    CHECK(math::Abs(static_cast<double>(omega.y) - expected.y) < 1.0e-3);
    CHECK(math::Abs(static_cast<double>(omega.z) - expected.z) < 1.0e-3);
    CHECK(math::Abs(omega.y) > 50.0f);
}

// 결정성: 같은 입력 두 번이 같은 bit다.
TEST(ClothFictitious_Deterministic) {
    SystemAllocator allocator;
    ClothingData full(allocator);
    REQUIRE(
        FictitiousTestCloth(full, allocator, ClothFictitiousForces::FullScale, FictitiousTestFree));
    Vec3 a[3];
    Vec3 b[3];
    REQUIRE(FictitiousTestSpin(allocator, full, 4, ClothTeleportMode::None, a));
    REQUIRE(FictitiousTestSpin(allocator, full, 4, ClothTeleportMode::None, b));
    CHECK(FictitiousTestSame(a, b));
}

} // namespace cloth_fictitious_tests_file
