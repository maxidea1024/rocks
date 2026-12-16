#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3d 시험이다(Docs/Design/ClothSimulation 9.6.9절): 켜짐, 입자 표, tether·최대 거리·
// backstop·anim drive golden(대안 판별 포함), 보간 입력, frame 검사, 실행 중 변경과 tether 배율의
// meshScale 규칙, 순서, 활성 LOD, 진행.
using namespace rocks;
namespace cloth_attach_tests_file {

namespace {

constexpr float AttachTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float AttachTestFree = 1000.0f;
// 삼각형 변 길이이자 tether 기준 길이다.
constexpr float AttachTestEdge = 10.0f;
constexpr uint32 AttachTestStepCount = 10;
constexpr float AttachTestTolerance = 1.0e-4f;
// 단계 함수 시험에서 끝 애니 위치를 보간 위치와 다르게 두는 값이다(보간 입력을 쓰는지 가린다).
const Vec3 AttachTestDecoy(100.0f, -100.0f, 100.0f);
const Vec3 AttachTestTriangle[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(AttachTestEdge, 0.0f, 0.0f),
                                   Vec3(0.0f, AttachTestEdge, 0.0f)};
const uint32 AttachTestTriangleIndices[] = {0, 1, 2};

// 단계 함수 시험용 입자 상태와 LOD 하나다. 앞 offset칸은 원점이다. 보간 위치는 positions, 끝 애니
// 위치는 positions + decoy, 보간 법선은 +z, 끝 애니 법선은 +x, 애니 속도는 0이다.
struct AttachTestDirect {
    explicit AttachTestDirect(Allocator& allocator) noexcept : state(allocator), lod(allocator) {
    }

    bool Init(Span<const Vec3> positions, uint32 offset) noexcept {
        const usize total = offset + positions.Size();
        if (!state.x.TryResize(total) || !state.v.TryResize(total) || !state.p.TryResize(total) ||
            !state.invM.TryResize(total) || !state.animPositions.TryResize(total) ||
            !state.animNormals.TryResize(total) ||
            !state.interpolatedAnimPositions.TryResize(total) ||
            !state.interpolatedAnimNormals.TryResize(total) ||
            !state.animVelocities.TryResize(total)) {
            return false;
        }

        for (usize i = 0; i < total; ++i) {
            const Vec3 position = i < offset ? Vec3(0.0f, 0.0f, 0.0f) : positions[i - offset];
            state.x[i] = position;
            state.v[i] = Vec3(0.0f, 0.0f, 0.0f);
            state.p[i] = position;
            state.invM[i] = 1.0f;
            state.animPositions[i] = position + AttachTestDecoy;
            state.animNormals[i] = Vec3(1.0f, 0.0f, 0.0f);
            state.interpolatedAnimPositions[i] = position;
            state.interpolatedAnimNormals[i] = Vec3(0.0f, 0.0f, 1.0f);
            state.animVelocities[i] = Vec3(0.0f, 0.0f, 0.0f);
        }

        lod.offset = offset;
        lod.count = static_cast<uint32>(positions.Size());
        return true;
    }

    ClothSolverState state;
    ClothSolverLod lod;
};

bool AttachTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                      Span<const float> values) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    return static_cast<bool>(weights.Value()->values.TryAppend(values));
}

bool AttachTestAddTether(ClothTethers& tethers, int32 start, int32 end, float length) noexcept {
    ClothTether tether;
    tether.kinematicIndex = start;
    tether.dynamicIndex = end;
    tether.referenceLength = length;
    return static_cast<bool>(tethers.tethers.TryPushBack(tether));
}

// tether 외 구속(가장자리·굽힘·면적)과 감쇠를 끈 천 설정이다.
void AttachTestAttachOnly(ClothConfig& config) noexcept {
    config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.dampingCoefficient = 0.0f;
}

// 꼭짓점 0 고정·1·2 동적(MaxDistance free)인 삼각형 LOD를 더한다. 법선 +z, 천 본 0 하나다.
// withTethers면 geodesic tether 0 → 1, 0 → 2(기준 길이 = 변 길이)를 넣는다.
bool AttachTestAddLod(ClothingData& data, Allocator& allocator, float free,
                      bool withTethers) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(Span<const Vec3>(AttachTestTriangle, 3)) ||
        !mesh.indices.TryAppend(Span<const uint32>(AttachTestTriangleIndices, 3))) {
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

    if (withTethers && (!AttachTestAddTether(mesh.geodesicTethers, 0, 1, AttachTestEdge) ||
                        !AttachTestAddTether(mesh.geodesicTethers, 0, 2, AttachTestEdge) ||
                        !mesh.geodesicTethers.batchStarts.TryPushBack(0))) {
        return false;
    }

    const float maxDistances[] = {0.0f, free, free};
    return AttachTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance,
                            Span<const float>(maxDistances, 3));
}

bool AttachTestCloth(ClothingData& data, Allocator& allocator, float free,
                     bool withTethers) noexcept {
    AttachTestAttachOnly(data.config);
    return data.usedBoneIndices.TryPushBack(0) &&
           AttachTestAddLod(data, allocator, free, withTethers);
}

ClothSolverFrame AttachTestFrame(Span<const Mat4> bones) noexcept {
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = AttachTestDelta;
    frame.boneMatrices = bones;
    return frame;
}

bool AttachTestSame(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (!(a[i] == b[i])) {
            return false;
        }
    }

    return true;
}

bool AttachTestNear(float actual, float expected, float tolerance) noexcept {
    const float difference = actual - expected;
    return (difference < 0.0f ? -difference : difference) <= tolerance;
}

bool AttachTestNearVec(const Vec3& actual, const Vec3& expected, float tolerance) noexcept {
    return AttachTestNear(actual.x, expected.x, tolerance) &&
           AttachTestNear(actual.y, expected.y, tolerance) &&
           AttachTestNear(actual.z, expected.z, tolerance);
}

float AttachTestDistance(const ClothSolver& solver, usize a, usize b) noexcept {
    const Span<const Vec3> positions = solver.Positions(0);
    return (positions[a] - positions[b]).Length();
}

// 위치 세 개를 복사해 둔다(solver 결과 비교용).
struct AttachTestSnapshot {
    void Take(const ClothSolver& solver) noexcept {
        for (usize i = 0; i < 3; ++i) {
            positions[i] = solver.Positions(0)[i];
        }
    }

    Span<const Vec3> View() const noexcept {
        return Span<const Vec3>(positions, 3);
    }

    Vec3 positions[3];
};

} // namespace

// 기본 설정(tether 강성 1·1, anim drive 강성 0·1)이면 tether·anim drive가 켜지고 map 없는 최대
// 거리·backstop은 꺼진다. 강성 0·0이면 배율·감쇠가 있어도 끈다. 길이 다른 map·한쪽 backstop map은
// 없음이다. geodesic·euclidean 목록을 고른다.
TEST(ClothAttach_Enable) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    auto added = data.lods.TryEmplaceBack(allocator);
    REQUIRE(added);
    ClothSimMesh& mesh = added.Value()->simMesh;
    constexpr uint32 Count = 3;
    const float weights[] = {0.0f, 0.5f, 1.0f};
    const float shortWeights[] = {0.0f, 0.5f};

    {
        ClothSolverLod lod(allocator);
        lod.count = Count;
        REQUIRE(cloth_solver::BuildLodAttachments(lod, data.config, mesh));
        CHECK(lod.tethers.enabled);
        CHECK(lod.tethers.tethers == &mesh.geodesicTethers);
        CHECK(lod.animDrive.enabled);
        CHECK(!lod.maxDistance.enabled);
        CHECK(!lod.backstop.enabled);
    }

    {
        ClothConfig config = data.config;
        config.useGeodesicDistance = false;
        ClothSolverLod lod(allocator);
        lod.count = Count;
        REQUIRE(cloth_solver::BuildLodAttachments(lod, config, mesh));
        CHECK(lod.tethers.tethers == &mesh.euclideanTethers);
    }

    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::TetherScale,
                             Span<const float>(weights, Count)));
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::AnimDriveDamping,
                             Span<const float>(weights, Count)));
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance,
                             Span<const float>(shortWeights, 2)));
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::BackstopRadius,
                             Span<const float>(weights, Count)));
    {
        ClothConfig config = data.config;
        config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
        config.animDriveStiffness = ClothWeightedValue{0.0f, 0.0f};
        config.animDriveDamping = ClothWeightedValue{1.0f, 1.0f};
        ClothSolverLod lod(allocator);
        lod.count = Count;
        REQUIRE(cloth_solver::BuildLodAttachments(lod, config, mesh));
        CHECK(!lod.tethers.enabled);
        CHECK(!lod.animDrive.enabled);
        CHECK(!lod.maxDistance.enabled);
        CHECK(!lod.backstop.enabled);
    }

    // 첫 MaxDistance map을 정점 수 길이로 늘린다(FindWeightMap은 대상의 첫 map만 본다).
    for (ClothTargetWeights& map : mesh.weightMaps) {
        if (map.target == ClothWeightTarget::MaxDistance) {
            REQUIRE(map.values.TryPushBack(1.0f));
        }
    }

    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::BackstopDistance,
                             Span<const float>(weights, Count)));
    {
        ClothConfig config = data.config;
        config.useLegacyBackstop = true;
        ClothSolverLod lod(allocator);
        lod.count = Count;
        REQUIRE(cloth_solver::BuildLodAttachments(lod, config, mesh));
        CHECK(lod.maxDistance.enabled);
        REQUIRE(lod.maxDistance.radii != nullptr);
        CHECK((*lod.maxDistance.radii)[2] == 1.0f);
        CHECK(lod.backstop.enabled);
        CHECK(lod.backstop.legacy);
    }
}

// 입자 표 번호는 (uint8)(clamp01(m) × 15)이고(NaN → 15) 16칸이다. 길이 다른 map은 1칸·번호
// 없음이다. 강성·배율·감쇠 번호는 map마다 따로다.
TEST(ClothAttach_ParticleTable) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    auto added = data.lods.TryEmplaceBack(allocator);
    REQUIRE(added);
    ClothSimMesh& mesh = added.Value()->simMesh;
    constexpr uint32 Count = 4;
    const float stiffness[] = {-0.5f, 0.5f, 1.0f, platform::PlatformMath::QuietNaN<float>()};
    const float damping[] = {0.0f, 0.2f, 0.99f, 1.5f};
    const float shortWeights[] = {0.0f, 1.0f, 1.0f};
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::TetherStiffness,
                             Span<const float>(stiffness, Count)));
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::TetherScale,
                             Span<const float>(shortWeights, 3)));
    REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::AnimDriveDamping,
                             Span<const float>(damping, Count)));

    ClothSolverLod lod(allocator);
    lod.offset = 2;
    lod.count = Count;
    REQUIRE(cloth_solver::BuildLodAttachments(lod, data.config, mesh));
    const uint8 expectedStiffness[] = {0, 7, 15, 15};
    const uint8 expectedDamping[] = {0, 3, 14, 15};
    CHECK(lod.tethers.stiffness.tableSize == ClothStiffness::TableCapacity);
    REQUIRE(lod.tethers.stiffnessIndices.Size() == Count);
    CHECK(lod.tethers.scale.tableSize == 1);
    CHECK(lod.tethers.scaleIndices.IsEmpty());
    CHECK(lod.animDrive.stiffness.tableSize == 1);
    CHECK(lod.animDrive.stiffnessIndices.IsEmpty());
    CHECK(lod.animDrive.damping.tableSize == ClothStiffness::TableCapacity);
    REQUIRE(lod.animDrive.dampingIndices.Size() == Count);
    for (usize i = 0; i < Count; ++i) {
        CHECK(lod.tethers.stiffnessIndices[i] == expectedStiffness[i]);
        CHECK(lod.animDrive.dampingIndices[i] == expectedDamping[i]);
    }
}

// 배율 표: low′·high′ = clamp(v, 0.01, 10) × meshScale(NaN → 10), 표[i] = low′ + (i × w) × (high′ −
// low′), |low′ − high′| ≤ 1e-4거나 1칸이면 map을 쓰지 않는다. 값이 같으면 다시 계산하지 않는다.
TEST(ClothAttach_TetherScaleTable) {
    ClothWeightTable table;
    table.tableSize = ClothWeightTable::TableCapacity;
    cloth_solver::PrepareTetherScale(table, ClothWeightedValue{0.001f, 20.0f}, 2.0f);
    const float low = 0.01f * 2.0f;
    const float high = 10.0f * 2.0f;
    CHECK(table.low == low);
    CHECK(table.high == high);
    const float increment = 1.0f / 15.0f;
    for (uint32 i = 0; i < ClothWeightTable::TableCapacity; ++i) {
        CHECK(table.table[i] == low + (static_cast<float>(i) * increment) * (high - low));
    }

    CHECK(cloth_solver::UsesWeightTable(table));

    // 같은 값이면 표를 건드리지 않고, 바뀌면 다시 만든다.
    constexpr float Marker = -1.0f;
    table.table[3] = Marker;
    cloth_solver::PrepareTetherScale(table, ClothWeightedValue{0.001f, 20.0f}, 2.0f);
    CHECK(table.table[3] == Marker);
    cloth_solver::PrepareTetherScale(table, ClothWeightedValue{0.001f, 20.0f}, 1.0f);
    CHECK(table.table[3] != Marker);

    const float nan = platform::PlatformMath::QuietNaN<float>();
    cloth_solver::PrepareTetherScale(table, ClothWeightedValue{nan, nan}, 1.0f);
    CHECK(table.table[0] == 10.0f);
    CHECK(!cloth_solver::UsesWeightTable(table));
    cloth_solver::PrepareTetherScale(table, ClothWeightedValue{1.0f, 1.00005f}, 1.0f);
    CHECK(!cloth_solver::UsesWeightTable(table));

    ClothWeightTable single;
    cloth_solver::PrepareTetherScale(single, ClothWeightedValue{0.5f, 2.0f}, 1.0f);
    CHECK(single.table[0] == 0.5f);
    CHECK(!cloth_solver::UsesWeightTable(single));
}

// 늘어난 tether는 p_end += k × (남는 길이 × (d / 길이))(성분 나눗셈)이다. 번호에 offset을 더하고
// start는 그대로다. 대안 (k × 남는 길이) × dir, d × (1 / 길이)와 다른 bit다. 줄어든 tether와 |d|² <
// 1e-4(기준 0)는 그대로, map 번호는 end 입자, 같은 end를 가진 두 tether는 목록 순서다.
TEST(ClothAttach_TetherGolden) {
    SystemAllocator allocator;
    constexpr uint32 Offset = 2;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.9f, -1.7f, 4.1f),
                              Vec3(1.0f, 1.0f, 1.0f)};
    AttachTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(positions, 3), Offset));
    ClothTethers tethers(allocator);
    constexpr float Reference = 1.5f;
    constexpr float Scale = 1.3f;
    constexpr float Stiffness = 0.7f;
    REQUIRE(AttachTestAddTether(tethers, 0, 1, Reference));
    ClothTetherConstraints& constraints = direct.lod.tethers;
    constraints.enabled = true;
    constraints.tethers = &tethers;
    constraints.stiffness.table[0] = Stiffness;
    constraints.scale.table[0] = Scale;

    cloth_solver::ApplyTethers(direct.state, direct.lod);
    const Vec3 start = positions[0];
    const Vec3 end = positions[1];
    const Vec3 d = start - end;
    const float length = math::Sqrt(d.LengthSquared());
    const Vec3 direction = d / length;
    const float remaining = length - Reference * Scale;
    const Vec3 expected = end + Stiffness * (remaining * direction);
    CHECK(direct.state.p[Offset + 1] == expected);
    CHECK(!(direct.state.p[Offset + 1] == end + (Stiffness * remaining) * direction));
    CHECK(!(direct.state.p[Offset + 1] == end + Stiffness * (remaining * (d * (1.0f / length)))));
    CHECK(direct.state.p[Offset] == start);
    CHECK(direct.state.p[Offset + 2] == positions[2]);

    // 줄어든 tether(길이 < 목표)는 그대로다.
    const Vec3 shortened(0.5f, 0.0f, 0.0f);
    direct.state.p[Offset + 1] = shortened;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] == shortened);

    // 기준 0·|d|² = 0.5e-4면 SafeNormalize 길이 0이라 남는 길이 ≤ 0으로 움직이지 않는다.
    tethers.tethers[0].referenceLength = 0.0f;
    const Vec3 tiny(0.005f, 0.005f, 0.0f);
    direct.state.p[Offset + 1] = tiny;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] == tiny);

    // 강성 map: 번호는 end 입자(LOD 안 1번 → 칸 4)다.
    tethers.tethers[0].referenceLength = Reference;
    constraints.stiffness.tableSize = ClothStiffness::TableCapacity;
    constraints.stiffness.low = 0.0f;
    constraints.stiffness.high = 0.75f;
    for (uint32 i = 0; i < ClothStiffness::TableCapacity; ++i) {
        constraints.stiffness.table[i] = 0.05f * static_cast<float>(i);
    }

    const uint8 indices[] = {15, 4, 0};
    REQUIRE(constraints.stiffnessIndices.TryAppend(Span<const uint8>(indices, 3)));
    direct.state.p[Offset + 1] = end;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] ==
          end + constraints.stiffness.table[4] * (remaining * direction));

    // 같은 end의 두 tether(0 → 1, 2 → 1)는 목록 순서로 차례로 당긴다.
    constraints.stiffness = ClothStiffness{};
    constraints.stiffness.table[0] = Stiffness;
    constraints.stiffnessIndices.Clear();
    REQUIRE(AttachTestAddTether(tethers, 2, 1, 0.5f));
    const uint32 batches[] = {0, 1};
    REQUIRE(tethers.batchStarts.TryAppend(Span<const uint32>(batches, 2)));
    direct.state.p[Offset + 1] = end;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    Vec3 sequential = expected;
    const Vec3 second = positions[2] - sequential;
    const float secondLength = math::Sqrt(second.LengthSquared());
    const float secondRemaining = secondLength - 0.5f * Scale;
    sequential = sequential + Stiffness * (secondRemaining * (second / secondLength));
    CHECK(direct.state.p[Offset + 1] == sequential);

    // 배율 map: 번호는 end 입자(칸 9)이고 start(칸 3)가 아니다. 강성 map과 함께여도 각자 표를 쓴다.
    // |low′ − high′| ≤ 1e-4면 표[0]이다.
    tethers.tethers.Clear();
    REQUIRE(AttachTestAddTether(tethers, 0, 1, Reference));
    constraints.scale.tableSize = ClothWeightTable::TableCapacity;
    constraints.scale.low = 0.5f;
    constraints.scale.high = 2.0f;
    for (uint32 i = 0; i < ClothWeightTable::TableCapacity; ++i) {
        constraints.scale.table[i] = 0.1f * static_cast<float>(i + 1);
    }

    const uint8 scaleIndices[] = {3, 9, 0};
    REQUIRE(constraints.scaleIndices.TryAppend(Span<const uint8>(scaleIndices, 3)));
    const auto tetherExpected = [&](float k, float s) noexcept {
        const float offset = length - Reference * s;
        return end + k * (offset * direction);
    };

    direct.state.p[Offset + 1] = end;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] == tetherExpected(Stiffness, constraints.scale.table[9]));
    CHECK(!(direct.state.p[Offset + 1] == tetherExpected(Stiffness, constraints.scale.table[3])));

    constraints.stiffness.tableSize = ClothStiffness::TableCapacity;
    constraints.stiffness.low = 0.0f;
    constraints.stiffness.high = 0.75f;
    for (uint32 i = 0; i < ClothStiffness::TableCapacity; ++i) {
        constraints.stiffness.table[i] = 0.05f * static_cast<float>(i);
    }

    REQUIRE(constraints.stiffnessIndices.TryAppend(Span<const uint8>(indices, 3)));
    direct.state.p[Offset + 1] = end;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] ==
          tetherExpected(constraints.stiffness.table[4], constraints.scale.table[9]));

    constraints.scale.high = constraints.scale.low;
    constraints.scale.table[0] = Scale;
    direct.state.p[Offset + 1] = end;
    cloth_solver::ApplyTethers(direct.state, direct.lod);
    CHECK(direct.state.p[Offset + 1] == tetherExpected(constraints.stiffness.table[4], Scale));
}

// 구 밖 입자는 c + (r / 거리) × v(c = 보간 애니 위치, r = m × 배율)로, 대안 (r × v) / 거리·r × (v /
// 거리)와 다른 bit다. 안쪽·고정 입자는 그대로, 음수 map은 반대편, 배율 0이면 skin 위치다.
TEST(ClothAttach_MaxDistance) {
    SystemAllocator allocator;
    constexpr uint32 Offset = 1;
    const Vec3 centers[] = {Vec3(3.0f, 4.0f, 0.0f), Vec3(0.5f, 0.0f, 0.0f), Vec3(5.0f, 5.0f, 5.0f),
                            Vec3(0.0f, 2.0f, 0.0f)};
    const Vec3 offsets[] = {Vec3(1.2f, -0.7f, 2.9f), Vec3(0.3f, 0.2f, 0.0f), Vec3(9.0f, 9.0f, 9.0f),
                            Vec3(0.0f, 3.0f, 0.0f)};
    const float radii[] = {1.5f, 2.0f, 0.5f, -1.0f};
    Array<float> radiusMap(allocator);
    REQUIRE(radiusMap.TryAppend(Span<const float>(radii, 4)));
    AttachTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(centers, 4), Offset));
    direct.lod.maxDistance.enabled = true;
    direct.lod.maxDistance.radii = &radiusMap;
    direct.state.invM[Offset + 2] = 0.0f;
    for (usize i = 0; i < 4; ++i) {
        direct.state.p[Offset + i] = centers[i] + offsets[i];
    }

    constexpr float Scale = 0.8f;
    cloth_solver::ApplyMaxDistance(direct.state, direct.lod, Scale);
    const float radius = (0.0f + 1.0f * radii[0]) * Scale;
    const Vec3 v = (centers[0] + offsets[0]) - centers[0];
    const float distance = math::Sqrt(v.LengthSquared());
    const Vec3& moved = direct.state.p[Offset];
    CHECK(moved == centers[0] + (radius / distance) * v);
    CHECK(!(moved == centers[0] + (radius * v) / distance));
    CHECK(!(moved == centers[0] + radius * (v / distance)));
    CHECK(direct.state.p[Offset + 1] == centers[1] + offsets[1]);
    CHECK(direct.state.p[Offset + 2] == centers[2] + offsets[2]);
    const float negative = (0.0f + 1.0f * radii[3]) * Scale;
    const Vec3& opposite = direct.state.p[Offset + 3];
    CHECK(opposite == centers[3] + (negative / 3.0f) * offsets[3]);
    CHECK(opposite.y < centers[3].y);

    // 배율 0(maxDistanceScale 0)이면 동적 입자가 보간 애니 위치로 간다.
    for (usize i = 0; i < 4; ++i) {
        direct.state.p[Offset + i] = centers[i] + offsets[i];
    }

    cloth_solver::ApplyMaxDistance(direct.state, direct.lod, 0.0f);
    CHECK(direct.state.p[Offset] == centers[0]);
    CHECK(direct.state.p[Offset + 1] == centers[1]);
    CHECK(direct.state.p[Offset + 2] == centers[2] + offsets[2]);
}

// 구 안 입자는 c + (R / sqrt(d²)) × v(c = a − (R + D)n, legacy는 a − Dn)로, 대안 (R × v) / 거리와
// 다른 bit다. 중심 dead zone은 a − Dn(legacy a − (D − R)n), d² = R²과 구 밖은 그대로다.
TEST(ClothAttach_Backstop) {
    SystemAllocator allocator;
    const Vec3 anims[] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(-2.0f, 0.5f, 1.0f), Vec3(0.0f, 0.0f, 0.0f),
                          Vec3(4.0f, 4.0f, 4.0f)};
    const Vec3 normal(0.6f, 0.0f, 0.8f);
    const Vec3 up(0.0f, 0.0f, 1.0f);
    const float radiusValues[] = {2.5f, 2.5f, 2.5f, 2.5f};
    const float distanceValues[] = {1.0f, 1.0f, 1.0f, 1.0f};
    Array<float> radiusMap(allocator);
    Array<float> distanceMap(allocator);
    REQUIRE(radiusMap.TryAppend(Span<const float>(radiusValues, 4)));
    REQUIRE(distanceMap.TryAppend(Span<const float>(distanceValues, 4)));
    constexpr float MeshScale = 2.0f;
    const float radius = (0.0f + 1.0f * radiusValues[0]) * MeshScale;
    const float offsetDistance = (0.0f + 1.0f * distanceValues[0]) * MeshScale;
    const Vec3 inside(1.0f, 2.0f, 3.0f);

    for (uint32 legacy = 0; legacy < 2; ++legacy) {
        AttachTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(anims, 4), 0));
        direct.lod.backstop.enabled = true;
        direct.lod.backstop.radii = &radiusMap;
        direct.lod.backstop.distances = &distanceMap;
        direct.lod.backstop.legacy = legacy != 0;
        const Vec3 normals[] = {normal, normal, up, up};
        Vec3 centers[4];
        for (usize i = 0; i < 4; ++i) {
            direct.state.interpolatedAnimNormals[i] = normals[i];
            centers[i] = legacy != 0 ? anims[i] - offsetDistance * normals[i]
                                     : anims[i] - (radius + offsetDistance) * normals[i];
        }

        direct.state.p[0] = centers[0] + inside;
        direct.state.p[1] = centers[1];
        direct.state.p[2] = centers[2] + Vec3(3.0f, 4.0f, 0.0f);
        direct.state.p[3] = centers[3] + Vec3(6.0f, 0.0f, 0.0f);
        const Vec3 boundary = direct.state.p[2];
        const Vec3 outside = direct.state.p[3];
        cloth_solver::ApplyBackstop(direct.state, direct.lod, MeshScale);

        const Vec3 v = (centers[0] + inside) - centers[0];
        const float distance = math::Sqrt(v.LengthSquared());
        CHECK(direct.state.p[0] == centers[0] + (radius / distance) * v);
        CHECK(!(direct.state.p[0] == centers[0] + (radius * v) / distance));
        const Vec3 dead = legacy != 0 ? anims[1] - (offsetDistance - radius) * normal
                                      : anims[1] - offsetDistance * normal;
        CHECK(direct.state.p[1] == dead);
        CHECK(direct.state.p[2] == boundary);
        CHECK(direct.state.p[3] == outside);
    }
}

// p −= k(p − a); p −= d((p − x) − u·dt)다. 감쇠는 강성 적용 뒤 p로 잰다(적용 전 p와 다른 bit).
// 강성 map·감쇠 1칸이 따로이고 고정 입자는 그대로다.
TEST(ClothAttach_AnimDrive) {
    SystemAllocator allocator;
    constexpr uint32 Offset = 1;
    const Vec3 starts[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, -1.0f, 2.0f), Vec3(3.0f, 3.0f, 3.0f)};
    AttachTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(starts, 3), Offset));
    const Vec3 predicted[] = {Vec3(2.0f, 1.0f, 0.5f), Vec3(1.5f, -0.5f, 2.5f),
                              Vec3(4.0f, 4.0f, 4.0f)};
    const Vec3 anim(1.0f, 1.0f, 1.0f);
    const Vec3 velocity(3.0f, -1.0f, 0.5f);
    for (usize i = 0; i < 3; ++i) {
        direct.state.p[Offset + i] = predicted[i];
        direct.state.interpolatedAnimPositions[Offset + i] = anim;
        direct.state.animVelocities[Offset + i] = velocity;
    }

    direct.state.invM[Offset + 2] = 0.0f;
    ClothAnimDriveConstraint& drive = direct.lod.animDrive;
    drive.enabled = true;
    drive.stiffness.tableSize = ClothStiffness::TableCapacity;
    drive.stiffness.low = 0.0f;
    drive.stiffness.high = 1.0f;
    for (uint32 i = 0; i < ClothStiffness::TableCapacity; ++i) {
        drive.stiffness.table[i] = static_cast<float>(i) / 15.0f;
    }

    const uint8 indices[] = {6, 0, 15};
    REQUIRE(drive.stiffnessIndices.TryAppend(Span<const uint8>(indices, 3)));
    constexpr float Damping = 0.25f;
    drive.damping.table[0] = Damping;
    constexpr float Dt = 0.1f;
    cloth_solver::ApplyAnimDrive(direct.state, direct.lod, Dt);

    for (usize i = 0; i < 2; ++i) {
        const float k = drive.stiffness.table[indices[i]];
        Vec3 position = predicted[i];
        position -= k * (position - anim);
        const Vec3 relative = (position - starts[i]) - velocity * Dt;
        Vec3 expected = position;
        expected -= Damping * relative;
        CHECK(direct.state.p[Offset + i] == expected);
        if (i == 0) {
            const Vec3 early = (predicted[i] - starts[i]) - velocity * Dt;
            Vec3 alternative = position;
            alternative -= Damping * early;
            CHECK(!(direct.state.p[Offset + i] == alternative));
        }
    }

    CHECK(direct.state.p[Offset + 2] == predicted[2]);
}

// meshScale 0·음수·NaN·무한, maxDistanceScale 음수·NaN·무한이면 InvalidArgument이고 위치가
// 그대로다. meshScale 0.5·maxDistanceScale 0은 정상이다.
TEST(ClothAttach_FrameValidation) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, true));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    AttachTestSnapshot before;
    before.Take(solver);

    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    const float badMeshScales[] = {0.0f, -1.0f, nan, infinity};
    for (float scale : badMeshScales) {
        ClothSolverFrame bad = frame;
        bad.meshScale = scale;
        auto stepped = solver.Step(bad);
        REQUIRE(!stepped);
        CHECK(stepped.Error() == ErrorCode::InvalidArgument);
        CHECK(AttachTestSame(solver.Positions(0), before.View()));
    }

    const float badMaxDistanceScales[] = {-1.0f, nan, infinity};
    for (float scale : badMaxDistanceScales) {
        ClothSolverFrame bad = frame;
        bad.maxDistanceScale = scale;
        auto stepped = solver.Step(bad);
        REQUIRE(!stepped);
        CHECK(stepped.Error() == ErrorCode::InvalidArgument);
        CHECK(AttachTestSame(solver.Positions(0), before.View()));
    }

    ClothSolverFrame good = frame;
    good.meshScale = 0.5f;
    good.maxDistanceScale = 0.0f;
    CHECK(solver.Step(good));
}

// tether는 substep마다 init 마지막에 반복 1 강성으로 한 번이라 반복 수가 달라도 같은 bit다. 강성
// 1이면 동적 끝이 기준 길이에 머물고, tether가 없으면 중력으로 더 내려간다. 같은 입력은 같은
// 결과다.
TEST(ClothAttach_TetherIterationsAndProgress) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    frame.timeDependentIterations = false;
    const int32 iterations[] = {1, 4, 4};
    AttachTestSnapshot results[3];
    for (usize run = 0; run < 3; ++run) {
        ClothingData data(allocator);
        REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, true));
        data.sharedConfig.iterationCount = iterations[run];
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        for (uint32 step = 0; step < AttachTestStepCount; ++step) {
            REQUIRE(solver.Step(frame));
        }

        CHECK(solver.LastIterationCount() == static_cast<uint32>(iterations[run]));
        CHECK(
            AttachTestNear(AttachTestDistance(solver, 0, 1), AttachTestEdge, AttachTestTolerance));
        results[run].Take(solver);
    }

    CHECK(AttachTestSame(results[0].View(), results[1].View()));
    CHECK(AttachTestSame(results[1].View(), results[2].View()));

    ClothingData loose(allocator);
    REQUIRE(AttachTestCloth(loose, allocator, AttachTestFree, true));
    loose.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    ClothSolver free(allocator);
    REQUIRE(free.AddCloth(loose, frame));
    REQUIRE(free.SetActiveLod(0, 0));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(free.Step(frame));
    }

    CHECK(AttachTestDistance(free, 0, 1) > AttachTestEdge + 1.0f);
}

// tether 배율의 meshScale은 첫 Step과 tetherScale이 바뀐 Step 값만 쓴다(9.6.3절). meshScale만
// 바꾸면 그대로(A와 같은 bit), tetherScale 0.5로 바꾼 Step의 meshScale 2는 반영돼 0.5 × 2 = 1로 A와
// 같고, meshScale 1이면 다르다. tether 강성 변경도 다음 Step에 반영된다.
TEST(ClothAttach_TetherScaleRuntime) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    ClothSolverFrame doubled = frame;
    doubled.meshScale = 2.0f;
    constexpr uint32 VariantCount = 5;
    AttachTestSnapshot results[VariantCount];
    for (uint32 variant = 0; variant < VariantCount; ++variant) {
        ClothingData data(allocator);
        REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, true));
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        ClothSolverFrame later = frame;
        ClothRuntimeSettings runtime = solver.RuntimeSettings(0).Value();
        if (variant == 1) {
            later = doubled;
        } else if (variant == 2) {
            runtime.tetherScale = ClothWeightedValue{0.5f, 0.5f};
            later = doubled;
        } else if (variant == 3) {
            runtime.tetherScale = ClothWeightedValue{0.5f, 0.5f};
        } else if (variant == 4) {
            runtime.tetherStiffness = ClothWeightedValue{0.2f, 0.2f};
        }

        REQUIRE(solver.SetRuntimeSettings(0, runtime));

        for (uint32 step = 1; step < AttachTestStepCount; ++step) {
            REQUIRE(solver.Step(later));
        }

        results[variant].Take(solver);
    }

    CHECK(AttachTestSame(results[1].View(), results[0].View()));
    CHECK(AttachTestSame(results[2].View(), results[0].View()));
    CHECK(!AttachTestSame(results[3].View(), results[0].View()));
    CHECK(!AttachTestSame(results[4].View(), results[0].View()));

    // delta 0 Step은 첫 Step으로 세지 않는다: delta 0·meshScale 2 뒤 meshScale 1로 진행하면 A와
    // 같다.
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, true));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    ClothSolverFrame idle = doubled;
    idle.deltaTime = 0.0f;
    REQUIRE(solver.Step(idle));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    AttachTestSnapshot idleFirst;
    idleFirst.Take(solver);
    CHECK(AttachTestSame(idleFirst.View(), results[0].View()));
}

// 최대 거리·backstop·anim drive는 substep마다 보간 애니 위치를 쓴다. substep 2·maxDistanceScale
// 0으로 본을 10 cm 올리면 첫 substep 끝이 5 cm, 둘째가 10 cm라 속도 5 cm/substep이 남고, 다음
// Step(자유)에 10 cm 더 간다(끝 위치를 쓰면 속도 0이라 그대로다).
TEST(ClothAttach_InterpolatedAnimation) {
    SystemAllocator allocator;
    const Mat4 rest[] = {Mat4::Identity()};
    constexpr float Rise = 10.0f;
    const Mat4 raised[] = {Mat4::Translation(Vec3(0.0f, 0.0f, Rise))};
    ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(rest, 1));
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    frame.maxDistanceScale = 0.0f;
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, false));
    data.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    // 보간 위치 식에는 공기 힘이 없다(12.2절 공기역학을 끈다).
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.sharedConfig.subdivisionCount = 2;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));

    ClothSolverFrame moved = frame;
    moved.boneMatrices = Span<const Mat4>(raised, 1);
    REQUIRE(solver.Step(moved));
    const Vec3 up(0.0f, 0.0f, Rise);
    CHECK(
        AttachTestNearVec(solver.Positions(0)[1], AttachTestTriangle[1] + up, AttachTestTolerance));

    moved.maxDistanceScale = 1.0f;
    REQUIRE(solver.Step(moved));
    CHECK(AttachTestNearVec(solver.Positions(0)[1], AttachTestTriangle[1] + 2.0f * up,
                            AttachTestTolerance * Rise));
}

// 최대 거리 반지름 = map × meshScale × maxDistanceScale이 Step마다 반영된다(map 1 cm: 배율 1이면
// skin에서 1, meshScale 3이면 3, maxDistanceScale 0이면 skin). anim drive 강성 변경도 다음 Step에
// 반영된다(강성 1이면 skin으로 당긴다).
TEST(ClothAttach_MaxDistanceRuntime) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    constexpr float Radius = 1.0f;
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, Radius, false));
    data.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    const Vec3& skin = AttachTestTriangle[1];
    CHECK(AttachTestNear((solver.Positions(0)[1] - skin).Length(), Radius, AttachTestTolerance));

    ClothSolverFrame scaled = frame;
    scaled.meshScale = 3.0f;
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(scaled));
    }

    CHECK(AttachTestNear((solver.Positions(0)[1] - skin).Length(), 3.0f * Radius,
                         AttachTestTolerance));

    ClothSolverFrame pinned = frame;
    pinned.maxDistanceScale = 0.0f;
    REQUIRE(solver.Step(pinned));
    CHECK(AttachTestNearVec(solver.Positions(0)[1], skin, AttachTestTolerance));

    REQUIRE(solver.Step(frame));
    CHECK(!AttachTestNearVec(solver.Positions(0)[1], skin, AttachTestTolerance));
    ClothRuntimeSettings runtime = solver.RuntimeSettings(0).Value();
    runtime.animDriveStiffness = ClothWeightedValue{1.0f, 1.0f};
    REQUIRE(solver.SetRuntimeSettings(0, runtime));
    REQUIRE(solver.Step(frame));
    CHECK(AttachTestNearVec(solver.Positions(0)[1], skin, AttachTestTolerance));
}

// anim drive 감쇠 변경이 다음 Step에 반영된다: 감쇠 1이면 상대 변위((p − x) − u·dt, u = 0)를 모두
// 없애 떨어지던 입자가 제자리에 선다.
TEST(ClothAttach_AnimDriveDampingRuntime) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, false));
    data.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    AttachTestSnapshot before;
    before.Take(solver);
    REQUIRE(solver.Step(frame));
    CHECK(!AttachTestNearVec(solver.Positions(0)[1], before.positions[1], AttachTestTolerance));
    before.Take(solver);
    ClothRuntimeSettings runtime = solver.RuntimeSettings(0).Value();
    runtime.animDriveDamping = ClothWeightedValue{1.0f, 1.0f};
    REQUIRE(solver.SetRuntimeSettings(0, runtime));
    REQUIRE(solver.Step(frame));
    CHECK(AttachTestNearVec(solver.Positions(0)[1], before.positions[1], AttachTestTolerance));
}

// 반복 규칙은 최대 거리 → backstop → anim drive 순서다. maxDistanceScale 0이 입자를 skin a로 옮기고
// backstop(R 1, D −0.5)이 a + 0.5n으로 밀어낸다(반대 순서면 a). anim drive 강성 1이면 마지막에 a다.
// backstop은 Step마다 meshScale을 따른다(meshScale 2면 a + n).
TEST(ClothAttach_RuleOrder) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    frame.maxDistanceScale = 0.0f;
    const float radii[] = {1.0f, 1.0f, 1.0f};
    const float distances[] = {-0.5f, -0.5f, -0.5f};
    const Vec3 lift(0.0f, 0.0f, 0.5f);
    ClothSolverFrame scaled = frame;
    scaled.meshScale = 2.0f;

    for (uint32 variant = 0; variant < 3; ++variant) {
        ClothingData data(allocator);
        REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, false));
        data.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
        ClothSimMesh& mesh = data.lods[0].simMesh;
        REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::BackstopRadius,
                                 Span<const float>(radii, 3)));
        REQUIRE(AttachTestAddMap(mesh, allocator, ClothWeightTarget::BackstopDistance,
                                 Span<const float>(distances, 3)));
        if (variant == 1) {
            data.config.animDriveStiffness = ClothWeightedValue{1.0f, 1.0f};
        }

        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        if (variant == 2) {
            REQUIRE(solver.Step(scaled));
        }

        for (usize i = 1; i < 3; ++i) {
            const Vec3 expected = variant == 0   ? AttachTestTriangle[i] + lift
                                  : variant == 1 ? AttachTestTriangle[i]
                                                 : AttachTestTriangle[i] + 2.0f * lift;
            CHECK(AttachTestNearVec(solver.Positions(0)[i], expected, AttachTestTolerance));
        }
    }
}

// LOD 1(tether 없음)로 바꾸면 LOD 0의 tether를 적용하지 않아 중력으로 기준 길이보다 멀어진다.
TEST(ClothAttach_ActiveLodOnly) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = AttachTestFrame(Span<const Mat4>(bones, 1));
    ClothingData data(allocator);
    REQUIRE(AttachTestCloth(data, allocator, AttachTestFree, true));
    REQUIRE(AttachTestAddLod(data, allocator, AttachTestFree, false));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    CHECK(AttachTestNear(AttachTestDistance(solver, 0, 1), AttachTestEdge, AttachTestTolerance));
    REQUIRE(solver.SetActiveLod(0, 1));
    for (uint32 step = 0; step < AttachTestStepCount; ++step) {
        REQUIRE(solver.Step(frame));
    }

    CHECK(AttachTestDistance(solver, 0, 1) > AttachTestEdge + 1.0f);
}

} // namespace cloth_attach_tests_file
