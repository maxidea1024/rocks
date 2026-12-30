#include <Core/Containers/Array.h>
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

// 천 solver CX4a 시험이다(Docs/Design/ClothSimulation 10.2.7절): delta smoothing, 관성 비율, reset·
// teleport, 보통 진행의 선·각 비율과 세 공간, 원점 이동, 시뮬레이션 전 변환·상대 속도 자르기, 천
// 단위 reset과 원점 이동, 문맥 값 검사, 결정성.
using namespace rocks;
namespace cloth_inertia_tests_file {

namespace {

constexpr float InertiaTestDelta = 1.0f / 60.0f;
constexpr float InertiaTestTolerance = 1.0e-3f;
// 진행해도 움직이지 않는 평면 삼각형이다(중력 0, 시작 pose가 기준 길이라 구속이 0).
const Vec3 InertiaTestTriangle[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(11.0f, 2.0f, 3.0f),
                                    Vec3(1.0f, 12.0f, 3.0f)};
const uint32 InertiaTestTriangleIndices[] = {0, 1, 2};
// 동적 입자의 MaxDistance 값이다(map이 없으면 모두 고정 입자다 — 최대 거리 구속이 닿지 않게 크다).
const float InertiaTestFree[] = {10000.0f, 10000.0f, 10000.0f};
const Mat4 InertiaTestBones[] = {Mat4::Identity()};

bool InertiaTestAddLod(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(InertiaTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(InertiaTestTriangleIndices, 3))) {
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
        weights.Value()->values.TryAppend(Span<const float>(InertiaTestFree, 3)));
}

// 천 본 0 하나에 묶인 삼각형 LOD를 lodCount개 가진 천이다.
bool InertiaTestCloth(ClothingData& data, Allocator& allocator, uint32 lodCount) noexcept {
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    for (uint32 lod = 0; lod < lodCount; ++lod) {
        if (!InertiaTestAddLod(data, allocator)) {
            return false;
        }
    }

    return true;
}

// 중력 0, smoothing 끔(관성 비율 = frame.velocityScale), 컴포넌트·원점은 월드 원점이다.
ClothSolverFrame InertiaTestFrame() noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = InertiaTestDelta;
    frame.boneMatrices = Span<const Mat4>(InertiaTestBones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

bool InertiaTestNear(const Vec3& actual, const Vec3& expected) noexcept {
    const Vec3 difference = actual - expected;
    return math::Abs(difference.x) <= InertiaTestTolerance &&
           math::Abs(difference.y) <= InertiaTestTolerance &&
           math::Abs(difference.z) <= InertiaTestTolerance;
}

// 천 0의 위치가 시작 pose + offset과 bit까지 같은가다.
bool InertiaTestShifted(const ClothSolver& solver, const Vec3& offset) noexcept {
    const Span<const Vec3> positions = solver.Positions(0);
    if (positions.Size() != 3) {
        return false;
    }

    for (usize i = 0; i < 3; ++i) {
        if (!(positions[i] == InertiaTestTriangle[i] + offset)) {
            return false;
        }
    }

    return true;
}

Quatd InertiaTestTurn(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, degrees * math::Pi<double> / 180.0);
}

// 천 하나(LOD 0 활성)를 frame으로 더하고 첫 진행(reset)까지 한다.
bool InertiaTestStart(ClothSolver& solver, const ClothingData& data,
                      const ClothSolverFrame& frame) noexcept {
    return solver.AddCloth(data, frame) && solver.SetActiveLod(0, 0) && solver.Step(frame);
}

} // namespace

// smoothing(10.2.2절 1): 처음 1/30에서 prev + (raw − prev) × 0.1의 float 값으로 가고, 반복 수도 그
// delta로 계산한다. 끄면 raw 그대로다. LOD가 바뀐 delta 0 Step 뒤에는 0에서 출발한다.
TEST(ClothInertia_TimeStepSmoothing) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 2));
    ClothSolver solver(allocator);
    CHECK(solver.LastDeltaTime() == ClothInitialDeltaTime);
    ClothSolverFrame frame = InertiaTestFrame();
    frame.timeStepSmoothing = true;
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    float expected = static_cast<float>(1.0 / 30.0);
    for (int32 step = 0; step < 3; ++step) {
        REQUIRE(solver.Step(frame));
        expected = expected + (InertiaTestDelta - expected) * 0.1f;
        CHECK(solver.LastDeltaTime() == expected);
        CHECK(solver.LastIterationCount() ==
              cloth_solver::IterationCount(data.sharedConfig, expected, true));
    }

    // 손 계산 값: 1/60 + (1/30 − 1/60) × 0.9³ ≈ 0.0288167이다.
    CHECK(math::Abs(solver.LastDeltaTime() - 0.0288167f) < 1.0e-6f);

    REQUIRE(solver.SetActiveLod(0, 1));
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    REQUIRE(solver.Step(paused));
    CHECK(solver.LastDeltaTime() == 0.0f);
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastDeltaTime() == 0.0f + (InertiaTestDelta - 0.0f) * 0.1f);

    frame.timeStepSmoothing = false;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastDeltaTime() == InertiaTestDelta);
}

// 보통 진행(10.2.4절): 기준 공간(컴포넌트)과 원점 L이 같이 D = (40, 0, 0) 옮기면 적용 비율 0.75
// 몫은 월드에 남고 나머지만 따라간다(solver x − 30). 관성 비율 c(k)의 두 갈래(v_s × k ≤ 1이면
// 그대로, 넘으면 clamp(v_s, 0, 1) × k)와 원점이 그대로인 경우(solver x + 10)를 본다.
TEST(ClothInertia_LinearRatio) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    const float velocityScales[] = {1.0f, 0.5f, 2.0f};
    // 남는 몫(1 − c) × 40 − 40이다: c = 0.75·0.375·0.75.
    const float expectedShift[] = {-30.0f, -15.0f, -30.0f};
    for (usize index = 0; index < 3; ++index) {
        ClothSolver solver(allocator);
        ClothSolverFrame frame = InertiaTestFrame();
        REQUIRE(InertiaTestStart(solver, data, frame));
        CHECK(InertiaTestShifted(solver, Vec3(0.0f, 0.0f, 0.0f)));
        frame.velocityScale = velocityScales[index];
        frame.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
        frame.solverOrigin = Vec3d(40.0, 0.0, 0.0);
        REQUIRE(solver.Step(frame));
        CHECK(InertiaTestShifted(solver, Vec3(expectedShift[index], 0.0f, 0.0f)));
    }

    // 원점이 그대로면 solver x가 남는 몫 10만 따라간다.
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    frame.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(InertiaTestShifted(solver, Vec3(10.0f, 0.0f, 0.0f)));
}

// 원점 이동(10.2.5절): 기준 공간이 월드에서 그대로이고 L만 바뀌면 solver x가 −ΔL만큼 바뀐다(월드
// 위치 그대로). CXD24의 Unsupported는 없다.
TEST(ClothInertia_OriginMove) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    frame.solverOrigin = Vec3d(5.0, -2.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(InertiaTestShifted(solver, Vec3(-5.0f, 2.0f, 0.0f)));
}

// 각 비율(10.2.4절 4·6): 기준 공간이 z축으로 90도 돌면 각 비율 0.75 몫은 월드에 남고 22.5도만 따라
// 돈다(기준 공간 원점 둘레). 원심력(10.4절)은 꺼서 그룹 회전만 본다.
TEST(ClothInertia_AngularRatio) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    data.config.fictitiousForcesModel = ClothFictitiousForces::None;
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    frame.componentToWorld.rotation = InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
    REQUIRE(solver.Step(frame));
    const Quatd remaining = InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 22.5);
    for (usize i = 0; i < 3; ++i) {
        const Vec3d expected = remaining.RotateVector(
            Vec3d(InertiaTestTriangle[i].x, InertiaTestTriangle[i].y, InertiaTestTriangle[i].z));
        CHECK(InertiaTestNear(solver.Positions(0)[i],
                              Vec3(static_cast<float>(expected.x), static_cast<float>(expected.y),
                                   static_cast<float>(expected.z))));
    }
}

// 세 공간(10.2.4절 5): 선 비율 (1, 0, 1)이면 공간 축마다 따라가는 몫이 달라 월드·컴포넌트·기준 본
// 공간이 서로 다른 위치를 낸다. 남는 월드 이동 = S(((1, 1, 1) − r) ⊙ S⁻¹(D))이다(S = 공간 회전).
// 본 회전은 float로도 정확히 단위인 (0.5, 0.5, 0.5, 0.5)(축 (1, 1, 1) 120°)다 — 단위에서 조금
// 벗어난 float 회전은 w = |q|² ≠ 1이라 가짜 회전이 생긴다(10.2.4절 4, UE 그대로).
TEST(ClothInertia_VelocityScaleSpaces) {
    SystemAllocator allocator;
    const Quatd componentTurn = InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
    const Quatd boneTurn(0.5, 0.5, 0.5, 0.5);
    const Transform3f boneSpace[] = {
        Transform3f(Quat(0.5f, 0.5f, 0.5f, 0.5f), Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    const ClothSimulationSpace spaces[] = {ClothSimulationSpace::WorldSpace,
                                           ClothSimulationSpace::ComponentSpace,
                                           ClothSimulationSpace::ReferenceBoneSpace};
    const Vec3d move(10.0, 20.0, 30.0);
    Vec3 first[3];
    for (usize index = 0; index < 3; ++index) {
        ClothingData data(allocator);
        REQUIRE(InertiaTestCloth(data, allocator, 1));
        data.config.velocityScaleSpace = spaces[index];
        data.config.linearVelocityScale = Vec3(1.0f, 0.0f, 1.0f);
        data.config.angularVelocityScale = 0.0f;
        ClothSolver solver(allocator);
        ClothSolverFrame frame = InertiaTestFrame();
        frame.componentToWorld.rotation = componentTurn;
        frame.boneTransforms = Span<const Transform3f>(boneSpace, 1);
        REQUIRE(InertiaTestStart(solver, data, frame));
        const Span<const Vec3> start = solver.Positions(0);
        Vec3 before[3];
        for (usize i = 0; i < 3; ++i) {
            before[i] = start[i];
        }

        frame.componentToWorld.translation = move;
        REQUIRE(solver.Step(frame));
        Quatd space = Quatd::Identity();
        if (spaces[index] == ClothSimulationSpace::ComponentSpace) {
            space = componentTurn;
        } else if (spaces[index] == ClothSimulationSpace::ReferenceBoneSpace) {
            space = componentTurn * boneTurn;
        }

        const Vec3d local = space.UnrotateVector(move);
        const Vec3d follow = space.RotateVector(Vec3d(0.0, local.y, 0.0));
        for (usize i = 0; i < 3; ++i) {
            const Vec3 expected =
                before[i] + Vec3(static_cast<float>(follow.x), static_cast<float>(follow.y),
                                 static_cast<float>(follow.z));
            CHECK(InertiaTestNear(solver.Positions(0)[i], expected));
        }

        if (index == 0) {
            for (usize i = 0; i < 3; ++i) {
                first[i] = solver.Positions(0)[i];
            }
        } else {
            CHECK(!InertiaTestNear(solver.Positions(0)[0], first[0]));
        }
    }
}

// teleport(10.2.3절 2의 6): 기준 공간 이동·회전을 모두 입자에 옮긴다(모양·상대 위치 유지).
TEST(ClothInertia_Teleport) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    const Quatd turn = InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
    frame.componentToWorld = Transform(turn, Vec3d(5.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    frame.teleportMode = ClothTeleportMode::Teleport;
    REQUIRE(solver.Step(frame));
    for (usize i = 0; i < 3; ++i) {
        const Vec3d expected =
            turn.RotateVector(Vec3d(InertiaTestTriangle[i].x, InertiaTestTriangle[i].y,
                                    InertiaTestTriangle[i].z)) +
            Vec3d(5.0, 0.0, 0.0);
        CHECK(InertiaTestNear(solver.Positions(0)[i],
                              Vec3(static_cast<float>(expected.x), static_cast<float>(expected.y),
                                   static_cast<float>(expected.z))));
    }

    // teleport는 그 Step만이다. 다음 보통 진행은 다시 관성 비율을 쓴다.
    frame.teleportMode = ClothTeleportMode::None;
    const Vec3 held = solver.Positions(0)[0];
    frame.componentToWorld.translation = Vec3d(45.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(InertiaTestNear(solver.Positions(0)[0], held + Vec3(10.0f, 0.0f, 0.0f)));
}

// reset(10.2.2절 2): 첫 진행은 기준 공간이 AddCloth 때와 달라도 skin 그대로이고, TeleportAndReset·
// HardReset 문맥은 L_old = L로 이번 skin에 놓는다.
TEST(ClothInertia_Reset) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    const ClothTeleportMode modes[] = {ClothTeleportMode::TeleportAndReset,
                                       ClothTeleportMode::HardReset};
    for (const ClothTeleportMode mode : modes) {
        ClothSolver solver(allocator);
        ClothSolverFrame frame = InertiaTestFrame();
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        frame.componentToWorld.translation = Vec3d(0.0, 7.0, 0.0);
        REQUIRE(solver.Step(frame));
        CHECK(InertiaTestShifted(solver, Vec3(0.0f, 7.0f, 0.0f)));

        // 컴포넌트가 회전·이동하고 원점도 옮긴다: reset이면 x = 이번 skin(solver 공간)이다.
        const Quatd turn = InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0);
        frame.componentToWorld = Transform(turn, Vec3d(20.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
        frame.solverOrigin = Vec3d(10.0, 0.0, 0.0);
        frame.teleportMode = mode;
        REQUIRE(solver.Step(frame));
        for (usize i = 0; i < 3; ++i) {
            const Vec3d expected =
                turn.RotateVector(Vec3d(InertiaTestTriangle[i].x, InertiaTestTriangle[i].y,
                                        InertiaTestTriangle[i].z)) +
                Vec3d(10.0, 0.0, 0.0);
            CHECK(InertiaTestNear(solver.Positions(0)[i], Vec3(static_cast<float>(expected.x),
                                                               static_cast<float>(expected.y),
                                                               static_cast<float>(expected.z))));
        }
    }
}

// 천 단위 reset과 원점 이동(10.2.5절 끝 — UE 그대로): LOD 전환 reset과 원점 이동이 같은 Step에
// 겹치면 x = 이번 skin − ΔL이다.
TEST(ClothInertia_LodResetWithOriginMove) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 2));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    REQUIRE(solver.SetActiveLod(0, 1));
    frame.solverOrigin = Vec3d(5.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    CHECK(InertiaTestShifted(solver, Vec3(-10.0f, 0.0f, 0.0f)));
}

// 시뮬레이션 전 변환(10.2.5절): 그룹 변환·원점 이동을 x·p·v·지난 skin에 걸고, dt > 0이면
// animVelocities와 상대 속도 자르기를 한다. dt 0이면 둘 다 하지 않는다(NaN 없음). animVelocities는
// 성분 나눗셈이다 — dt = float(1/7)에서 10 / dt = 70이고 역수 곱 10 × (1 / dt)는 69.99999다.
TEST(ClothInertia_PreSimulationTransforms) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    REQUIRE(state.x.TryResize(1));
    REQUIRE(state.p.TryResize(1));
    REQUIRE(state.v.TryResize(1));
    REQUIRE(state.animPositions.TryResize(1));
    REQUIRE(state.oldAnimPositions.TryResize(1));
    REQUIRE(state.animVelocities.TryResize(1));
    ClothSolverCloth cloth(allocator);
    auto lod = cloth.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    lod.Value()->offset = 0;
    lod.Value()->count = 1;
    cloth.activeLod = 0;
    cloth.groupRotation = Quat(0.0f, 0.0f, 0.70710677f, 0.70710677f);
    cloth.groupTranslation = Vec3(1.0f, 0.0f, 0.0f);
    REQUIRE(state.cloths.TryPushBack(Move(cloth)));
    state.solverOrigin = Vec3d(4.0, 0.0, 0.0);
    state.oldSolverOrigin = Vec3d(0.0, 0.0, 0.0);
    state.solverScale = 2.0;
    const float delta = static_cast<float>(1.0 / 7.0);
    state.deltaTime = delta;

    const Vec3 x(2.0f, 0.0f, 0.0f);
    const Vec3 v(0.0f, 30.0f, 0.0f);
    const Vec3 anim(9.0f, 0.0f, 0.0f);
    const Vec3 oldAnim(0.0f, 0.0f, 0.0f);
    const Quat& rotation = state.cloths[0].groupRotation;
    const Vec3 shift(2.0f, 0.0f, 0.0f);
    const Vec3 movedX = rotation.RotateVector(x) + Vec3(1.0f, 0.0f, 0.0f) - shift;
    const Vec3 movedV = rotation.RotateVector(v);
    const Vec3 movedOld = rotation.RotateVector(oldAnim) + Vec3(1.0f, 0.0f, 0.0f) - shift;
    const Vec3 animVelocity = (anim - movedOld) / delta;
    CHECK(animVelocity.x == 70.0f);
    CHECK(!(animVelocity == (anim - movedOld) * (1.0f / delta)));
    const float limits[] = {0.0f, 4.0f};
    for (const float limit : limits) {
        state.x[0] = x;
        state.p[0] = Vec3(9.0f, 9.0f, 9.0f);
        state.v[0] = v;
        state.animPositions[0] = anim;
        state.oldAnimPositions[0] = oldAnim;
        cloth_solver::ApplyPreSimulationTransforms(state, limit);
        CHECK(state.x[0] == movedX);
        CHECK(state.p[0] == movedX);
        CHECK(state.oldAnimPositions[0] == movedOld);
        CHECK(state.animVelocities[0] == animVelocity);
        if (limit == 0.0f) {
            CHECK(state.v[0] == movedV);
        } else {
            const Vec3 relative = movedV - animVelocity;
            const float squared = relative.LengthSquared();
            CHECK(squared > limit * limit);
            CHECK(state.v[0] == animVelocity + relative * math::Sqrt((limit * limit) / squared));
        }
    }

    // dt 0: animVelocities·v 자르기를 하지 않는다.
    state.deltaTime = 0.0f;
    state.x[0] = x;
    state.v[0] = v;
    state.oldAnimPositions[0] = oldAnim;
    state.animVelocities[0] = Vec3(7.0f, 7.0f, 7.0f);
    cloth_solver::ApplyPreSimulationTransforms(state, 4.0f);
    CHECK(state.x[0] == movedX);
    CHECK(state.v[0] == movedV);
    CHECK(state.animVelocities[0] == Vec3(7.0f, 7.0f, 7.0f));
}

// 검사(10.2.1절): 범위 밖 teleport 모드, 음수·NaN 관성 비율, 음수·무한 상대 속도 상한은
// InvalidArgument이고 상태가 그대로다.
TEST(ClothInertia_Validation) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    ClothSolver solver(allocator);
    const ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(InertiaTestStart(solver, data, frame));
    const float before = solver.LastDeltaTime();
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    ClothSolverFrame bad = frame;
    bad.teleportMode = static_cast<ClothTeleportMode>(4);
    CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
    bad = frame;
    bad.velocityScale = -1.0f;
    CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
    bad.velocityScale = nan;
    CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
    bad = frame;
    bad.maxRelativeVelocity = -1.0f;
    CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
    bad.maxRelativeVelocity = infinity;
    CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
    bad.solverOrigin = Vec3d(3.0, 0.0, 0.0);
    CHECK(!solver.Step(bad));
    CHECK(solver.LastDeltaTime() == before);
    CHECK(InertiaTestShifted(solver, Vec3(0.0f, 0.0f, 0.0f)));
}

namespace {

// 그룹 변환 하나를 계산한다(solver 원점 0, s = 1, v_s = 1, dt 0 — 적용 속도 보관 없음).
ClothSolverCloth InertiaTestGroup(Allocator& allocator, const Quatd& oldRotation,
                                  const Quatd& newRotation,
                                  const cloth_solver::ClothReferenceMotion& motion) noexcept {
    ClothSolverState state(allocator);
    state.deltaTime = 0.0f;
    ClothSolverCloth cloth(allocator);
    cloth.referenceSpace = Transform3d(newRotation, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    const Transform3d oldReference(oldRotation, Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    cloth_solver::SetReferenceVelocityScale(state, cloth, oldReference, motion);
    return cloth;
}

} // namespace

// θ 접기는 float π다(10.2.4절 4, 개정 31): 부호만 뒤집힌 기준 회전(q → −q)은 θ = 2π_d − 2π_f라
// 크기 1.748e-7의 그룹 회전이 생긴다(double π면 0). 200°는 −160°로 접힌다.
TEST(ClothInertia_FloatPiFold) {
    SystemAllocator allocator;
    const cloth_solver::ClothReferenceMotion teleport;
    // 항등과 그 부호 뒤집기다(Q0⁻¹ × (−Q0)의 w가 정확히 −1이라 θ = 2π_d).
    const Quatd flipped(0.0, 0.0, 0.0, -1.0);
    const ClothSolverCloth flip = InertiaTestGroup(allocator, Quatd::Identity(), flipped, teleport);
    const Quat& q = flip.groupRotation;
    const float vectorLength = math::Sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    const float expectedHalf = static_cast<float>(
        0.5 * (2.0 * static_cast<double>(3.1415926535897932f) - 2.0 * math::Pi<double>));
    CHECK(math::Abs(vectorLength - expectedHalf) < 1.0e-9f);

    const ClothSolverCloth wide = InertiaTestGroup(
        allocator, Quatd::Identity(), InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 200.0), teleport);
    const double half = 80.0 * math::Pi<double> / 180.0;
    CHECK(math::Abs(wide.groupRotation.z - static_cast<float>(-math::Sin(half))) < 1.0e-6f);
    CHECK(math::Abs(wide.groupRotation.w - static_cast<float>(math::Cos(half))) < 1.0e-6f);
}

// 작은 각(README — UE GetRotationAxis): |xyz|² < 1e-8이면 축은 (1, 0, 0)이고 각은 그대로다. z축
// 1.5e-4 rad 회전이 x축 회전이 된다(UE 그대로).
TEST(ClothInertia_SmallAngleAxis) {
    SystemAllocator allocator;
    const cloth_solver::ClothReferenceMotion teleport;
    const ClothSolverCloth small =
        InertiaTestGroup(allocator, Quatd::Identity(),
                         Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 1.5e-4), teleport);
    CHECK(small.groupRotation.z == 0.0f);
    CHECK(small.groupRotation.y == 0.0f);
    CHECK(math::Abs(small.groupRotation.x - 7.5e-5f) < 1.0e-9f);
}

// reset·teleport 갈래 공간(10.2.3절 2의 6, 개정 31): 설정 공간과 무관하게 기준 본 공간이다. 설정이
// 월드인 천과 기준 본인 천이 s ≠ 1에서 teleport하면 같은 bit다.
TEST(ClothInertia_TeleportSpaceIgnoresConfig) {
    SystemAllocator allocator;
    const ClothSimulationSpace spaces[] = {ClothSimulationSpace::WorldSpace,
                                           ClothSimulationSpace::ReferenceBoneSpace};
    Vec3 results[2][3];
    for (usize index = 0; index < 2; ++index) {
        ClothingData data(allocator);
        REQUIRE(InertiaTestCloth(data, allocator, 1));
        data.config.velocityScaleSpace = spaces[index];
        ClothSolver solver(allocator);
        ClothSolverFrame frame = InertiaTestFrame();
        frame.solverScale = 3.0;
        frame.componentToWorld.rotation = InertiaTestTurn(Vec3d(0.6, 0.0, 0.8), 37.0);
        REQUIRE(InertiaTestStart(solver, data, frame));
        frame.componentToWorld.translation = Vec3d(13.7, -4.1, 2.9);
        frame.teleportMode = ClothTeleportMode::Teleport;
        REQUIRE(solver.Step(frame));
        for (usize i = 0; i < 3; ++i) {
            results[index][i] = solver.Positions(0)[i];
        }
    }

    for (usize i = 0; i < 3; ++i) {
        CHECK(results[0][i] == results[1][i]);
    }
}

// Lrot(10.2.2절, 개정 31): LOD가 바뀐 delta 0 Update 자리는 지난 컴포넌트 회전을 쓴다. 컴포넌트
// 공간 천(선 비율 (1, 0, 1), 각 비율 1)이 D = (10, 20, 0) 옮기고 90° 돌면, 지난 Lrot(항등)로는 남는
// 이동이 (0, 20, 0)이다(새 Lrot면 (10, 0, 0)).
TEST(ClothInertia_ComponentRotationHeldAtPause) {
    SystemAllocator allocator;
    ClothingData component(allocator);
    REQUIRE(InertiaTestCloth(component, allocator, 1));
    component.config.velocityScaleSpace = ClothSimulationSpace::ComponentSpace;
    component.config.linearVelocityScale = Vec3(1.0f, 0.0f, 1.0f);
    component.config.angularVelocityScale = 1.0f;
    ClothingData switching(allocator);
    REQUIRE(InertiaTestCloth(switching, allocator, 2));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    REQUIRE(solver.AddCloth(component, frame));
    REQUIRE(solver.AddCloth(switching, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.SetActiveLod(1, 0));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.SetActiveLod(1, 1));
    ClothSolverFrame paused = frame;
    paused.deltaTime = 0.0f;
    paused.componentToWorld = Transform(InertiaTestTurn(Vec3d(0.0, 0.0, 1.0), 90.0),
                                        Vec3d(10.0, 20.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(solver.Step(paused));
    CHECK(InertiaTestShifted(solver, Vec3(0.0f, 20.0f, 0.0f)));
}

// 정지한 float 본(9.8.3절, 개정 32): float 90° 본 회전은 넓히면 |q|² ≈ 1 − 3e-8이지만 double로
// 정규화하므로, 기준 본이 멈춰 있으면 여러 보통 진행 뒤에도 위치가 bit 그대로다(정규화가 없으면
// 매 진행 약 1.3e-4 rad씩 x축 둘레로 돈다).
TEST(ClothInertia_StationaryFloatBoneNoDrift) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    data.referenceBoneIndex = 0;
    const Transform3f boneSpace[] = {Transform3f(Quat(0.0f, 0.0f, 0.70710677f, 0.70710677f),
                                                 Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f))};
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    frame.boneTransforms = Span<const Transform3f>(boneSpace, 1);
    REQUIRE(InertiaTestStart(solver, data, frame));
    for (int32 step = 0; step < 5; ++step) {
        REQUIRE(solver.Step(frame));
    }

    CHECK(InertiaTestShifted(solver, Vec3(0.0f, 0.0f, 0.0f)));
}

// smoothing을 켠 관성 비율(10.2.2절): v_s = vs × sm / raw다. vs = 0.5, raw = 1/60이면 sm(두 번째
// 진행) ≈ 0.0302라 c = 0.75 × v_s ≈ 0.68이고 남는 몫 40 − 40c만 따라간다(smoothing 끄면 25).
TEST(ClothInertia_SmoothedVelocityScale) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    ClothSolver solver(allocator);
    ClothSolverFrame frame = InertiaTestFrame();
    frame.timeStepSmoothing = true;
    frame.velocityScale = 0.5f;
    REQUIRE(InertiaTestStart(solver, data, frame));
    frame.componentToWorld.translation = Vec3d(40.0, 0.0, 0.0);
    REQUIRE(solver.Step(frame));
    float smoothed = static_cast<float>(1.0 / 30.0);
    smoothed = smoothed + (InertiaTestDelta - smoothed) * 0.1f;
    smoothed = smoothed + (InertiaTestDelta - smoothed) * 0.1f;
    CHECK(solver.LastDeltaTime() == smoothed);
    const double scale = static_cast<double>(frame.velocityScale) * static_cast<double>(smoothed) /
                         static_cast<double>(InertiaTestDelta);
    const double ratio = scale * static_cast<double>(0.75f);
    CHECK(ratio < 1.0);
    // A_T = (A_T / dt) × dt 왕복(10.2.4절 7)까지 같은 차례로 계산한다.
    const double dt = static_cast<double>(smoothed);
    const double applied = ((ratio * 40.0) / dt) * dt;
    const double remaining = (40.0 - applied) * 1.0;
    // 남는 몫 12.85가 float로 정확하지 않아 변 길이가 ulp만큼 달라지고 구속 풀이가 그만큼
    // 고친다(재 보니 입자 하나는 bit 같고 둘은 1 ulp) — 허용 오차로 본다. 이 시험이 가르는 것은
    // smoothing을 켰을 때 v_s가 sm / raw를 반영하는지다(끄면 25).
    const Vec3 offset(static_cast<float>(remaining), 0.0f, 0.0f);
    for (usize i = 0; i < 3; ++i) {
        CHECK(InertiaTestNear(solver.Positions(0)[i], InertiaTestTriangle[i] + offset));
    }
}

// 결정성: 같은 입력 두 번이 같은 bit다(회전·이동·teleport 섞음).
TEST(ClothInertia_Deterministic) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(InertiaTestCloth(data, allocator, 1));
    Vec3 results[2][3];
    for (usize run = 0; run < 2; ++run) {
        ClothSolver solver(allocator);
        ClothSolverFrame frame = InertiaTestFrame();
        frame.timeStepSmoothing = true;
        REQUIRE(InertiaTestStart(solver, data, frame));
        for (int32 step = 1; step <= 4; ++step) {
            frame.componentToWorld = Transform(InertiaTestTurn(Vec3d(0.0, 1.0, 0.0), 10.0 * step),
                                               Vec3d(3.0 * step, 1.0, 0.0), Vec3d(1.0, 1.0, 1.0));
            frame.solverOrigin = Vec3d(2.0 * step, 0.0, 0.0);
            frame.teleportMode = step == 3 ? ClothTeleportMode::Teleport : ClothTeleportMode::None;
            REQUIRE(solver.Step(frame));
        }

        for (usize i = 0; i < 3; ++i) {
            results[run][i] = solver.Positions(0)[i];
        }
    }

    for (usize i = 0; i < 3; ++i) {
        CHECK(results[0][i] == results[1][i]);
    }
}

} // namespace cloth_inertia_tests_file
