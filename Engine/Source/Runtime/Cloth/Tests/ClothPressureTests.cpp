#include <Platform/Memory.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3e 시험이다(Docs/Design/ClothSimulation 9.7.6절): 켜짐, map 값(clamp·평균·나눗셈),
// 힘 golden(두 배 넓이·감김 반대 법선·퇴화·고정 삼각형), 공유 꼭짓점의 요소 번호 순 가속도와 적분
// golden(numpy float32 독립 모사), 부호, 진행(닫힌 사면체), 실행 중 변경, 활성 LOD, 결정성.
using namespace rocks;
namespace cloth_pressure_tests_file {

namespace {

constexpr float PressureTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float PressureTestFree = 1000.0f;
constexpr uint32 PressureTestStepCount = 10;
// 사면체 시험 압력이다(cm 단위 Cp = 5).
constexpr float PressureTestInflate = 500.0f;
// 평면 삼각형 (0,0,0)·(10,0,0)·(0,10,0)의 두 배 넓이 × 0.5다.
constexpr float PressureTestHalfDoubleArea = 50.0f;
// 시험이 미리 채우는 가속도 표시 값이다(꺼진 호출이 쓰지 않음을 본다).
const Vec3 PressureTestSentinel(7.0f, 7.0f, 7.0f);
const Vec3 PressureTestFlat[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                 Vec3(0.0f, 10.0f, 0.0f)};
const uint32 PressureTestFlatIndices[] = {0, 1, 2};
// 바깥쪽이 Cross(x_c − x_a, x_b − x_a)가 되도록 감은 닫힌 사면체다(꼭짓점 0 고정).
const Vec3 PressureTestTetra[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                  Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, 0.0f, 10.0f)};
const uint32 PressureTestTetraIndices[] = {0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 3, 2};

Vec3 PressureTestBits(uint32 x, uint32 y, uint32 z) noexcept {
    return Vec3(platform::BitCast<float>(x), platform::BitCast<float>(y),
                platform::BitCast<float>(z));
}

bool PressureTestSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

// 단계 함수 시험용 입자 상태와 LOD 하나다. 앞 offset칸은 원점이다. 보간 위치는 x, 애니 속도는
// 0이다.
struct PressureTestDirect {
    explicit PressureTestDirect(Allocator& allocator) noexcept : state(allocator), lod(allocator) {
    }

    bool Init(Span<const Vec3> positions, Span<const Vec3> velocities,
              Span<const float> inverseMasses, Span<const uint32> triangles,
              uint32 offset) noexcept {
        const usize total = offset + positions.Size();
        if (!state.x.TryResize(total) || !state.v.TryResize(total) || !state.p.TryResize(total) ||
            !state.m.TryResize(total) || !state.invM.TryResize(total) ||
            !state.interpolatedAnimPositions.TryResize(total) ||
            !state.animVelocities.TryResize(total) || !lod.triangles.TryAppend(triangles)) {
            return false;
        }

        for (usize i = 0; i < total; ++i) {
            const bool inLod = i >= offset;
            const Vec3 position = inLod ? positions[i - offset] : Vec3(0.0f, 0.0f, 0.0f);
            const float inverseMass = inLod ? inverseMasses[i - offset] : 1.0f;
            state.x[i] = position;
            state.v[i] = inLod ? velocities[i - offset] : Vec3(0.0f, 0.0f, 0.0f);
            state.p[i] = position;
            state.invM[i] = inverseMass;
            state.m[i] = inverseMass != 0.0f ? 1.0f / inverseMass : 0.0f;
            state.interpolatedAnimPositions[i] = position;
            state.animVelocities[i] = Vec3(0.0f, 0.0f, 0.0f);
        }

        lod.offset = offset;
        lod.count = static_cast<uint32>(positions.Size());
        return true;
    }

    ClothSolverState state;
    ClothSolverLod lod;
};

// 압력만 켠 속도장 값으로 가속도를 계산한다(공기 계수 0 — 9.7절 시험은 공기역학을 보지 않는다).
bool PressureTestUpdate(PressureTestDirect& direct, const ClothWeightedValue& pressure,
                        const Vec3& gravity) noexcept {
    ClothConfig config;
    config.drag = ClothWeightedValue{0.0f, 0.0f};
    config.lift = ClothWeightedValue{0.0f, 0.0f};
    config.pressure = pressure;
    const cloth_solver::ClothVelocityFieldValues values =
        cloth_solver::MakeClothVelocityFieldValues(direct.lod.velocityField, config,
                                                   cloth_solver::ClothAirInput{});
    return cloth_solver::UpdateVelocityFieldAccelerations(direct.state, direct.lod, values,
                                                          gravity);
}

bool PressureTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                        Span<const float> values) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    return static_cast<bool>(weights.Value()->values.TryAppend(values));
}

// 평면 삼각형 하나(모두 동적, 정지)의 요소 힘이다. map이 있으면 BuildLodVelocityField로 만든다.
Vec3 PressureTestFlatForce(Allocator& allocator, const ClothWeightedValue& pressure,
                           Span<const float> map, bool& outEnabled) noexcept {
    const Vec3 still[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f};
    PressureTestDirect direct(allocator);
    ClothSimMesh mesh(allocator);
    outEnabled = false;
    if (!direct.Init(Span<const Vec3>(PressureTestFlat, 3), Span<const Vec3>(still, 3),
                     Span<const float>(inverseMasses, 3),
                     Span<const uint32>(PressureTestFlatIndices, 3), 0) ||
        (map.Size() != 0 &&
         !PressureTestAddMap(mesh, allocator, ClothWeightTarget::Pressure, map)) ||
        !cloth_solver::BuildLodVelocityField(direct.lod, mesh)) {
        return PressureTestSentinel;
    }

    outEnabled = PressureTestUpdate(direct, pressure, Vec3(0.0f, 0.0f, 0.0f));
    return direct.lod.velocityField.forces[0];
}

// 구속·감쇠를 끈 천 설정이다(압력과 고정만 남는다).
void PressureTestForceOnly(ClothConfig& config) noexcept {
    config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    config.animDriveStiffness = ClothWeightedValue{0.0f, 0.0f};
    config.dampingCoefficient = 0.0f;
}

// 사면체 LOD를 더한다(꼭짓점 0 고정, 천 본 0 하나). pressureMap이 비어 있지 않으면 Pressure
// map이다.
bool PressureTestAddTetraLod(ClothingData& data, Allocator& allocator,
                             Span<const float> pressureMap) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(PressureTestTetra, 4)) ||
        !mesh.indices.TryAppend(Span<const uint32>(PressureTestTetraIndices, 12))) {
        return false;
    }

    for (usize i = 0; i < 4; ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    const float maxDistances[] = {0.0f, PressureTestFree, PressureTestFree, PressureTestFree};
    if (!PressureTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance,
                            Span<const float>(maxDistances, 4))) {
        return false;
    }

    return pressureMap.Size() == 0 ||
           PressureTestAddMap(mesh, allocator, ClothWeightTarget::Pressure, pressureMap);
}

bool PressureTestTetraCloth(ClothingData& data, Allocator& allocator, float pressure) noexcept {
    PressureTestForceOnly(data.config);
    data.config.pressure = ClothWeightedValue{pressure, pressure};
    return data.usedBoneIndices.TryPushBack(0) &&
           PressureTestAddTetraLod(data, allocator, Span<const float>());
}

ClothSolverFrame PressureTestFrame(Span<const Mat4> bones) noexcept {
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = PressureTestDelta;
    frame.boneMatrices = bones;
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

// 사면체 부피의 6배다(바깥 감김이면 양수).
float PressureTestVolume(Span<const Vec3> x) noexcept {
    return Dot(x[1] - x[0], Cross(x[2] - x[0], x[3] - x[0]));
}

bool PressureTestSame(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (!PressureTestSameVec(a[i], b[i])) {
            return false;
        }
    }

    return true;
}

// 위치 네 개를 복사해 둔다(solver 결과 비교용).
struct PressureTestSnapshot {
    void Take(const ClothSolver& solver) noexcept {
        for (usize i = 0; i < 4; ++i) {
            positions[i] = solver.Positions(0)[i];
        }
    }

    Span<const Vec3> View() const noexcept {
        return Span<const Vec3>(positions, 4);
    }

    Vec3 positions[4];
};

} // namespace

// 켜짐은 low′ ≠ 0 ∨ low′ + range ≠ 0이다(9.7.1절). (0, 0)이면 거짓이고 가속도를 쓰지 않는다. UE
// 기본 (0, 1)·(0.5, 0.5)·(−1, −1)·(1, −1)·NaN은 켜진다. 켜지면 동적 입자 가속도는 중력에서
// 시작한다.
TEST(ClothPressure_Enable) {
    SystemAllocator allocator;
    const Vec3 still[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f};
    PressureTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(PressureTestFlat, 3), Span<const Vec3>(still, 3),
                        Span<const float>(inverseMasses, 3),
                        Span<const uint32>(PressureTestFlatIndices, 3), 0));
    ClothSimMesh mesh(allocator);
    REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
    REQUIRE(direct.lod.velocityField.forces.Size() == 1);
    REQUIRE(direct.lod.velocityField.accelerations.Size() == 3);
    CHECK(direct.lod.velocityField.pressureWeights.Size() == 0);
    const Vec3 gravity(0.25f, -0.5f, -980.0f);
    for (Vec3& acceleration : direct.lod.velocityField.accelerations) {
        acceleration = PressureTestSentinel;
    }

    CHECK(!PressureTestUpdate(direct, ClothWeightedValue{0.0f, 0.0f}, gravity));
    CHECK(PressureTestSameVec(direct.lod.velocityField.accelerations[0], PressureTestSentinel));

    const float nan = platform::PlatformMath::QuietNaN<float>();
    const ClothWeightedValue enabled[] = {
        ClothWeightedValue{0.0f, 1.0f}, ClothWeightedValue{0.5f, 0.5f},
        ClothWeightedValue{-1.0f, -1.0f}, ClothWeightedValue{1.0f, -1.0f},
        ClothWeightedValue{nan, 0.0f}};
    for (const ClothWeightedValue& pressure : enabled) {
        direct.lod.velocityField.accelerations[0] = PressureTestSentinel;
        CHECK(PressureTestUpdate(direct, pressure, gravity));
    }

    // map 없는 (0, 1)은 Cp = 0이라 힘이 0이고 가속도는 중력 그대로다.
    CHECK(PressureTestUpdate(direct, ClothWeightedValue{0.0f, 1.0f}, gravity));
    for (const Vec3& acceleration : direct.lod.velocityField.accelerations) {
        CHECK(PressureTestSameVec(acceleration, gravity));
    }
}

// map 값(9.7.2절): 요소 w_t = ((c(a) + c(b)) + c(c)) / 3(NaN → 1, 음수 → 0, 2 → 1)이고 역수 곱·다른
// 합 순서와 갈린다. 길이 다른 map은 없음이다. Cp는 값/100(역수 곱과 다른 bit), |range| ≤ 1e-4면
// low′, 아니면 low′ + range × w다.
TEST(ClothPressure_MapValues) {
    SystemAllocator allocator;
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f),
                              Vec3(1.0f, 1.0f, 0.0f), Vec3(1.0f, 0.0f, 1.0f)};
    const Vec3 still[6] = {};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    const uint32 triangles[] = {0, 1, 2, 3, 4, 5};
    const float map[] = {nan, -1.0f, 2.0f, 0.225f, 0.3f, 0.874f};
    {
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(positions, 6), Span<const Vec3>(still, 6),
                            Span<const float>(inverseMasses, 6), Span<const uint32>(triangles, 6),
                            0));
        ClothSimMesh mesh(allocator);
        REQUIRE(PressureTestAddMap(mesh, allocator, ClothWeightTarget::Pressure,
                                   Span<const float>(map, 6)));
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        const Array<float>& weights = direct.lod.velocityField.pressureWeights;
        REQUIRE(weights.Size() == 2);
        CHECK(weights[0] == 2.0f / 3.0f);
        // numpy float32: ((0.225 + 0.3) + 0.874) / 3이다. 역수 곱은 0x1.dd867cp-2, 다른 합 순서는
        // 0x1.dd867ep-2다.
        CHECK(platform::BitCast<uint32>(weights[1]) == 0x3eeec33du);
        const float sum = (0.225f + 0.3f) + 0.874f;
        const float otherSum = 0.225f + (0.3f + 0.874f);
        CHECK(platform::BitCast<uint32>(sum * (1.0f / 3.0f)) !=
              platform::BitCast<uint32>(weights[1]));
        CHECK(platform::BitCast<uint32>(otherSum / 3.0f) != platform::BitCast<uint32>(weights[1]));
    }

    {
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(positions, 6), Span<const Vec3>(still, 6),
                            Span<const float>(inverseMasses, 6), Span<const uint32>(triangles, 6),
                            0));
        ClothSimMesh mesh(allocator);
        REQUIRE(PressureTestAddMap(mesh, allocator, ClothWeightTarget::Pressure,
                                   Span<const float>(map, 5)));
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        CHECK(direct.lod.velocityField.pressureWeights.Size() == 0);
        CHECK(direct.lod.velocityField.forces.Size() == 2);
        CHECK(direct.lod.velocityField.accelerations.Size() == 6);
    }

    // 평면 삼각형 법선은 −z, 두 배 넓이 × 0.5 = 50이라 힘 z = −(50 × Cp)다.
    const float flatMap[] = {0.2f, 0.9f, 0.35f};
    const Span<const float> noMap;
    bool enabled = false;
    const float divided = 23.0f / 100.0f;
    CHECK(platform::BitCast<uint32>(divided) == 0x3e6b851fu);
    CHECK(platform::BitCast<uint32>(divided) != platform::BitCast<uint32>(23.0f * 0.01f));
    const Vec3 valueForce =
        PressureTestFlatForce(allocator, ClothWeightedValue{23.0f, 23.0f}, noMap, enabled);
    CHECK(enabled);
    CHECK(
        PressureTestSameVec(valueForce, Vec3(0.0f, 0.0f, -(PressureTestHalfDoubleArea * divided))));

    // |range| = 0.01005 − 0.01 ≤ 1e-4면 map이 있어도 low′다.
    const Vec3 smallRange = PressureTestFlatForce(allocator, ClothWeightedValue{1.0f, 1.005f},
                                                  Span<const float>(flatMap, 3), enabled);
    CHECK(PressureTestSameVec(smallRange,
                              Vec3(0.0f, 0.0f, -(PressureTestHalfDoubleArea * (1.0f / 100.0f)))));

    // HasWeightMap 경계: (0, 0.01)은 range = 1e-4f 정확히라 쓰지 않고(Cp = 0), (0, 0.0100001)은
    // 쓴다.
    const float flatOnes[] = {1.0f, 1.0f, 1.0f};
    const Vec3 atThreshold = PressureTestFlatForce(allocator, ClothWeightedValue{0.0f, 0.01f},
                                                   Span<const float>(flatOnes, 3), enabled);
    CHECK(enabled);
    // 공기 항 +0에 압력 항 (0, 0, −0)을 더해 z는 +0이다(UE 식과 같은 합).
    CHECK(PressureTestSameVec(atThreshold, Vec3(0.0f, 0.0f, 0.0f)));
    const float overHigh = 0.0100001f;
    const Vec3 overThreshold = PressureTestFlatForce(allocator, ClothWeightedValue{0.0f, overHigh},
                                                     Span<const float>(flatOnes, 3), enabled);
    CHECK(PressureTestSameVec(overThreshold, Vec3(0.0f, 0.0f,
                                                  -(PressureTestHalfDoubleArea *
                                                    (0.0f + (overHigh / 100.0f - 0.0f) * 1.0f)))));

    // map 쓰기: Cp = low′ + range × w, w = ((0.2 + 0.9) + 0.35) / 3이다.
    const float low = 23.0f / 100.0f;
    const float range = -5.0f / 100.0f - low;
    const float weight = ((0.0f + 0.2f) + 0.9f + 0.35f) / 3.0f;
    const Vec3 mapped = PressureTestFlatForce(allocator, ClothWeightedValue{23.0f, -5.0f},
                                              Span<const float>(flatMap, 3), enabled);
    CHECK(PressureTestSameVec(
        mapped, Vec3(0.0f, 0.0f, -(PressureTestHalfDoubleArea * (low + range * weight)))));
}

// 힘 golden(9.7.3절): 평면 삼각형 법선은 Cross(x_c − x_a, x_b − x_a) = −z(감김 반대), 압력 부호가
// 방향을 바꾼다. 비스듬한 삼각형은 numpy float32 golden이다. 퇴화(|N|² < 1e-4)는 힘 0이고 고정
// 입자만의 삼각형도 요소지만 고정 꼭짓점 가속도 칸은 0이다(외력은 동적 입자만 — 개정 85).
TEST(ClothPressure_ForceGolden) {
    SystemAllocator allocator;
    const Span<const float> noMap;
    bool enabled = false;
    const Vec3 positive =
        PressureTestFlatForce(allocator, ClothWeightedValue{250.0f, 250.0f}, noMap, enabled);
    CHECK(PressureTestSameVec(positive, Vec3(0.0f, 0.0f, -125.0f)));
    const Vec3 negative =
        PressureTestFlatForce(allocator, ClothWeightedValue{-250.0f, -250.0f}, noMap, enabled);
    CHECK(PressureTestSameVec(negative, Vec3(0.0f, 0.0f, 125.0f)));

    const Vec3 skew[] = {Vec3(1.5f, -2.25f, 3.0f), Vec3(9.75f, 4.5f, -1.0f),
                         Vec3(-3.0f, 6.5f, 2.75f)};
    const Vec3 still[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f};
    {
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(skew, 3), Span<const Vec3>(still, 3),
                            Span<const float>(inverseMasses, 3),
                            Span<const uint32>(PressureTestFlatIndices, 3), 0));
        ClothSimMesh mesh(allocator);
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        REQUIRE(
            PressureTestUpdate(direct, ClothWeightedValue{37.3f, 37.3f}, Vec3(0.0f, 0.0f, 0.0f)));
        // numpy float32 (-0x1.8d9e34p+2, -0x1.deee96p+1, -0x1.320be6p+4)다.
        CHECK(PressureTestSameVec(direct.lod.velocityField.forces[0],
                                  PressureTestBits(0xc0c6cf1au, 0xc06f774bu, 0xc19905f3u)));
    }

    // 정규화는 N / 넓이 성분 나눗셈이다. C = (-5, 3, 2.75)면 역수 곱(…94·…1b·…6f)과 갈린다.
    {
        const Vec3 divided[] = {skew[0], skew[1], Vec3(-5.0f, 3.0f, 2.75f)};
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(divided, 3), Span<const Vec3>(still, 3),
                            Span<const float>(inverseMasses, 3),
                            Span<const uint32>(PressureTestFlatIndices, 3), 0));
        ClothSimMesh mesh(allocator);
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        REQUIRE(
            PressureTestUpdate(direct, ClothWeightedValue{37.3f, 37.3f}, Vec3(0.0f, 0.0f, 0.0f)));
        CHECK(PressureTestSameVec(direct.lod.velocityField.forces[0],
                                  PressureTestBits(0xc0668395u, 0xc0a77a1cu, 0xc1821570u)));
    }

    // SafeNormalize 경계: 평면 삼각형 (0,0,0)·(1,0,0)·(0,b,0)의 |N|² = b²다. b = 0.01f면 b² =
    // 1e-4f 정확히라 strict < 가 아니어서 힘이 있고(numpy float32 z = -0x1.999998p-7), 한 ulp
    // 아래면 0이다.
    const float boundaryEdges[] = {platform::BitCast<float>(0x3c23d70au),
                                   platform::BitCast<float>(0x3c23d709u)};
    for (usize index = 0; index < 2; ++index) {
        const float edge = boundaryEdges[index];
        const Vec3 boundary[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                 Vec3(0.0f, edge, 0.0f)};
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(boundary, 3), Span<const Vec3>(still, 3),
                            Span<const float>(inverseMasses, 3),
                            Span<const uint32>(PressureTestFlatIndices, 3), 0));
        ClothSimMesh mesh(allocator);
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        REQUIRE(
            PressureTestUpdate(direct, ClothWeightedValue{250.0f, 250.0f}, Vec3(0.0f, 0.0f, 0.0f)));
        const Vec3 expected = index == 0 ? PressureTestBits(0x00000000u, 0x00000000u, 0xbc4cccccu)
                                         : Vec3(0.0f, 0.0f, 0.0f);
        CHECK(PressureTestSameVec(direct.lod.velocityField.forces[0], expected));
    }

    const Vec3 collinear[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(2.0f, 0.0f, 0.0f)};
    const Vec3 tiny[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.005f, 0.0f, 0.0f),
                         Vec3(0.0f, 0.005f, 0.0f)};
    const Vec3* const degenerates[] = {collinear, tiny};
    for (const Vec3* shape : degenerates) {
        PressureTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(shape, 3), Span<const Vec3>(still, 3),
                            Span<const float>(inverseMasses, 3),
                            Span<const uint32>(PressureTestFlatIndices, 3), 0));
        ClothSimMesh mesh(allocator);
        REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
        REQUIRE(
            PressureTestUpdate(direct, ClothWeightedValue{250.0f, 250.0f}, Vec3(0.0f, 0.0f, 0.0f)));
        CHECK(PressureTestSameVec(direct.lod.velocityField.forces[0], Vec3(0.0f, 0.0f, 0.0f)));
    }

    // 꼭짓점 0·1·2 고정, 3 동적이다. 요소 0(고정만)도 힘을 계산하지만 받는 입자가 없다.
    const Vec3 mixed[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f),
                          Vec3(10.0f, 10.0f, 0.0f)};
    const Vec3 mixedStill[4] = {};
    const float mixedInverseMasses[] = {0.0f, 0.0f, 0.0f, 1.0f};
    const uint32 mixedTriangles[] = {0, 1, 2, 1, 3, 2};
    PressureTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(mixed, 4), Span<const Vec3>(mixedStill, 4),
                        Span<const float>(mixedInverseMasses, 4),
                        Span<const uint32>(mixedTriangles, 6), 0));
    ClothSimMesh mesh(allocator);
    REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));
    const Vec3 gravity(0.0f, 0.0f, -980.0f);
    REQUIRE(PressureTestUpdate(direct, ClothWeightedValue{250.0f, 250.0f}, gravity));
    CHECK(PressureTestSameVec(direct.lod.velocityField.forces[0], Vec3(0.0f, 0.0f, -125.0f)));
    for (usize i = 0; i < 3; ++i) {
        CHECK(
            PressureTestSameVec(direct.lod.velocityField.accelerations[i], Vec3(0.0f, 0.0f, 0.0f)));
    }

    CHECK(PressureTestSameVec(direct.lod.velocityField.accelerations[3],
                              gravity + 1.0f * direct.lod.velocityField.forces[1]));
}

// 공유 꼭짓점(9.7.4절): 꼭짓점 2는 요소 0·1·2, 3은 1·2, 1은 0·1에 속한다. 가속도 = g + 요소 번호 순
// invM × F(numpy float32 golden — 거꾸로 더한 값과 갈린다), 고정 꼭짓점 0의 칸은 0이다(외력은 동적
// 입자만 — 개정 85). 적분은 v += a × dt, x += v × dt다(감쇠 0). LOD offset 2, 압력 (23, −5.3)과
// map으로 Cp가 요소마다 다르다.
TEST(ClothPressure_SharedGolden) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 10.0f, 0.0f), Vec3(7.0f, 8.0f, 5.0f)};
    const Vec3 velocities[] = {Vec3(0.5f, -0.25f, 1.0f), Vec3(-1.5f, 2.0f, 0.75f),
                               Vec3(0.3f, 0.6f, -0.9f), Vec3(2.5f, -1.25f, 0.125f)};
    const float inverseMasses[] = {0.0f, 0.7f, 1.3f, 0.6f};
    const uint32 triangles[] = {0, 1, 2, 1, 3, 2, 2, 3, 0};
    const float map[] = {0.2f, 0.9f, 0.35f, 0.6f};
    constexpr uint32 Offset = 2;
    PressureTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(positions, 4), Span<const Vec3>(velocities, 4),
                        Span<const float>(inverseMasses, 4), Span<const uint32>(triangles, 9),
                        Offset));
    ClothSimMesh mesh(allocator);
    REQUIRE(PressureTestAddMap(mesh, allocator, ClothWeightTarget::Pressure,
                               Span<const float>(map, 4)));
    REQUIRE(cloth_solver::BuildLodVelocityField(direct.lod, mesh));

    ClothingData data(allocator);
    data.config.pressure = ClothWeightedValue{23.0f, -5.3f};
    // 공기역학(12.2절)은 끈다(이 golden은 압력 힘만 모사한다).
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.config.dampingCoefficient = 0.0f;
    data.config.localDampingCoefficient = 0.0f;
    ClothSolverCloth cloth(allocator);
    cloth.data = &data;
    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    cloth.config = data.config;
    cloth.gravity = Vec3(0.25f, -0.5f, -980.0f);
    REQUIRE(
        cloth_solver::AdvanceOneTimeStep(direct.state, cloth, direct.lod, PressureTestDelta, 1));

    const Array<Vec3>& forces = direct.lod.velocityField.forces;
    REQUIRE(forces.Size() == 3);
    // numpy float32: (0, 0, -0x1.2a4b1ap+2), (0x1.6317e8p+0, 0x1.6317e8p+0, -0x1.6317e8p+0),
    // (-0x1.84da76p+1, 0, 0x1.103286p+2)다.
    CHECK(PressureTestSameVec(forces[0], PressureTestBits(0x00000000u, 0x00000000u, 0xc095258du)));
    CHECK(PressureTestSameVec(forces[1], PressureTestBits(0x3fb18bf4u, 0x3fb18bf4u, 0xbfb18bf4u)));
    CHECK(PressureTestSameVec(forces[2], PressureTestBits(0xc0426d3bu, 0x00000000u, 0x40881943u)));

    const Array<Vec3>& accelerations = direct.lod.velocityField.accelerations;
    CHECK(PressureTestSameVec(accelerations[0], Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(PressureTestSameVec(accelerations[1],
                              PressureTestBits(0x3f9c485eu, 0x3ef12178u, 0xc4760ef2u)));
    CHECK(PressureTestSameVec(accelerations[2],
                              PressureTestBits(0xbff2b2dcu, 0x3fa6cf89u, 0xc4759555u)));
    CHECK(PressureTestSameVec(accelerations[3],
                              PressureTestBits(0xbf3d916au, 0x3eaa1cb2u, 0xc47491f2u)));
    Vec3 reversed = cloth.gravity;
    for (usize element = 3; element > 0; --element) {
        reversed += inverseMasses[2] * forces[element - 1];
    }

    CHECK(!PressureTestSameVec(reversed, accelerations[2]));

    // numpy float32 적분 결과다(x1 = x0 + (v0 + a × dt) × dt).
    const ClothSolverState& state = direct.state;
    CHECK(PressureTestSameVec(state.x[Offset], positions[0]));
    CHECK(PressureTestSameVec(state.x[Offset + 1],
                              PressureTestBits(0x411f9afdu, 0x3d0911b6u, 0xbe859474u)));
    CHECK(PressureTestSameVec(state.x[Offset + 2],
                              PressureTestBits(0x3b9294d9u, 0x41202a71u, 0xbe9363bfu)));
    CHECK(PressureTestSameVec(state.x[Offset + 3],
                              PressureTestBits(0x40e153a6u, 0x40ff5617u, 0x40975eefu)));
}

// 진행(9.7.6절): 중력 0에서 압력 0이면 사면체가 그대로이고, 실행 중 압력을 켜면 다음 Step부터
// 부피가 는다(고정 꼭짓점 0은 그대로). 음수 압력은 부피를 줄인다. 같은 입력은 같은 bit다.
TEST(ClothPressure_Progress) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = PressureTestFrame(Span<const Mat4>(bones, 1));
    ClothingData data(allocator);
    REQUIRE(PressureTestTetraCloth(data, allocator, 0.0f));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < PressureTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    CHECK(PressureTestSame(solver.Positions(0), Span<const Vec3>(PressureTestTetra, 4)));
    const float startVolume = PressureTestVolume(Span<const Vec3>(PressureTestTetra, 4));
    CHECK(startVolume > 0.0f);

    ClothRuntimeSettings runtime = solver.RuntimeSettings(0).Value();
    runtime.pressure = ClothWeightedValue{PressureTestInflate, PressureTestInflate};
    REQUIRE(solver.SetRuntimeSettings(0, runtime));
    REQUIRE(solver.Step(frame));
    CHECK(PressureTestVolume(solver.Positions(0)) > startVolume);
    for (uint32 step = 1; step < PressureTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    const float inflated = PressureTestVolume(solver.Positions(0));
    CHECK(inflated > startVolume);
    CHECK(PressureTestSameVec(solver.Positions(0)[0], PressureTestTetra[0]));

    ClothingData deflating(allocator);
    REQUIRE(PressureTestTetraCloth(deflating, allocator, -PressureTestInflate));
    ClothSolver shrinking(allocator);
    REQUIRE(shrinking.AddCloth(deflating, frame));
    REQUIRE(shrinking.SetActiveLod(0, 0));
    REQUIRE(shrinking.Step(frame));
    CHECK(PressureTestVolume(shrinking.Positions(0)) < startVolume);

    PressureTestSnapshot results[2];
    for (usize run = 0; run < 2; ++run) {
        ClothingData repeated(allocator);
        REQUIRE(PressureTestTetraCloth(repeated, allocator, PressureTestInflate));
        ClothSolver again(allocator);
        REQUIRE(again.AddCloth(repeated, frame));
        REQUIRE(again.SetActiveLod(0, 0));
        for (uint32 step = 0; step < PressureTestStepCount; ++step) {
            REQUIRE(again.Step(frame));
        }

        results[run].Take(again);
    }

    CHECK(PressureTestSame(results[0].View(), results[1].View()));
}

// 활성 LOD·전환(9.7.6절): map은 LOD 1에만 있다. 압력 (0, 500)으로 LOD 0을 돌리면 Cp = 0이라
// 그대로다. 같은 Step에 압력을 (0, 250)으로 바꾸고 LOD 1로 바꾸면 그 Step부터 LOD 1의 요소·w_t와
// 바뀐 값을 쓴다: 처음부터 LOD 1·(0, 250)인 solver의 첫 Step과 같은 bit이고 부피가 는다.
TEST(ClothPressure_ActiveLodSwitch) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = PressureTestFrame(Span<const Mat4>(bones, 1));
    const float ones[] = {1.0f, 1.0f, 1.0f, 1.0f};
    const ClothWeightedValue switched{0.0f, PressureTestInflate * 0.5f};
    ClothingData data(allocator);
    PressureTestForceOnly(data.config);
    data.config.pressure = ClothWeightedValue{0.0f, PressureTestInflate};
    REQUIRE(data.usedBoneIndices.TryPushBack(0));
    REQUIRE(PressureTestAddTetraLod(data, allocator, Span<const float>()));
    REQUIRE(PressureTestAddTetraLod(data, allocator, Span<const float>(ones, 4)));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < PressureTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    CHECK(PressureTestSame(solver.Positions(0), Span<const Vec3>(PressureTestTetra, 4)));
    ClothRuntimeSettings runtime = solver.RuntimeSettings(0).Value();
    runtime.pressure = switched;
    REQUIRE(solver.SetRuntimeSettings(0, runtime));
    REQUIRE(solver.SetActiveLod(0, 1));
    REQUIRE(solver.Step(frame));

    ClothingData fresh(allocator);
    PressureTestForceOnly(fresh.config);
    fresh.config.pressure = switched;
    REQUIRE(fresh.usedBoneIndices.TryPushBack(0));
    REQUIRE(PressureTestAddTetraLod(fresh, allocator, Span<const float>()));
    REQUIRE(PressureTestAddTetraLod(fresh, allocator, Span<const float>(ones, 4)));
    ClothSolver reference(allocator);
    REQUIRE(reference.AddCloth(fresh, frame));
    REQUIRE(reference.SetActiveLod(0, 1));
    REQUIRE(reference.Step(frame));

    CHECK(PressureTestSame(solver.Positions(0), reference.Positions(0)));
    const float startVolume = PressureTestVolume(Span<const Vec3>(PressureTestTetra, 4));
    CHECK(PressureTestVolume(solver.Positions(0)) > startVolume);
}

} // namespace cloth_pressure_tests_file
