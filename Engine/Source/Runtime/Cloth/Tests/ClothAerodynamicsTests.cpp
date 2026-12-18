#include <Platform/Memory.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"
#include "../Private/ClothSolverTestAccess.h"

// 천 solver CX6a 시험이다(Docs/Design/ClothSimulation 12.2.8절): 켜짐, 계수 자르기·바깥 값·map,
// 공기 밀도 나눗셈, 요소 힘 golden(안·바깥 계수·바깥 map — numpy float32 독립 모사), 점 기반 바람
// golden(double 모사, 정규화 문턱·Min 자르기·원심력과 합), substep 사이 법선, frame → state 전달,
// 고정 입자 v 시점, 진행, 결정성, 입력 검사.
using namespace rocks;
namespace cloth_aerodynamics_tests_file {

namespace {

constexpr float AeroTestDelta = 1.0f / 60.0f;
constexpr uint32 AeroTestStepCount = 20;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float AeroTestFree = 1000.0f;

Vec3 AeroTestBits(uint32 x, uint32 y, uint32 z) noexcept {
    return Vec3(platform::BitCast<float>(x), platform::BitCast<float>(y),
                platform::BitCast<float>(z));
}

bool AeroTestSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

bool AeroTestSameSpan(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (!AeroTestSameVec(a[i], b[i])) {
            return false;
        }
    }

    return true;
}

bool AeroTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                    Span<const float> values) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    return static_cast<bool>(weights.Value()->values.TryAppend(values));
}

// 단계 함수 시험용 입자 상태와 천 하나(LOD 하나 — [0, count) 구간)다. 보간 위치는 x, 나머지 skin
// 칸과 법선은 0이다.
struct AeroTestDirect {
    AeroTestDirect(Allocator& allocator, const ClothingData& data) noexcept
        : state(allocator), cloth(allocator) {
        cloth.data = &data;
    }

    bool Init(Allocator& allocator, Span<const Vec3> positions, Span<const Vec3> velocities,
              Span<const float> inverseMasses, Span<const uint32> triangles,
              const ClothSimMesh& mesh) noexcept {
        const usize count = positions.Size();
        Array<Vec3>* const vectors[] = {&state.x,
                                        &state.v,
                                        &state.p,
                                        &state.animPositions,
                                        &state.oldAnimPositions,
                                        &state.interpolatedAnimPositions,
                                        &state.animNormals,
                                        &state.oldAnimNormals,
                                        &state.interpolatedAnimNormals,
                                        &state.animVelocities,
                                        &state.normals};
        for (Array<Vec3>* values : vectors) {
            if (!values->TryResize(count)) {
                return false;
            }

            for (Vec3& value : *values) {
                value = Vec3(0.0f, 0.0f, 0.0f);
            }
        }

        if (!state.m.TryResize(count) || !state.invM.TryResize(count)) {
            return false;
        }

        for (usize i = 0; i < count; ++i) {
            state.x[i] = positions[i];
            state.p[i] = positions[i];
            state.interpolatedAnimPositions[i] = positions[i];
            state.v[i] = velocities[i];
            state.invM[i] = inverseMasses[i];
            state.m[i] = inverseMasses[i] != 0.0f ? 1.0f / inverseMasses[i] : 0.0f;
        }

        auto lod = cloth.lods.TryEmplaceBack(allocator);
        if (!lod || !lod.Value()->triangles.TryAppend(triangles)) {
            return false;
        }

        lod.Value()->offset = 0;
        lod.Value()->count = static_cast<uint32>(count);
        return static_cast<bool>(cloth_solver::BuildLodVelocityField(*lod.Value(), mesh));
    }

    ClothSolverLod& Lod() noexcept {
        return cloth.lods[0];
    }

    ClothSolverState state;
    ClothSolverCloth cloth;
};

// 요소 힘 golden의 삼각형이다(같은 세 정점을 반대로 감은 요소 둘 — VDotN 부호가 갈린다).
const Vec3 AeroTestPositions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 1.0f, 2.0f),
                                  Vec3(-1.0f, 9.0f, 3.0f)};
const Vec3 AeroTestVelocities[] = {Vec3(0.5f, -0.25f, 1.0f), Vec3(-1.5f, 2.0f, 0.75f),
                                   Vec3(0.3f, 0.6f, -0.9f)};
const float AeroTestDynamic[] = {1.0f, 1.0f, 1.0f};
const uint32 AeroTestTwoElements[] = {0, 1, 2, 0, 2, 1};

// 세운 정사각형(법선 ±x)이다. 위 변(0·1)은 고정, 아래 변(2·3)은 동적이다.
const Vec3 AeroTestSheet[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f),
                              Vec3(0.0f, 0.0f, -10.0f), Vec3(0.0f, 10.0f, -10.0f)};
const uint32 AeroTestSheetIndices[] = {0, 1, 2, 2, 1, 3};
const float AeroTestSheetDistances[] = {0.0f, 0.0f, AeroTestFree, AeroTestFree};

// 세운 정사각형 천 데이터다(천 본 0 하나, 구속·감쇠 끔 — 공기 힘만 남는다).
bool AeroTestSheetCloth(ClothingData& data, Allocator& allocator) noexcept {
    data.config.dampingCoefficient = 0.0f;
    data.config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(AeroTestSheet, 4)) ||
        !mesh.indices.TryAppend(Span<const uint32>(AeroTestSheetIndices, 6))) {
        return false;
    }

    for (usize i = 0; i < 4; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    return AeroTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance,
                          Span<const float>(AeroTestSheetDistances, 4));
}

ClothSolverFrame AeroTestFrame(const Mat4* bones) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = AeroTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

// 세운 천을 바람 wind(m/s)로 AeroTestStepCount번 진행한 동적 입자 위치다.
bool AeroTestRunSheet(Allocator& allocator, bool pointBased, const Vec3& wind,
                      Array<Vec3>& out) noexcept {
    ClothingData data(allocator);
    if (!AeroTestSheetCloth(data, allocator)) {
        return false;
    }

    data.config.usePointBasedWindModel = pointBased;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AeroTestFrame(bones);
    ClothSolver solver(allocator);
    if (!solver.AddCloth(data, frame) || !solver.SetActiveLod(0, 0)) {
        return false;
    }

    frame.windVelocity = wind;
    for (uint32 step = 0; step < AeroTestStepCount; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    return static_cast<bool>(out.TryAppend(solver.Positions(0)));
}

// 법선 시험의 바람(m/s)과 적응 값이다.
const Vec3 AeroTestSplitWind(5.0f, 0.0f, 0.0f);
constexpr float AeroTestSplitAdaptation = 0.35f;

// 세운 천을 바람 없는 Step 하나로 시작한 뒤 바람으로 AeroTestDelta만큼 진행한 위치다. split이면
// delta/2 Step 둘(substep 1 — Step 끝마다 법선을 다시 계산), 아니면 delta Step 하나(substep 2)다.
// 반복 수는 시간에 매이지 않는다(두 길의 Step 길이가 달라도 같은 반복 수).
bool AeroTestSplitRun(Allocator& allocator, bool pointBased, bool split,
                      Array<Vec3>& out) noexcept {
    ClothingData data(allocator);
    const bool built = AeroTestSheetCloth(data, allocator);
    data.config.usePointBasedWindModel = pointBased;
    data.sharedConfig.subdivisionCount = split ? 1 : 2;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AeroTestFrame(bones);
    frame.timeDependentIterations = false;
    ClothSolver solver(allocator);
    bool running =
        built && solver.AddCloth(data, frame) && solver.SetActiveLod(0, 0) && solver.Step(frame);
    frame.windVelocity = AeroTestSplitWind;
    frame.windAdaptation = AeroTestSplitAdaptation;
    frame.deltaTime = split ? AeroTestDelta * 0.5f : AeroTestDelta;
    const uint32 stepCount = split ? 2 : 1;
    for (uint32 step = 0; running && step < stepCount; ++step) {
        running = static_cast<bool>(solver.Step(frame));
    }

    return running && static_cast<bool>(out.TryAppend(solver.Positions(0)));
}

} // namespace

// 켜짐(12.2.3절 7): 기본 설정은 켜짐(qρ = 1.225f / 1e6f × 0.25f), 계수·압력 0이면 꺼짐, low 0·range
// ≠ 0은 켜짐, 점 기반 ∧ 끔 표지면 qρ = 0(압력 쪽은 그대로), 끔 표지 거짓이면 켜짐, 밀도 0·음수·−0·
// NaN은 qρ = +0이다.
TEST(ClothAerodynamics_Enabled) {
    SystemAllocator allocator;
    const ClothVelocityField field(allocator);
    ClothConfig config;
    cloth_solver::ClothAirInput air;
    cloth_solver::ClothVelocityFieldValues values =
        cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(values.enabled);
    CHECK(values.quarterRho == (1.225f / 1.0e6f) * 0.25f);

    config.drag = ClothWeightedValue{0.0f, 0.0f};
    config.lift = ClothWeightedValue{0.0f, 0.0f};
    config.pressure = ClothWeightedValue{0.0f, 0.0f};
    CHECK(!cloth_solver::MakeClothVelocityFieldValues(field, config, air).enabled);
    config.lift = ClothWeightedValue{0.0f, 0.5f};
    CHECK(cloth_solver::MakeClothVelocityFieldValues(field, config, air).enabled);

    config.drag = ClothWeightedValue{0.035f, 1.0f};
    config.usePointBasedWindModel = true;
    values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(platform::BitCast<uint32>(values.quarterRho) == 0u);
    CHECK(!values.enabled);
    config.pressure = ClothWeightedValue{0.0f, 1.0f};
    CHECK(cloth_solver::MakeClothVelocityFieldValues(field, config, air).enabled);
    config.pressure = ClothWeightedValue{0.0f, 0.0f};
    air.pointBasedWindDisablesAerodynamics = false;
    values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(values.quarterRho > 0.0f);
    CHECK(values.enabled);

    config.usePointBasedWindModel = false;
    const float densities[] = {0.0f, -1.0f, -0.0f, platform::PlatformMath::QuietNaN<float>()};
    for (const float density : densities) {
        air.fluidDensity = density;
        values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
        CHECK(platform::BitCast<uint32>(values.quarterRho) == 0u);
        CHECK(!values.enabled);
    }
}

// 계수(12.2.3절 4–6): [0, 10] 자르기(NaN → 10), 바깥 값이 꺼지면 안쪽 값과 Drag·Lift map, 켜지면
// OuterDrag·OuterLift map, |range| ≤ 1e-4면 map 없음, ρ는 나눗셈(역수 곱과 다른 bit), 속도장 바람은
// 천 바람 × 100f + solver 바람(−0 성분은 +0)이다.
TEST(ClothAerodynamics_Coefficients) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    ClothSimMesh mesh(allocator);
    const float dragMap[] = {0.2f, 0.9f, 0.35f};
    const float outerMap[] = {0.7f, 0.1f, 0.4f};
    REQUIRE(
        AeroTestAddMap(mesh, allocator, ClothWeightTarget::Drag, Span<const float>(dragMap, 3)));
    REQUIRE(AeroTestAddMap(mesh, allocator, ClothWeightTarget::OuterDrag,
                           Span<const float>(outerMap, 3)));
    REQUIRE(
        AeroTestAddMap(mesh, allocator, ClothWeightTarget::Lift, Span<const float>(outerMap, 3)));
    REQUIRE(AeroTestAddMap(mesh, allocator, ClothWeightTarget::OuterLift,
                           Span<const float>(dragMap, 3)));
    AeroTestDirect direct(allocator, data);
    REQUIRE(direct.Init(
        allocator, Span<const Vec3>(AeroTestPositions, 3), Span<const Vec3>(AeroTestVelocities, 3),
        Span<const float>(AeroTestDynamic, 3), Span<const uint32>(AeroTestTwoElements, 6), mesh));
    const ClothVelocityField& field = direct.Lod().velocityField;
    REQUIRE(field.dragWeights.Size() == 2);
    REQUIRE(field.outerDragWeights.Size() == 2);
    REQUIRE(field.liftWeights.Size() == 2);
    REQUIRE(field.outerLiftWeights.Size() == 2);
    CHECK(field.pressureWeights.Size() == 0);

    ClothConfig config;
    cloth_solver::ClothAirInput air;
    config.drag = ClothWeightedValue{-1.0f, 20.0f};
    config.lift = ClothWeightedValue{platform::PlatformMath::QuietNaN<float>(), 0.5f};
    cloth_solver::ClothVelocityFieldValues values =
        cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(values.drag.low == 0.0f);
    CHECK(values.drag.range == 10.0f);
    CHECK(values.drag.weights == &field.dragWeights);
    CHECK(values.lift.low == 10.0f);
    CHECK(values.lift.range == 0.5f - 10.0f);
    CHECK(values.outerDrag.low == values.drag.low);
    CHECK(values.outerDrag.range == values.drag.range);
    CHECK(values.outerDrag.weights == &field.dragWeights);
    CHECK(values.outerLift.weights == &field.liftWeights);

    config.enableOuterDrag = true;
    config.outerDrag = ClothWeightedValue{0.1f, 0.9f};
    config.enableOuterLift = true;
    config.outerLift = ClothWeightedValue{0.5f, 0.50005f};
    values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(values.outerDrag.low == 0.1f);
    CHECK(values.outerDrag.weights == &field.outerDragWeights);
    CHECK(values.outerLift.low == 0.5f);
    CHECK(values.outerLift.weights == nullptr);

    air.fluidDensity = 1.3f;
    air.clothWind = Vec3(1.5f, 0.25f, 0.5f);
    air.solverWind = Vec3(300.0f, -150.0f, -820.0f);
    values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    // numpy float32: 1.3f / 1e6f × 0.25f다. 역수 곱 1.3f × (1 / 1e6f)는 한 ulp 다르다.
    CHECK(platform::BitCast<uint32>(values.quarterRho) == 0x34ae7ba9u);
    CHECK(platform::BitCast<uint32>(1.3f * (1.0f / 1.0e6f)) == 0x35ae7ba8u);
    CHECK(AeroTestSameVec(values.wind, AeroTestBits(0x43e10000u, 0xc2fa0000u, 0xc4408000u)));

    air.clothWind = Vec3(0.0f, 0.0f, 0.0f);
    air.solverWind = Vec3(-0.0f, 0.0f, 0.0f);
    values = cloth_solver::MakeClothVelocityFieldValues(field, config, air);
    CHECK(platform::BitCast<uint32>(values.wind.x) == 0u);
}

// 요소 힘 golden(12.2.4절): 같은 세 정점을 반대로 감은 요소 둘이라 요소 0은 VDotN ≥ 0(안쪽 Cd·Cl,
// Drag map), 요소 1은 < 0(바깥 CdO·ClO)이다. 압력 0.12와 같이 켠다. numpy float32 독립 모사 값이다.
TEST(ClothAerodynamics_ElementGolden) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    ClothSimMesh mesh(allocator);
    const float dragMap[] = {0.2f, 0.9f, 0.35f};
    REQUIRE(
        AeroTestAddMap(mesh, allocator, ClothWeightTarget::Drag, Span<const float>(dragMap, 3)));
    AeroTestDirect direct(allocator, data);
    REQUIRE(direct.Init(
        allocator, Span<const Vec3>(AeroTestPositions, 3), Span<const Vec3>(AeroTestVelocities, 3),
        Span<const float>(AeroTestDynamic, 3), Span<const uint32>(AeroTestTwoElements, 6), mesh));
    ClothConfig config;
    config.pressure = ClothWeightedValue{12.0f, 12.0f};
    config.drag = ClothWeightedValue{0.3f, 0.8f};
    config.lift = ClothWeightedValue{0.2f, 0.6f};
    config.enableOuterDrag = true;
    config.outerDrag = ClothWeightedValue{0.9f, 0.9f};
    config.enableOuterLift = true;
    config.outerLift = ClothWeightedValue{0.45f, 0.45f};
    cloth_solver::ClothAirInput air;
    air.fluidDensity = 1.3f;
    air.clothWind = Vec3(1.5f, 0.25f, 0.5f);
    air.solverWind = Vec3(300.0f, -150.0f, -820.0f);
    const cloth_solver::ClothVelocityFieldValues values =
        cloth_solver::MakeClothVelocityFieldValues(direct.Lod().velocityField, config, air);
    REQUIRE(values.enabled);
    REQUIRE(cloth_solver::UpdateVelocityFieldAccelerations(direct.state, direct.Lod(), values,
                                                           Vec3(0.0f, 0.0f, 0.0f)));
    const Array<Vec3>& forces = direct.Lod().velocityField.forces;
    CHECK(AeroTestSameVec(forces[0], AeroTestBits(0x40aaa2f9u, 0x4025dbb6u, 0xc183edcdu)));
    CHECK(AeroTestSameVec(forces[1], AeroTestBits(0x40b5a3f6u, 0x3f0a35a2u, 0xc158c839u)));

    // 바깥 계수 갈래(요소 1)는 OuterDrag map을 쓴다(Drag map과 다른 값 — 12.2.3절 5). 요소 0은
    // 그대로다. Drag map으로 계산하면 요소 1이 (0x40902192, 0x3f5e0ade, 0xc138b213)으로 갈린다.
    ClothSimMesh outerMesh(allocator);
    const float outerMap[] = {0.7f, 0.1f, 0.4f};
    REQUIRE(AeroTestAddMap(outerMesh, allocator, ClothWeightTarget::Drag,
                           Span<const float>(dragMap, 3)));
    REQUIRE(AeroTestAddMap(outerMesh, allocator, ClothWeightTarget::OuterDrag,
                           Span<const float>(outerMap, 3)));
    AeroTestDirect outer(allocator, data);
    REQUIRE(outer.Init(allocator, Span<const Vec3>(AeroTestPositions, 3),
                       Span<const Vec3>(AeroTestVelocities, 3),
                       Span<const float>(AeroTestDynamic, 3),
                       Span<const uint32>(AeroTestTwoElements, 6), outerMesh));
    config.outerDrag = ClothWeightedValue{0.5f, 1.1f};
    const cloth_solver::ClothVelocityFieldValues outerValues =
        cloth_solver::MakeClothVelocityFieldValues(outer.Lod().velocityField, config, air);
    REQUIRE(outerValues.outerDrag.weights == &outer.Lod().velocityField.outerDragWeights);
    REQUIRE(cloth_solver::UpdateVelocityFieldAccelerations(outer.state, outer.Lod(), outerValues,
                                                           Vec3(0.0f, 0.0f, 0.0f)));
    const Array<Vec3>& outerForces = outer.Lod().velocityField.forces;
    CHECK(AeroTestSameVec(outerForces[0], AeroTestBits(0x40aaa2f9u, 0x4025dbb6u, 0xc183edcdu)));
    CHECK(AeroTestSameVec(outerForces[1], AeroTestBits(0x407e29b0u, 0x3f8212ffu, 0xc12a1c5fu)));
}

// 점 기반 바람 golden(12.2.5절): double 독립 모사 값이다. k < 1, k가 1로 잘림, α = 0이면 바람 힘
// 0(중력만), 원심력과 합, 정규화 문턱(s² = (double)1e-8f 정확히는 힘 없음, 한 ulp 위는 힘
// 있음)이다.
TEST(ClothAerodynamics_PointWindGolden) {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    REQUIRE(state.x.TryResize(1));
    REQUIRE(state.v.TryResize(1));
    REQUIRE(state.m.TryResize(1));
    REQUIRE(state.invM.TryResize(1));
    REQUIRE(state.normals.TryResize(1));
    state.x[0] = Vec3(1000.3f, -3.7f, 2.2f);
    state.v[0] = Vec3(12.5f, -40.25f, 3.0f);
    state.m[0] = 0.7f;
    state.invM[0] = 1.4285715f;
    state.normals[0] = Vec3(0.6f, 0.0f, 0.8f);
    state.windVelocity = Vec3(450.0f, 120.0f, -35.0f);
    const Vec3 gravity(0.0f, 0.0f, -980.0f);
    const cloth_solver::ClothFictitiousForce none;

    CHECK(!cloth_solver::MakeClothPointWind(state, false).enabled);
    state.windAdaptation = 0.35f;
    cloth_solver::ClothPointWind wind = cloth_solver::MakeClothPointWind(state, true);
    REQUIRE(wind.enabled);
    CHECK(wind.velocity.x == static_cast<double>(450.0f * 25.0f));
    CHECK(AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, gravity, none, wind),
                          AeroTestBits(0x44fe5c88u, 0x4409a1e9u, 0xc48e5fa3u)));

    state.windAdaptation = 5.0f;
    wind = cloth_solver::MakeClothPointWind(state, true);
    CHECK(AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, gravity, none, wind),
                          AeroTestBits(0x462f9600u, 0x453e0401u, 0xc4e84000u)));

    state.windAdaptation = 0.0f;
    wind = cloth_solver::MakeClothPointWind(state, true);
    CHECK(AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, gravity, none, wind),
                          AeroTestBits(0x00000000u, 0x00000000u, 0xc4750000u)));

    state.windAdaptation = 0.35f;
    wind = cloth_solver::MakeClothPointWind(state, true);
    cloth_solver::ClothFictitiousForce fictitious;
    fictitious.enabled = true;
    fictitious.angularVelocity =
        Vec3d(static_cast<double>(0.3f), static_cast<double>(-1.2f), static_cast<double>(2.5f));
    fictitious.center = Vec3(0.3f, 1.1f, -0.6f);
    CHECK(AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, gravity, fictitious, wind),
                          AeroTestBits(0x4617e442u, 0x445e1fddu, 0xc4ed6359u)));

    // 정규화 문턱: v = 0, Δ = (d, 0, 0)이다. d² = (double)1e-8f 정확히인 d는 힘이 없다.
    state.v[0] = Vec3(0.0f, 0.0f, 0.0f);
    state.normals[0] = Vec3(1.0f, 0.0f, 0.0f);
    state.m[0] = 1.0f;
    state.invM[0] = 1.0f;
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    cloth_solver::ClothPointWind boundary;
    boundary.enabled = true;
    boundary.adaptation = 2.0f;
    boundary.velocity = Vec3d(0x1.a36e2e9c62196p-14, 0.0, 0.0);
    REQUIRE(boundary.velocity.x * boundary.velocity.x == static_cast<double>(1.0e-8f));
    CHECK(
        AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, zero, none, boundary), zero));
    boundary.velocity = Vec3d(0x1.a36e2e9c62197p-14, 0.0, 0.0);
    CHECK(AeroTestSameVec(cloth_solver::ClothBaseAcceleration(state, 0, zero, none, boundary),
                          AeroTestBits(0x38d1b717u, 0x00000000u, 0x00000000u)));
}

// 법선 시점(12.2.5절·12.2.8절): Step 안 substep 사이에는 법선을 다시 계산하지 않는다(법선 계산은
// Step 끝뿐이다). delta Step 하나(substep 2)와 delta/2 Step 둘(substep 1 — 그 사이에 법선을 다시
// 계산)은 법선을 쓰지 않는 요소 공기 힘에서는 같은 bit이고(두 길의 차이는 법선 재계산뿐),
// 법선을 쓰는 점 기반 바람에서는 갈린다(첫 substep 뒤 천이 기울어 법선이 바뀐다).
TEST(ClothAerodynamics_NormalsHeldAcrossSubsteps) {
    SystemAllocator allocator;
    Array<Vec3> whole(allocator);
    Array<Vec3> halves(allocator);
    REQUIRE(AeroTestSplitRun(allocator, false, false, whole));
    REQUIRE(AeroTestSplitRun(allocator, false, true, halves));
    REQUIRE(whole.Size() == 4);
    CHECK(whole[2].x > 0.0f);
    CHECK(AeroTestSameSpan(whole.View(), halves.View()));

    Array<Vec3> pointWhole(allocator);
    Array<Vec3> pointHalves(allocator);
    REQUIRE(AeroTestSplitRun(allocator, true, false, pointWhole));
    REQUIRE(AeroTestSplitRun(allocator, true, true, pointHalves));
    REQUIRE(pointWhole.Size() == 4);
    CHECK(pointWhole[2].x > 0.0f);
    CHECK(!AeroTestSameSpan(pointWhole.View(), pointHalves.View()));
}

// frame → state(12.2.1절·12.2.8절): Step은 frame 바람 × 100f·적응 값·끔 표지를 state로 옮기고, 요소
// 힘의 바람은 (천 바람 × 100f) + (frame 바람 × 100f)다. 같은 값을 손으로 넣은 요소 힘(식은
// ElementGolden이 본다)과 bit가 같다 — × 100 빠짐, 칸 복사 빠짐, 두 바람 자리 뒤바뀜이 갈린다.
TEST(ClothAerodynamics_FrameWindReachesState) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(AeroTestSheetCloth(data, allocator));
    data.sharedConfig.subdivisionCount = 1;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AeroTestFrame(bones);
    frame.windVelocity = Vec3(3.0f, -1.5f, -8.2f);
    frame.windAdaptation = 0.35f;
    frame.pointBasedWindDisablesAerodynamics = false;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    auto settings = solver.RuntimeSettings(0);
    REQUIRE(settings);
    ClothRuntimeSettings runtime = settings.Value();
    runtime.windVelocity = Vec3(1.5f, 0.25f, 0.5f);
    runtime.fluidDensity = 1.3f;
    REQUIRE(solver.SetRuntimeSettings(0, runtime));
    REQUIRE(solver.Step(frame));

    const ClothSolverState& state = ClothSolverTestAccess::State(solver);
    CHECK(AeroTestSameVec(state.windVelocity, frame.windVelocity * 100.0f));
    CHECK(state.windAdaptation == 0.35f);
    CHECK(!state.pointBasedWindDisablesAerodynamics);

    const ClothSimMesh mesh(allocator);
    const Vec3 still[4] = {};
    const float inverseMasses[] = {0.0f, 0.0f, 1.0f, 1.0f};
    AeroTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(AeroTestSheet, 4), Span<const Vec3>(still, 4),
                        Span<const float>(inverseMasses, 4),
                        Span<const uint32>(AeroTestSheetIndices, 6), mesh));
    cloth_solver::ClothAirInput air;
    air.fluidDensity = runtime.fluidDensity;
    air.clothWind = runtime.windVelocity;
    air.solverWind = frame.windVelocity * 100.0f;
    const cloth_solver::ClothVelocityFieldValues values =
        cloth_solver::MakeClothVelocityFieldValues(direct.Lod().velocityField, data.config, air);
    REQUIRE(values.enabled);
    REQUIRE(cloth_solver::UpdateVelocityFieldAccelerations(direct.state, direct.Lod(), values,
                                                           Vec3(0.0f, 0.0f, 0.0f)));
    REQUIRE(state.cloths.Size() == 1);
    const Array<Vec3>& forces = state.cloths[0].lods[0].velocityField.forces;
    CHECK(AeroTestSameSpan(forces.View(), direct.Lod().velocityField.forces.View()));
    CHECK(!AeroTestSameVec(forces[0], Vec3(0.0f, 0.0f, 0.0f)));
}

// 고정 입자 v 시점(9.7.4절·12.2.8절): 둘째 substep의 요소 힘은 고정 꼭짓점의 지난 substep 끝
// (p − x) / dt(1 / (1/60f) — 0x426fffff)를 읽는다. 그 substep의 animVelocities(7)나 지난 substep의
// animVelocities(30)로 계산하면 갈린다. 첫 substep은 속도장을 꺼 동적 입자가 그대로 있다.
TEST(ClothAerodynamics_KinematicVelocityTiming) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    data.config.dampingCoefficient = 0.0f;
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
    const ClothSimMesh mesh(allocator);
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 10.0f, 0.0f)};
    const Vec3 still[3] = {};
    const float inverseMasses[] = {0.0f, 1.0f, 1.0f};
    const uint32 triangle[] = {0, 1, 2};
    AeroTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(positions, 3), Span<const Vec3>(still, 3),
                        Span<const float>(inverseMasses, 3), Span<const uint32>(triangle, 3),
                        mesh));
    direct.state.windVelocity = Vec3(0.0f, 0.0f, -500.0f);
    direct.state.interpolatedAnimPositions[0] = Vec3(1.0f, 0.0f, 0.0f);
    direct.state.animVelocities[0] = Vec3(30.0f, 0.0f, 0.0f);
    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    direct.cloth.config = direct.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(direct.state, direct.cloth, direct.Lod(),
                                             AeroTestDelta, 1));
    REQUIRE(direct.state.x[0] == Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(direct.state.x[1] == Vec3(10.0f, 0.0f, 0.0f));
    REQUIRE(direct.state.v[1] == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(platform::BitCast<uint32>(direct.state.v[0].x) == 0x426fffffu);

    data.config.drag = ClothWeightedValue{0.5f, 0.5f};
    data.config.lift = ClothWeightedValue{0.3f, 0.3f};
    direct.state.interpolatedAnimPositions[0] = Vec3(2.0f, 0.0f, 0.0f);
    direct.state.animVelocities[0] = Vec3(7.0f, 0.0f, 0.0f);
    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    direct.cloth.config = direct.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(direct.state, direct.cloth, direct.Lod(),
                                             AeroTestDelta, 1));
    const Vec3& force = direct.Lod().velocityField.forces[0];
    CHECK(AeroTestSameVec(force, AeroTestBits(0xbd61cac0u, 0x00000000u, 0xc05cb631u)));
    CHECK(!AeroTestSameVec(force, AeroTestBits(0xbbd2bd3cu, 0x00000000u, 0xc05c80bcu)));
    CHECK(!AeroTestSameVec(force, AeroTestBits(0xbce1cac0u, 0x00000000u, 0xc05c8d8du)));
}

// 진행(12.2.8절): 세운 천(위 변 고정, 중력 0)에 +x 바람이면 동적 입자가 +x로 간다. 점 기반 바람도
// 같다. 바람이 없으면 그대로이고, 같은 입력 두 번은 같은 bit다.
TEST(ClothAerodynamics_WindPushesSheet) {
    SystemAllocator allocator;
    const Vec3 wind(5.0f, 0.0f, 0.0f);
    const bool models[] = {false, true};
    for (const bool pointBased : models) {
        Array<Vec3> first(allocator);
        Array<Vec3> second(allocator);
        REQUIRE(AeroTestRunSheet(allocator, pointBased, wind, first));
        REQUIRE(AeroTestRunSheet(allocator, pointBased, wind, second));
        REQUIRE(first.Size() == 4);
        CHECK(first[2].x > 0.0f);
        CHECK(first[3].x > 0.0f);
        CHECK(first[0] == AeroTestSheet[0]);
        CHECK(AeroTestSameSpan(first.View(), second.View()));

        Array<Vec3> calm(allocator);
        REQUIRE(AeroTestRunSheet(allocator, pointBased, Vec3(0.0f, 0.0f, 0.0f), calm));
        CHECK(AeroTestSameSpan(calm.View(), Span<const Vec3>(AeroTestSheet, 4)));
    }
}

// 입력 검사(12.2.1절): 바람 성분·적응 값이 NaN·무한이면 delta 0·> 0 모든 Step이 InvalidArgument이고
// 상태가 그대로다.
TEST(ClothAerodynamics_InvalidWind) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(AeroTestSheetCloth(data, allocator));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AeroTestFrame(bones);
    frame.windVelocity = Vec3(5.0f, 0.0f, 0.0f);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    Array<Vec3> before(allocator);
    REQUIRE(before.TryAppend(solver.Positions(0)));

    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    const float deltas[] = {0.0f, AeroTestDelta};
    for (const float delta : deltas) {
        for (uint32 variant = 0; variant < 4; ++variant) {
            ClothSolverFrame bad = frame;
            bad.deltaTime = delta;
            if (variant == 0) {
                bad.windVelocity.x = nan;
            } else if (variant == 1) {
                bad.windVelocity.z = infinity;
            } else if (variant == 2) {
                bad.windAdaptation = nan;
            } else {
                bad.windAdaptation = -infinity;
            }

            CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
        }
    }

    CHECK(AeroTestSameSpan(solver.Positions(0), before.View()));
}

} // namespace cloth_aerodynamics_tests_file
