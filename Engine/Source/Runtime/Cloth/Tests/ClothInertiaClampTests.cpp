#include <Platform/Memory.h>
#include <Base/NumericLimits.h>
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

// 천 solver CX4b 시험이다(Docs/Design/ClothSimulation 10.3.4절): 기준 공간 선속도·선가속도·각속도·
// 각가속도 자르기, 보관 값의 공간 변환, 전역 상한, reset·teleport 뒤 0 출발, delta 0 Step의 보관
// 유지, 따로 계산한 bit 값, 전역 상한 검사.
using namespace rocks;
namespace cloth_inertia_clamp_tests_file {

namespace {

// float로 정확한 진행 시간이라 손 계산 값이 정확하다.
constexpr float ClampTestDelta = 0.015625f;
constexpr double ClampTestTolerance = 1.0e-9;
const Vec3 ClampTestTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                  Vec3(1.0f, 12.0f, 3.0f)};
const uint32 ClampTestTriangleIndices[] = {0, 1, 2};
// 동적 입자의 MaxDistance 값이다(map이 없으면 모두 고정 입자다).
const float ClampTestFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 ClampTestBones[] = {Mat4::Identity()};

bool ClampTestAddLod(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(ClampTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(ClampTestTriangleIndices, 3))) {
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
    return static_cast<bool>(
        weights.Value()->values.TryAppend(Span<const float>(ClampTestFree, 3)));
}

// 천 본 0 하나에 묶인 삼각형 LOD를 lodCount개 가진 천이다(설정은 기본 — 기준 본 공간, 비율 0.75).
bool ClampTestCloth(ClothingData& data, Allocator& allocator, uint32 lodCount) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (!ClampTestAddLod(data, allocator)) {
            return false;
        }
    }

    return true;
}

// 중력 0, smoothing 끔, 진행 시간 1/64다.
ClothSolverFrame ClampTestFrame() noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = ClampTestDelta;
    frame.boneMatrices = Span<const Mat4>(ClampTestBones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

// 천 clothIndex의 위치가 시작 pose + (shiftX, 0, 0)과 bit까지 같은가다.
bool ClampTestShiftedX(const ClothSolver& solver, uint32 clothIndex, float shiftX) noexcept {
    const Span<const Vec3> positions = solver.Positions(clothIndex);
    if (positions.Size() != 3) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        if (!(positions[i] == ClampTestTriangle[i] + Vec3(shiftX, 0.0f, 0.0f))) {
            return false;
        }
    }

    return true;
}

bool ClampTestNear(const Vec3d& actual, const Vec3d& expected) noexcept {
    return math::Abs(actual.x - expected.x) <= ClampTestTolerance &&
           math::Abs(actual.y - expected.y) <= ClampTestTolerance &&
           math::Abs(actual.z - expected.z) <= ClampTestTolerance;
}

bool ClampTestExact(const Vec3d& actual, const Vec3d& expected) noexcept {
    return actual.x == expected.x && actual.y == expected.y && actual.z == expected.z;
}

Transform3d ClampTestPlace(const Quatd& rotation, const Vec3d& translation) noexcept {
    return Transform3d(rotation, translation, Vec3d(1.0, 1.0, 1.0));
}

// 월드 공간, 선·각 비율 1(적용 몫 = 기준 공간 변화 전체)인 motion이다.
cloth_solver::ClothReferenceMotion ClampTestFullMotion() noexcept {
    cloth_solver::ClothReferenceMotion motion;
    motion.space = ClothSimulationSpace::WorldSpace;
    motion.linearScale = Vec3(1.0f, 1.0f, 1.0f);
    motion.angularScale = 1.0f;
    return motion;
}

// cloth를 oldReference → reference로 한 번 계산한다.
void ClampTestApply(const ClothSolverState& state, ClothSolverCloth& cloth,
                    const Transform3d& oldReference, const Transform3d& reference,
                    const cloth_solver::ClothReferenceMotion& motion) noexcept {
    cloth.referenceSpace = reference;
    cloth_solver::SetReferenceVelocityScale(state, cloth, oldReference, motion);
}

Quatd ClampTestTurn(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, degrees * math::Pi<double> / 180.0);
}

uint64 ClampTestBits(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

} // namespace

// 선속도(10.3.2절 3): 성분마다 maxV × s로 자르고(음수 성분은 −k), FLT_MAX 성분과 음수 상한은 자르지
// 않는다. 남는 몫 (D − V × dt) / s가 그룹 이동이다. D = (60, 30, −90), dt = 1/64면
// V = (3840, 1920, −5760)이다.
TEST(ClothInertiaClamp_LinearVelocity) {
    SystemAllocator allocator;
    const double scales[] = {1.0, 2.0};
    // x 한계 1000 × s, 남는 몫 (60 − 1000 × s / 64) / s다.
    const double expectedX[] = {1000.0, 2000.0};
    const float expectedGroupX[] = {44.375f, 14.375f};
    // z는 (−90 + 1000 × s / 64) / s다.
    const float expectedGroupZ[] = {-74.375f, -29.375f};
    for (usize index = 0; index < 2; ++index) {
        ClothSolverState state(allocator);
        state.deltaTime = ClampTestDelta;
        state.solverScale = scales[index];
        ClothSolverCloth cloth(allocator);
        cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
        motion.maxLinearVelocity = Vec3(1000.0f, NumericLimits<float>::Max(), 1000.0f);
        ClampTestApply(state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                       ClampTestPlace(Quatd::Identity(), Vec3d(60.0, 30.0, -90.0)), motion);
        CHECK(ClampTestExact(cloth.appliedLinearVelocity,
                             Vec3d(expectedX[index], 1920.0, -expectedX[index])));
        CHECK(cloth.groupTranslation.x == expectedGroupX[index]);
        CHECK(cloth.groupTranslation.y == 0.0f);
        CHECK(cloth.groupTranslation.z == expectedGroupZ[index]);
    }

    // 음수 상한은 자르지 않는다.
    ClothSolverState state(allocator);
    state.deltaTime = ClampTestDelta;
    ClothSolverCloth cloth(allocator);
    cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
    motion.maxLinearVelocity = Vec3(-1.0f, -1.0f, -1.0f);
    ClampTestApply(state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(Quatd::Identity(), Vec3d(60.0, 30.0, -90.0)), motion);
    CHECK(ClampTestExact(cloth.appliedLinearVelocity, Vec3d(3840.0, 1920.0, -5760.0)));
}

// 보관(10.2.4절 7, 10.3.2절 4): 자르기가 없으면 V = A_T / dt를 월드로 돌려 보관하고 A_T = V × dt로
// 되돌린다. 선 비율 1이면 세 공간 모두 보관 값이 월드 D × 64이고 남는 이동은 거의 0이다.
TEST(ClothInertiaClamp_StoredSpaces) {
    SystemAllocator allocator;
    const ClothSimulationSpace spaces[] = {ClothSimulationSpace::WorldSpace,
                                           ClothSimulationSpace::ComponentSpace,
                                           ClothSimulationSpace::ReferenceBoneSpace};
    const Quatd quarterY = ClampTestTurn(Vec3d(0.0, 1.0, 0.0), 90.0);
    const Vec3d move(0.5, 0.25, -0.75);
    for (usize index = 0; index < 3; ++index) {
        ClothSolverState state(allocator);
        state.deltaTime = ClampTestDelta;
        state.componentRotation = ClampTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
        ClothSolverCloth cloth(allocator);
        cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
        motion.space = spaces[index];
        motion.angularScale = 0.0f;
        ClampTestApply(state, cloth, ClampTestPlace(quarterY, Vec3d(0.0, 0.0, 0.0)),
                       ClampTestPlace(quarterY, move), motion);
        CHECK(ClampTestNear(cloth.appliedLinearVelocity, move * 64.0));
        CHECK(math::Abs(cloth.groupTranslation.x) < 1.0e-6f);
        CHECK(math::Abs(cloth.groupTranslation.y) < 1.0e-6f);
        CHECK(math::Abs(cloth.groupTranslation.z) < 1.0e-6f);
    }
}

// 선가속도의 지난 속도(10.3.2절 2): 보관 값(월드 (100, 0, 0))을 공간으로 돌린 V′_old에서 한계
// 50만큼만 간다. 기준 공간이 움직이지 않아 V = 0이라 세 공간 모두 보관 값이 월드 (50, 0, 0)이다
// (공간 변환을 빼면 컴포넌트·기준 본 공간은 다른 값이 된다).
TEST(ClothInertiaClamp_LinearAccelerationSpaces) {
    SystemAllocator allocator;
    const ClothSimulationSpace spaces[] = {ClothSimulationSpace::WorldSpace,
                                           ClothSimulationSpace::ComponentSpace,
                                           ClothSimulationSpace::ReferenceBoneSpace};
    const Quatd quarterY = ClampTestTurn(Vec3d(0.0, 1.0, 0.0), 90.0);
    for (usize index = 0; index < 3; ++index) {
        ClothSolverState state(allocator);
        state.deltaTime = ClampTestDelta;
        state.componentRotation = ClampTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
        ClothSolverCloth cloth(allocator);
        cloth.appliedLinearVelocity = Vec3d(100.0, 0.0, 0.0);
        cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
        motion.space = spaces[index];
        // 한계 = float(3200 × 1/64) × 1 = 50이다.
        motion.maxLinearAcceleration = Vec3(3200.0f, 3200.0f, 3200.0f);
        const Quatd rotation = spaces[index] == ClothSimulationSpace::ReferenceBoneSpace
                                   ? quarterY
                                   : Quatd::Identity();
        const Transform3d place = ClampTestPlace(rotation, Vec3d(0.0, 0.0, 0.0));
        ClampTestApply(state, cloth, place, place, motion);
        CHECK(ClampTestNear(cloth.appliedLinearVelocity, Vec3d(50.0, 0.0, 0.0)));
    }
}

// 각속도(10.3.2절 7): z축 90° 변화의 ω = (π / 2) × 64가 |ω| = 16으로 잘리고 남는 회전이
// π / 2 − 16 / 64다. 음수 상한은 자르지 않는다.
TEST(ClothInertiaClamp_AngularVelocity) {
    SystemAllocator allocator;
    const double rawSpeed = (math::Pi<double> / 2.0) / static_cast<double>(ClampTestDelta);
    const float maxima[] = {16.0f, -1.0f};
    const double expectedSpeed[] = {16.0, rawSpeed};
    for (usize index = 0; index < 2; ++index) {
        ClothSolverState state(allocator);
        state.deltaTime = ClampTestDelta;
        ClothSolverCloth cloth(allocator);
        cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
        motion.maxAngularVelocity = maxima[index];
        ClampTestApply(
            state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
            ClampTestPlace(ClampTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0), Vec3d(0.0, 0.0, 0.0)),
            motion);
        CHECK(ClampTestNear(cloth.appliedAngularVelocity, Vec3d(0.0, 0.0, expectedSpeed[index])));
    }

    ClothSolverState state(allocator);
    state.deltaTime = ClampTestDelta;
    ClothSolverCloth cloth(allocator);
    cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
    motion.maxAngularVelocity = 16.0f;
    ClampTestApply(state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(ClampTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0), Vec3d(0.0, 0.0, 0.0)),
                   motion);
    const double half = 0.5 * (math::Pi<double> / 2.0 - 16.0 * ClampTestDelta);
    CHECK(math::Abs(cloth.groupRotation.z - static_cast<float>(math::Sin(half))) < 1.0e-6f);
    CHECK(math::Abs(cloth.groupRotation.w - static_cast<float>(math::Cos(half))) < 1.0e-6f);
}

// 각가속도(10.3.2절 6): 보관 ω_old = (10, 0, 0)에서 차이 D 방향으로 t = float(640 × 1/64) =
// 10만큼만 간다. 보관 각속도는 공간 변환이 없다.
TEST(ClothInertiaClamp_AngularAcceleration) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    state.deltaTime = ClampTestDelta;
    ClothSolverCloth cloth(allocator);
    const Vec3d oldSpeed(10.0, 0.0, 0.0);
    cloth.appliedAngularVelocity = oldSpeed;
    cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
    motion.space = ClothSimulationSpace::ComponentSpace;
    motion.maxAngularAcceleration = 640.0f;
    state.componentRotation = ClampTestTurn(Vec3d(1.0, 0.0, 0.0), 90.0);
    ClampTestApply(state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(ClampTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0), Vec3d(0.0, 0.0, 0.0)),
                   motion);
    const Vec3d raw(0.0, 0.0, (math::Pi<double> / 2.0) / static_cast<double>(ClampTestDelta));
    const Vec3d change = raw - oldSpeed;
    const Vec3d expected = oldSpeed + change * (10.0 / change.Length());
    CHECK(ClampTestNear(cloth.appliedAngularVelocity, expected));
}

// 전역 상한(10.3.1절): 천 설정이 꺼져 있으면 FLT_MAX이고, frame 전역 값 > 0이면 그 값이며, 켜진
// 설정과는 성분마다 작은 쪽이다. 음수 설정 성분은 그대로라 자르지 않는다. 0은 끔이다.
TEST(ClothInertiaClamp_GlobalLimits) {
    const float none = NumericLimits<float>::Max();
    ClothConfig config;
    ClothSolverFrame frame;
    cloth_solver::ClothReferenceMotion motion;
    cloth_solver::SetReferenceClamps(config, frame, motion);
    CHECK(motion.maxLinearVelocity == Vec3(none, none, none));
    CHECK(motion.maxLinearAcceleration == Vec3(none, none, none));
    CHECK(motion.maxAngularVelocity == none);
    CHECK(motion.maxAngularAcceleration == none);

    frame.globalMaxLinearVelocity = 640.0f;
    frame.globalMaxLinearAcceleration = 1000.0f;
    frame.globalMaxAngularVelocity = 5.0f;
    frame.globalMaxAngularAcceleration = 7.0f;
    cloth_solver::SetReferenceClamps(config, frame, motion);
    CHECK(motion.maxLinearVelocity == Vec3(640.0f, 640.0f, 640.0f));
    CHECK(motion.maxLinearAcceleration == Vec3(1000.0f, 1000.0f, 1000.0f));
    CHECK(motion.maxAngularVelocity == 5.0f);
    CHECK(motion.maxAngularAcceleration == 7.0f);

    config.enableLinearVelocityClamping = true;
    config.maxLinearVelocity = Vec3(320.0f, 900.0f, -1.0f);
    config.enableAngularVelocityClamping = true;
    config.maxAngularVelocity = 3.0f;
    config.enableAngularAccelerationClamping = true;
    frame.globalMaxAngularAcceleration = 0.0f;
    cloth_solver::SetReferenceClamps(config, frame, motion);
    CHECK(motion.maxLinearVelocity == Vec3(320.0f, 640.0f, -1.0f));
    CHECK(motion.maxAngularVelocity == 3.0f);
    CHECK(motion.maxAngularAcceleration == config.maxAngularAcceleration);
}

// 전역 상한의 solver 경로: 기준 공간이 D = 40 옮기면 비율 0.75 몫 V = 1920이 전역 640(설정 꺼짐)
// 또는 설정 320(전역 640보다 작음)으로 잘려 입자가 40 − V × dt만큼 따라간다(상한 없으면 10).
TEST(ClothInertiaClamp_GlobalLimitStep) {
    SystemAllocator allocator;
    const bool configEnabled[] = {false, false, true};
    const float globalLimit[] = {0.0f, 640.0f, 640.0f};
    const float expectedShift[] = {10.0f, 30.0f, 35.0f};
    for (usize index = 0; index < 3; ++index) {
        ClothingData data(allocator);
        REQUIRE(ClampTestCloth(data, allocator, 1));
        data.config.enableLinearVelocityClamping = configEnabled[index];
        data.config.maxLinearVelocity = Vec3(320.0f, 320.0f, 320.0f);
        ClothSolver solver(allocator);
        ClothSolverFrame frame = ClampTestFrame();
        frame.globalMaxLinearVelocity = globalLimit[index];
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        frame.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
        REQUIRE(solver.Step(frame));
        CHECK(ClampTestShiftedX(solver, 0, expectedShift[index]));
    }
}

// 보관과 teleport(10.3.2절 4, 10.2.3절 6): 선가속도 한계 100(6400 × 1/64)이면 D = 40(V = 1920)마다
// V가 지난 보관 값 + 100이다 — 38.4375, 36.875, 35.3125씩 따라간다. 가운데가 teleport면 보관 값이
// 0이 돼 다음 진행이 다시 0에서 출발한다(38.4375, 40, 38.4375).
TEST(ClothInertiaClamp_StoredAcrossSteps) {
    SystemAllocator allocator;
    const ClothTeleportMode middleModes[] = {ClothTeleportMode::None, ClothTeleportMode::Teleport};
    const float expectedShift[][3] = {{38.4375f, 75.3125f, 110.625f},
                                      {38.4375f, 78.4375f, 116.875f}};
    for (usize index = 0; index < 2; ++index) {
        ClothingData data(allocator);
        REQUIRE(ClampTestCloth(data, allocator, 1));
        data.config.enableLinearAccelerationClamping = true;
        data.config.maxLinearAcceleration = Vec3(6400.0f, 6400.0f, 6400.0f);
        ClothSolver solver(allocator);
        ClothSolverFrame frame = ClampTestFrame();
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        for (int32 step = 1; step <= 3; ++step) {
            frame.componentToWorld.translation = Vec3d(40.0 * step, 0.0, 0.0);
            frame.teleportMode = step == 2 ? middleModes[index] : ClothTeleportMode::None;
            REQUIRE(solver.Step(frame));
            CHECK(ClampTestShiftedX(solver, 0, expectedShift[index][step - 1]));
        }
    }
}

// delta 0(10.3.2절): 다른 천의 LOD가 바뀐 delta 0 Step은 보관 값을 바꾸지 않는다. 다음 진행이 지난
// 보관 100에서 출발해 36.875만 따라간다(0에서 출발했다면 38.4375).
TEST(ClothInertiaClamp_PauseKeepsStored) {
    SystemAllocator allocator;
    ClothingData clamped(allocator);
    REQUIRE(ClampTestCloth(clamped, allocator, 1));
    clamped.config.enableLinearAccelerationClamping = true;
    clamped.config.maxLinearAcceleration = Vec3(6400.0f, 6400.0f, 6400.0f);
    ClothingData switching(allocator);
    REQUIRE(ClampTestCloth(switching, allocator, 2));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = ClampTestFrame();
    REQUIRE(solver.AddCloth(clamped, frame));
    REQUIRE(solver.AddCloth(switching, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.SetActiveLod(1, 0));
    REQUIRE(solver.Step(frame));
    frame.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(ClampTestShiftedX(solver, 0, 38.4375f));
    REQUIRE(solver.SetActiveLod(1, 1));
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    REQUIRE(solver.Step(paused));
    CHECK(ClampTestShiftedX(solver, 0, 38.4375f));
    frame.componentToWorld.translation = Vec3d(80.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(ClampTestShiftedX(solver, 0, 75.3125f));
}

// golden(10.3.4절): 따로 계산한 bit 값이다(float(maxA × dt)·float(maxAA × dt)·float 제곱 — double
// 곱이면 선 값은 0x403C560F11F7ACAD로 갈린다). dt = float(1/60), s = 1.7, 기준 공간이 (0.9, 0, 0)
// 옮기고 z축 180° 돈다. 지난 ω = (1.3, 0, 0), maxA.x = 1000.1f, maxAA = 300.7f다.
TEST(ClothInertiaClamp_Golden) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    state.deltaTime = static_cast<float>(1.0 / 60.0);
    state.solverScale = 1.7;
    ClothSolverCloth cloth(allocator);
    cloth.appliedAngularVelocity = Vec3d(1.3, 0.0, 0.0);
    cloth_solver::ClothReferenceMotion motion = ClampTestFullMotion();
    motion.maxLinearAcceleration =
        Vec3(1000.1f, NumericLimits<float>::Max(), NumericLimits<float>::Max());
    motion.maxAngularAcceleration = 300.7f;
    ClampTestApply(state, cloth, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(Quatd(0.0, 0.0, 1.0, 0.0), Vec3d(0.9, 0.0, 0.0)), motion);
    CHECK(ClampTestBits(cloth.appliedLinearVelocity.x) == 0x403C560EFCCCCCCDull);
    CHECK(cloth.appliedLinearVelocity.y == 0.0);
    CHECK(cloth.appliedLinearVelocity.z == 0.0);
    CHECK(platform::BitCast<uint32>(cloth.groupTranslation.x) == 0x3E80D287u);
    CHECK(ClampTestBits(cloth.appliedAngularVelocity.x) == 0x3FF43F3AA40323C1ull);
    CHECK(cloth.appliedAngularVelocity.y == 0.0);
    CHECK(ClampTestBits(cloth.appliedAngularVelocity.z) == 0x40140BD341A2F934ull);

    // 각속도만: 지난 ω 0, maxAV = 3.1f면 z = double(3.1f)다.
    ClothSolverCloth fresh(allocator);
    cloth_solver::ClothReferenceMotion speed = ClampTestFullMotion();
    speed.maxAngularVelocity = 3.1f;
    ClampTestApply(state, fresh, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(Quatd(0.0, 0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 0.0)), speed);
    CHECK(ClampTestBits(fresh.appliedAngularVelocity.z) == 0x4008CCCCC0000000ull);

    // 성분이 여럿인 ω: 단위 축 (0.6, 0, 0.8)(제곱합이 double로 정확히 1) 180°, maxAV = 4.3f다.
    // maxAV × (1/√n)이고 maxAV / √n이면 x·z가 갈린다(…999B·…CCCE). float 제곱 비교와 double 제곱
    // 비교는 경계에서만 갈린다.
    ClothSolverCloth spread(allocator);
    cloth_solver::ClothReferenceMotion spreadSpeed = ClampTestFullMotion();
    spreadSpeed.maxAngularVelocity = 4.3f;
    ClampTestApply(state, spread, ClampTestPlace(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0)),
                   ClampTestPlace(Quatd(0.6, 0.0, 0.8, 0.0), Vec3d(0.0, 0.0, 0.0)), spreadSpeed);
    CHECK(ClampTestBits(spread.appliedAngularVelocity.x) == 0x4004A3D71999999Aull);
    CHECK(spread.appliedAngularVelocity.y == 0.0);
    CHECK(ClampTestBits(spread.appliedAngularVelocity.z) == 0x400B851ECCCCCCCCull);
}

// 검사(10.3.1절): 전역 상한이 음수·NaN·무한이면 InvalidArgument이고 상태가 그대로다.
TEST(ClothInertiaClamp_Validation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ClampTestCloth(data, allocator, 1));
    ClothSolver solver(allocator);
    const ClothSolverFrame frame = ClampTestFrame();
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const float before = solver.LastDeltaTime();
    const float bad[] = {-1.0f, platform::PlatformMath::QuietNaN<float>(),
                         platform::PlatformMath::Infinity<float>()};
    for (usize index = 0; index < 3; ++index) {
        ClothSolverFrame wrong = frame;
        wrong.globalMaxLinearVelocity = bad[index];
        CHECK(solver.Step(wrong).Error() == ErrorCode::InvalidArgument);
        wrong = frame;
        wrong.globalMaxLinearAcceleration = bad[index];
        CHECK(solver.Step(wrong).Error() == ErrorCode::InvalidArgument);
        wrong = frame;
        wrong.globalMaxAngularVelocity = bad[index];
        CHECK(solver.Step(wrong).Error() == ErrorCode::InvalidArgument);
        wrong = frame;
        wrong.globalMaxAngularAcceleration = bad[index];
        CHECK(solver.Step(wrong).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(solver.LastDeltaTime() == before);
    CHECK(ClampTestShiftedX(solver, 0, 0.0f));
}

} // namespace cloth_inertia_clamp_tests_file
