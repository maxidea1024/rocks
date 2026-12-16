#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3b 시험이다(Docs/Design/ClothSimulation 9.4.6절): 강성 표, 가장자리·건너
// 가장자리·면적 목록, 색칠, weight map 번호, 적용 golden, 기준 길이, 켜짐, 진행.
using namespace rocks;
namespace cloth_constraint_tests_file {

namespace {

constexpr float ConstraintTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float ConstraintTestFree = 1000.0f;
constexpr double ConstraintTestFitBase = 1000.0;

// 한 변 10 cm 정사각형 두 삼각형이다.
const Vec3 ConstraintTestSquare[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                     Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f)};
const uint32 ConstraintTestSquareIndices[] = {0, 1, 2, 2, 1, 3};

// 단계 함수 시험용 입자 상태와 LOD 하나다. LOD 구간은 [offset, offset + 정점 수)이고 앞 칸은 원점·
// 역질량 1이다.
struct ConstraintTestDirect {
    explicit ConstraintTestDirect(Allocator& allocator) noexcept
        : state(allocator), lod(allocator) {
    }

    bool Init(Span<const Vec3> positions, Span<const uint32> triangles,
              uint32 offset = 0) noexcept {
        const usize total = offset + positions.Size();
        if (!state.x.TryResize(total) || !state.p.TryResize(total) ||
            !state.invM.TryResize(total)) {
            return false;
        }

        for (usize i = 0; i < total; ++i) {
            state.x[i] = i < offset ? Vec3(0.0f, 0.0f, 0.0f) : positions[i - offset];
            state.p[i] = state.x[i];
            state.invM[i] = 1.0f;
        }

        lod.offset = offset;
        lod.count = static_cast<uint32>(positions.Size());
        return static_cast<bool>(lod.triangles.TryAppend(triangles));
    }

    ClothSolverState state;
    ClothSolverLod lod;
};

bool ConstraintTestSameIndices(const Array<uint32>& actual, Span<const uint32> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize i = 0; i < expected.Size(); ++i) {
        if (actual[i] != expected[i]) {
            return false;
        }
    }

    return true;
}

bool ConstraintTestNear(float actual, double expected, double tolerance) noexcept {
    const double difference = static_cast<double>(actual) - expected;
    return (difference < 0.0 ? -difference : difference) <= tolerance;
}

// LOD sim 메시에 대상 target의 weight map을 더한다.
bool ConstraintTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                          Span<const float> values) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    return static_cast<bool>(weights.Value()->values.TryAppend(values));
}

// 정점마다 법선 +z, 천 본 0 하나인 천 LOD 하나를 더한다(MaxDistance 모두 동적, 단 kinematicRow가
// 참인 정점은 고정).
bool ConstraintTestAddLod(ClothingData& data, Allocator& allocator, Span<const Vec3> positions,
                          Span<const uint32> indices, Span<const uint8> kinematic) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(positions) || !mesh.indices.TryAppend(indices)) {
        return false;
    }

    Array<float> maxDistances(allocator);
    for (usize i = 0; i < positions.Size(); ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        const bool fixed = i < kinematic.Size() && kinematic[i] != 0;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones) ||
            !maxDistances.TryPushBack(fixed ? 0.0f : ConstraintTestFree)) {
            return false;
        }
    }

    return ConstraintTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance,
                                maxDistances.View());
}

bool ConstraintTestPrepare(ClothingData& data) noexcept {
    data.config.dampingCoefficient = 0.0f;
    return static_cast<bool>(data.usedBoneIndices.TryPushBack(0));
}

float ConstraintTestDistance(Span<const Vec3> positions, usize a, usize b) noexcept {
    return (positions[a] - positions[b]).Length();
}

} // namespace

// f(0) = 0, f(1) = 1, f(0.5)는 double 식과 같고 e = dt × 120 / 반복 수가 반복 수에 따라 바뀐다. low
// > high·1을 넘는 값은 자른다. |low − high| ≤ 1e-4면 map을 쓰지 않는다. 값이 바뀌면 표를 다시
// 만든다.
TEST(ClothConstraint_StiffnessTable) {
    ClothStiffness single;
    cloth_solver::PrepareStiffness(single, ClothWeightedValue{0.0f, 0.0f}, ConstraintTestDelta, 2);
    CHECK(single.table[0] == 0.0f);
    cloth_solver::PrepareStiffness(single, ClothWeightedValue{1.0f, 1.0f}, ConstraintTestDelta, 2);
    CHECK(single.table[0] == 1.0f);

    const double fit = (math::Sqrt(ConstraintTestFitBase) - 1.0) / (ConstraintTestFitBase - 1.0);
    cloth_solver::PrepareStiffness(single, ClothWeightedValue{0.5f, 0.5f}, ConstraintTestDelta, 2);
    // e = (1/60 × 120) / 2 = 1이라 f = fit다.
    CHECK(ConstraintTestNear(single.table[0], fit, 1.0e-6));
    cloth_solver::PrepareStiffness(single, ClothWeightedValue{0.5f, 0.5f}, ConstraintTestDelta, 4);
    CHECK(ConstraintTestNear(single.table[0], 1.0 - math::Sqrt(1.0 - fit), 1.0e-6));
    const float quarterIterations = single.table[0];
    cloth_solver::PrepareStiffness(single, ClothWeightedValue{0.25f, 0.25f}, ConstraintTestDelta,
                                   4);
    CHECK(single.table[0] < quarterIterations);
    CHECK(!cloth_solver::UsesWeightMap(single));

    ClothStiffness table;
    table.tableSize = ClothStiffness::TableCapacity;
    cloth_solver::PrepareStiffness(table, ClothWeightedValue{2.0f, -1.0f}, ConstraintTestDelta, 2);
    CHECK(table.low == 1.0f && table.high == 0.0f);
    CHECK(table.table[0] == 1.0f);
    CHECK(table.table[ClothStiffness::TableCapacity - 1] == 0.0f);
    CHECK(table.table[7] > 0.0f && table.table[7] < 1.0f);
    CHECK(cloth_solver::UsesWeightMap(table));
    cloth_solver::PrepareStiffness(table, ClothWeightedValue{0.5f, 0.50005f}, ConstraintTestDelta,
                                   2);
    CHECK(!cloth_solver::UsesWeightMap(table));
    cloth_solver::PrepareStiffness(table, ClothWeightedValue{0.5f, 0.6f}, ConstraintTestDelta, 2);
    CHECK(cloth_solver::UsesWeightMap(table));
}

// 정사각형 가장자리 쌍은 첫 순서 (0, 1)·(0, 2)·(1, 2)·(2, 3)·(1, 3)이고 색칠 뒤 순서는 golden이다.
// 같은 목록을 다시 칠해도 순서가 그대로다. 두 끝이 고정인 쌍은 버린다.
TEST(ClothConstraint_EdgePairsAndColoring) {
    SystemAllocator allocator;
    ConstraintTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(ConstraintTestSquare, 4),
                        Span<const uint32>(ConstraintTestSquareIndices, 6)));
    Array<uint32> pairs(allocator);
    REQUIRE(cloth_solver::CollectEdgePairs(direct.state, direct.lod, allocator, pairs));
    const uint32 collected[] = {0, 1, 0, 2, 1, 2, 2, 3, 1, 3};
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(collected, 10)));

    REQUIRE(cloth_solver::ColorConstraints(direct.state, direct.lod, 2, allocator, pairs, nullptr,
                                           nullptr));
    const uint32 colored[] = {0, 1, 2, 3, 0, 2, 1, 3, 1, 2};
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(colored, 10)));
    REQUIRE(cloth_solver::ColorConstraints(direct.state, direct.lod, 2, allocator, pairs, nullptr,
                                           nullptr));
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(colored, 10)));

    direct.state.invM[0] = 0.0f;
    direct.state.invM[1] = 0.0f;
    Array<uint32> trimmed(allocator);
    REQUIRE(cloth_solver::CollectEdgePairs(direct.state, direct.lod, allocator, trimmed));
    const uint32 trimmedPairs[] = {0, 2, 1, 2, 2, 3, 1, 3};
    CHECK(ConstraintTestSameIndices(trimmed, Span<const uint32>(trimmedPairs, 8)));
    REQUIRE(cloth_solver::ColorConstraints(direct.state, direct.lod, 2, allocator, trimmed, nullptr,
                                           nullptr));
    const uint32 trimmedColored[] = {0, 2, 1, 3, 1, 2, 2, 3};
    CHECK(ConstraintTestSameIndices(trimmed, Span<const uint32>(trimmedColored, 8)));
}

// 고정 입자 0을 공유하는 (0, 2)·(0, 3)은 같은 색 0이다. 고정 입자도 보면 (0, 3)이 색 1이 되어
// 순서가 (0, 2)·(3, 5)·(0, 3)·(2, 4)로 바뀐다.
TEST(ClothConstraint_ColoringIgnoresKinematicNodes) {
    SystemAllocator allocator;
    const Vec3 points[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
                           Vec3(3.0f, 0.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f), Vec3(5.0f, 0.0f, 0.0f)};
    ConstraintTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(points, 6), {}));
    direct.state.invM[0] = 0.0f;
    Array<uint32> pairs(allocator);
    const uint32 input[] = {0, 2, 0, 3, 2, 4, 3, 5};
    REQUIRE(pairs.TryAppend(Span<const uint32>(input, 8)));
    REQUIRE(cloth_solver::ColorConstraints(direct.state, direct.lod, 2, allocator, pairs, nullptr,
                                           nullptr));
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(input, 8)));

    direct.state.invM[0] = 1.0f;
    REQUIRE(cloth_solver::ColorConstraints(direct.state, direct.lod, 2, allocator, pairs, nullptr,
                                           nullptr));
    const uint32 allDynamic[] = {0, 2, 3, 5, 0, 3, 2, 4};
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(allDynamic, 8)));
}

// 정사각형의 굽힘 spring은 (0, 3)이다. 가장자리 (0, 1)을 삼각형 셋이 공유하면 맞은편 점의 모든 쌍
// (2, 3)·(2, 4)·(3, 4)이다(뒤집힌 3은 뒤로). 반대 감기 두 삼각형은 p = q spring을 남긴다.
TEST(ClothConstraint_CrossEdgePairs) {
    SystemAllocator allocator;
    ConstraintTestDirect square(allocator);
    REQUIRE(square.Init(Span<const Vec3>(ConstraintTestSquare, 4),
                        Span<const uint32>(ConstraintTestSquareIndices, 6)));
    Array<uint32> pairs(allocator);
    REQUIRE(cloth_solver::CollectCrossEdgePairs(square.state, square.lod, allocator, pairs));
    const uint32 squarePairs[] = {0, 3};
    CHECK(ConstraintTestSameIndices(pairs, Span<const uint32>(squarePairs, 2)));

    const Vec3 fan[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(5.0f, 10.0f, 0.0f),
                        Vec3(5.0f, -10.0f, 0.0f), Vec3(5.0f, 0.0f, 10.0f)};
    const uint32 fanIndices[] = {0, 1, 2, 1, 0, 3, 0, 1, 4};
    ConstraintTestDirect nonManifold(allocator);
    REQUIRE(nonManifold.Init(Span<const Vec3>(fan, 5), Span<const uint32>(fanIndices, 9)));
    Array<uint32> fanPairs(allocator);
    REQUIRE(cloth_solver::CollectCrossEdgePairs(nonManifold.state, nonManifold.lod, allocator,
                                                fanPairs));
    const uint32 expectedFan[] = {2, 3, 2, 4, 3, 4};
    CHECK(ConstraintTestSameIndices(fanPairs, Span<const uint32>(expectedFan, 6)));

    const uint32 doubleIndices[] = {0, 1, 2, 1, 0, 2};
    ConstraintTestDirect doubled(allocator);
    REQUIRE(doubled.Init(Span<const Vec3>(ConstraintTestSquare, 3),
                         Span<const uint32>(doubleIndices, 6)));
    Array<uint32> samePairs(allocator);
    REQUIRE(cloth_solver::CollectCrossEdgePairs(doubled.state, doubled.lod, allocator, samePairs));
    const uint32 expectedSame[] = {2, 2, 0, 0, 1, 1};
    CHECK(ConstraintTestSameIndices(samePairs, Span<const uint32>(expectedSame, 6)));
}

// bary는 0.5에 가장 가까운 회전을 고른다(직각 꼭짓점이 0·1·2인 세 갈래). |x_c − x_b| = 0이면 NaN →
// 1이고 세 거리가 같아 회전하지 않는다. 결합 역질량 0 구속은 RemoveAtSwap으로 지우고 같은 자리를
// 다시 본다.
TEST(ClothConstraint_AreaBarySelection) {
    SystemAllocator allocator;
    const uint32 triangle[] = {0, 1, 2};
    struct Case {
        Vec3 positions[3];
        uint32 expected[3];
    };
    const Case cases[] = {
        {{Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)}, {0, 1, 2}},
        {{Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)}, {1, 2, 0}},
        {{Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)}, {2, 0, 1}},
    };
    for (const Case& test : cases) {
        ConstraintTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(test.positions, 3), Span<const uint32>(triangle, 3)));
        ClothAreaConstraints areas(allocator);
        REQUIRE(cloth_solver::CollectAreaConstraints(direct.state, direct.lod, allocator, areas));
        CHECK(ConstraintTestSameIndices(areas.particles, Span<const uint32>(test.expected, 3)));
        REQUIRE(areas.barys.Size() == 1 && areas.restLengths.Size() == 1);
        CHECK(areas.barys[0] == 0.5f);
        const Vec3& x1 = test.positions[test.expected[0]];
        const Vec3& x2 = test.positions[test.expected[1]];
        const Vec3& x3 = test.positions[test.expected[2]];
        CHECK(areas.restLengths[0] == (x1 - ((x2 - x3) * 0.5f + x3)).Length());
    }

    const Vec3 degenerate[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                               Vec3(10.0f, 0.0f, 0.0f)};
    ConstraintTestDirect nan(allocator);
    REQUIRE(nan.Init(Span<const Vec3>(degenerate, 3), Span<const uint32>(triangle, 3)));
    ClothAreaConstraints nanAreas(allocator);
    REQUIRE(cloth_solver::CollectAreaConstraints(nan.state, nan.lod, allocator, nanAreas));
    CHECK(ConstraintTestSameIndices(nanAreas.particles, Span<const uint32>(triangle, 3)));
    REQUIRE(nanAreas.barys.Size() == 1);
    CHECK(nanAreas.barys[0] == 1.0f);
    CHECK(nanAreas.restLengths[0] == 10.0f);

    // 삼각형 0은 bary 1에 i1·i2가 고정이라 결합 역질량 0이다. 마지막 삼각형이 그 자리로 온다.
    const Vec3 three[] = {
        Vec3(0.0f, 0.0f, 0.0f),   Vec3(10.0f, 0.0f, 0.0f),   Vec3(10.0f, 0.0f, 0.0f),
        Vec3(0.0f, 50.0f, 0.0f),  Vec3(10.0f, 50.0f, 0.0f),  Vec3(0.0f, 60.0f, 0.0f),
        Vec3(0.0f, 100.0f, 0.0f), Vec3(10.0f, 100.0f, 0.0f), Vec3(0.0f, 110.0f, 0.0f)};
    const uint32 threeIndices[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    ConstraintTestDirect removal(allocator);
    REQUIRE(removal.Init(Span<const Vec3>(three, 9), Span<const uint32>(threeIndices, 9)));
    removal.state.invM[0] = 0.0f;
    removal.state.invM[1] = 0.0f;
    ClothAreaConstraints removed(allocator);
    REQUIRE(cloth_solver::CollectAreaConstraints(removal.state, removal.lod, allocator, removed));
    const uint32 remaining[] = {6, 7, 8, 3, 4, 5};
    CHECK(ConstraintTestSameIndices(removed.particles, Span<const uint32>(remaining, 6)));
    CHECK(removed.barys.Size() == 2 && removed.restLengths.Size() == 2);

    // 같은 세 정점의 반대 감기 삼각형 둘은 정렬 세 번호가 같아 구속 하나다.
    const uint32 doubleIndices[] = {0, 1, 2, 1, 0, 2};
    ConstraintTestDirect doubled(allocator);
    REQUIRE(doubled.Init(Span<const Vec3>(three, 3), Span<const uint32>(doubleIndices, 6)));
    ClothAreaConstraints deduped(allocator);
    REQUIRE(cloth_solver::CollectAreaConstraints(doubled.state, doubled.lod, allocator, deduped));
    CHECK(deduped.particles.Size() == 3 && deduped.restLengths.Size() == 1);

    // map 번호는 제거 뒤 목록으로 만든다: (6, 7, 8)은 0.7 → 10, (3, 4, 5)는 0.3 → 4다.
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    const float areaWeights[] = {0.0f, 0.0f, 0.0f, 0.3f, 0.3f, 0.3f, 0.7f, 0.7f, 0.7f};
    REQUIRE(ConstraintTestAddMap(lod.Value()->simMesh, allocator, ClothWeightTarget::AreaStiffness,
                                 Span<const float>(areaWeights, 9)));
    data.config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    ConstraintTestDirect mapped(allocator);
    REQUIRE(mapped.Init(Span<const Vec3>(three, 9), Span<const uint32>(threeIndices, 9)));
    mapped.state.invM[0] = 0.0f;
    mapped.state.invM[1] = 0.0f;
    REQUIRE(cloth_solver::BuildLodConstraints(mapped.state, mapped.lod, data.config,
                                              lod.Value()->simMesh, allocator));
    CHECK(ConstraintTestSameIndices(mapped.lod.areas.particles, Span<const uint32>(remaining, 6)));
    REQUIRE(mapped.lod.areas.stiffnessIndices.Size() == 2);
    CHECK(mapped.lod.areas.stiffnessIndices[0] == 10);
    CHECK(mapped.lod.areas.stiffnessIndices[1] == 4);
}

// spring·면적 적용 golden이다. 방향과 Δ는 성분마다 나눈다((1, 1, 3)은 역수 곱과 비트가 갈린다).
TEST(ClothConstraint_ApplyGolden) {
    SystemAllocator allocator;
    const Vec3 two[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    ConstraintTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(two, 2), {}));
    ClothSpringConstraints springs(allocator);
    const uint32 pair[] = {0, 1};
    REQUIRE(springs.particles.TryAppend(Span<const uint32>(pair, 2)));
    REQUIRE(springs.restLengths.TryPushBack(1.0f));
    springs.stiffness.table[0] = 1.0f;

    // 역질량 (1, 0.5)라 Δ를 1.5로 나눈다. (1, 1, 2)는 Δ 나눗셈을 역수 곱으로 바꾸면 두 입자 모두
    // 비트가 갈린다.
    const float halfMass = 0.5f;
    direct.state.invM[1] = halfMass;
    const Vec3 start(1.0f, 1.0f, 2.0f);
    direct.state.p[0] = start;
    direct.state.p[1] = Vec3(0.0f, 0.0f, 0.0f);
    cloth_solver::ApplySprings(direct.state, springs);
    const float length = start.Length();
    const Vec3 delta = (length - 1.0f) * (start / length);
    const Vec3 correction = (1.0f * delta) / (halfMass + 1.0f);
    CHECK(direct.state.p[0] == start - 1.0f * correction);
    CHECK(direct.state.p[1] == halfMass * correction);
    const Vec3 reciprocalDelta = (1.0f * delta) * (1.0f / (halfMass + 1.0f));
    CHECK(!(direct.state.p[0] == start - 1.0f * reciprocalDelta));
    CHECK(!(direct.state.p[1] == halfMass * reciprocalDelta));

    // 늘어난 spring(k = 1, 같은 질량)은 한 번에 기준 길이가 되고, 한쪽이 고정이면 다른 쪽만
    // 움직인다.
    direct.state.invM[1] = 1.0f;
    direct.state.p[0] = Vec3(3.0f, 0.0f, 0.0f);
    direct.state.p[1] = Vec3(0.0f, 0.0f, 0.0f);
    cloth_solver::ApplySprings(direct.state, springs);
    CHECK(direct.state.p[0] == Vec3(2.0f, 0.0f, 0.0f));
    CHECK(direct.state.p[1] == Vec3(1.0f, 0.0f, 0.0f));
    direct.state.invM[0] = 0.0f;
    direct.state.p[0] = Vec3(3.0f, 0.0f, 0.0f);
    direct.state.p[1] = Vec3(0.0f, 0.0f, 0.0f);
    cloth_solver::ApplySprings(direct.state, springs);
    CHECK(direct.state.p[0] == Vec3(3.0f, 0.0f, 0.0f));
    CHECK(direct.state.p[1] == Vec3(2.0f, 0.0f, 0.0f));

    // 길이 0 spring은 x축으로 민다.
    direct.state.invM[0] = 1.0f;
    direct.state.p[0] = Vec3(0.0f, 0.0f, 0.0f);
    direct.state.p[1] = Vec3(0.0f, 0.0f, 0.0f);
    cloth_solver::ApplySprings(direct.state, springs);
    CHECK(direct.state.p[0] == Vec3(0.5f, 0.0f, 0.0f));
    CHECK(direct.state.p[1] == Vec3(-0.5f, 0.0f, 0.0f));

    // p = q spring(기준 길이 0)은 움직이지 않는다.
    ClothSpringConstraints same(allocator);
    const uint32 samePair[] = {0, 0};
    REQUIRE(same.particles.TryAppend(Span<const uint32>(samePair, 2)));
    REQUIRE(same.restLengths.TryPushBack(0.0f));
    same.stiffness.table[0] = 1.0f;
    direct.state.p[0] = Vec3(1.0f, 2.0f, 3.0f);
    cloth_solver::ApplySprings(direct.state, same);
    CHECK(direct.state.p[0] == Vec3(1.0f, 2.0f, 3.0f));

    // 면적 하나: bary 0.2, 역질량 (0.6, 0.3, 0.3), 기준 길이 1이다. Δ 나눗셈을 역수 곱으로, 계수
    // 곱 순서 (m·invM)·b를 m·(invM·b)로 바꾸면 각각 비트가 갈린다.
    const Vec3 corners[] = {Vec3(1.0f, 1.0f, 2.0f), Vec3(10.0f, 0.0f, 0.0f),
                            Vec3(-10.0f, 0.0f, 0.0f)};
    const float bary = 0.2f;
    const float inverseMasses[] = {0.6f, 0.3f, 0.3f};
    ConstraintTestDirect area(allocator);
    REQUIRE(area.Init(Span<const Vec3>(corners, 3), {}));
    for (usize i = 0; i < 3; ++i) {
        area.state.invM[i] = inverseMasses[i];
    }

    ClothAreaConstraints areas(allocator);
    const uint32 triple[] = {0, 1, 2};
    REQUIRE(areas.particles.TryAppend(Span<const uint32>(triple, 3)));
    REQUIRE(areas.barys.TryPushBack(bary));
    REQUIRE(areas.restLengths.TryPushBack(1.0f));
    areas.stiffness.table[0] = 1.0f;
    cloth_solver::ApplyAreas(area.state, areas);
    const Vec3 difference = corners[0] - ((corners[1] - corners[2]) * bary + corners[2]);
    const float distance = difference.Length();
    const float oneMinusBary = 1.0f - bary;
    const float combined =
        (inverseMasses[2] * oneMinusBary + inverseMasses[1] * bary) + inverseMasses[0];
    const Vec3 areaDelta = (distance - 1.0f) * (difference / distance);
    const Vec3 areaCorrection = (1.0f * areaDelta) / combined;
    const float multiplier = 2.0f / (oneMinusBary + 1.0f);
    CHECK(area.state.p[0] == corners[0] - (multiplier * inverseMasses[0]) * areaCorrection);
    CHECK(area.state.p[1] ==
          corners[1] + ((multiplier * inverseMasses[1]) * bary) * areaCorrection);
    CHECK(area.state.p[2] ==
          corners[2] + ((multiplier * inverseMasses[2]) * oneMinusBary) * areaCorrection);
    const Vec3 areaReciprocal = (1.0f * areaDelta) * (1.0f / combined);
    CHECK(!(area.state.p[0] == corners[0] - (multiplier * inverseMasses[0]) * areaReciprocal));
    CHECK(!(area.state.p[1] ==
            corners[1] + (multiplier * (inverseMasses[1] * bary)) * areaCorrection));
    CHECK(!(area.state.p[2] ==
            corners[2] + (multiplier * (inverseMasses[2] * oneMinusBary)) * areaCorrection));
}

// 켜짐: 강성 0·0이면 구속이 없고, 굽힘 요소면 굽힘 spring이 없다. weight map 번호는 LOD 정점 번호로
// 찾는다(offset 3). 길이가 다른 map은 표 1칸이다. 면적 번호는 bary 회전 뒤 순서로 더한다.
TEST(ClothConstraint_BuildEnableAndWeightMaps) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    ClothSimMesh& mesh = lod.Value()->simMesh;

    {
        ConstraintTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(ConstraintTestSquare, 4),
                            Span<const uint32>(ConstraintTestSquareIndices, 6)));
        data.config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        data.config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        CHECK(!direct.lod.edgeSprings.enabled && !direct.lod.bendingSprings.enabled &&
              !direct.lod.areas.enabled);
        CHECK(direct.lod.edgeSprings.particles.IsEmpty() && direct.lod.areas.particles.IsEmpty());
    }

    {
        ConstraintTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(ConstraintTestSquare, 4),
                            Span<const uint32>(ConstraintTestSquareIndices, 6)));
        data.config.edgeStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        data.config.bendingStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        data.config.areaStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        data.config.useBendingElements = true;
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        CHECK(direct.lod.edgeSprings.enabled && direct.lod.areas.enabled);
        CHECK(!direct.lod.bendingSprings.enabled);
        CHECK(direct.lod.bendingSprings.particles.IsEmpty());
        CHECK(direct.lod.edgeSprings.stiffness.tableSize == 1);
        CHECK(direct.lod.edgeSprings.stiffnessIndices.IsEmpty());
        CHECK(direct.lod.edgeSprings.restLengths.Size() == 5);
    }

    data.config.useBendingElements = false;
    const float edgeWeights[] = {0.0f, 1.0f, 0.25f, 0.75f};
    REQUIRE(ConstraintTestAddMap(mesh, allocator, ClothWeightTarget::EdgeStiffness,
                                 Span<const float>(edgeWeights, 4)));
    const float shortWeights[] = {1.0f, 1.0f, 1.0f};
    REQUIRE(ConstraintTestAddMap(mesh, allocator, ClothWeightTarget::BendingStiffness,
                                 Span<const float>(shortWeights, 3)));
    {
        constexpr uint32 Offset = 3;
        ConstraintTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(ConstraintTestSquare, 4),
                            Span<const uint32>(ConstraintTestSquareIndices, 6), Offset));
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        const ClothSpringConstraints& edges = direct.lod.edgeSprings;
        const uint32 colored[] = {3, 4, 5, 6, 3, 5, 4, 6, 4, 5};
        CHECK(ConstraintTestSameIndices(edges.particles, Span<const uint32>(colored, 10)));
        CHECK(edges.stiffness.tableSize == ClothStiffness::TableCapacity);
        // 평균 0.5·0.5·0.125·0.875·0.625 × 15의 버림이다.
        const uint8 expected[] = {7, 7, 1, 13, 9};
        REQUIRE(edges.stiffnessIndices.Size() == 5);
        for (usize i = 0; i < 5; ++i) {
            CHECK(edges.stiffnessIndices[i] == expected[i]);
        }

        CHECK(direct.lod.bendingSprings.stiffness.tableSize == 1);
        CHECK(direct.lod.bendingSprings.stiffnessIndices.IsEmpty());
    }

    // 직각 꼭짓점 1이라 (1, 2, 0)으로 돌고, 0.03 + 0.96 + 0.01 = 0.99999994 → 번호 4다(오름차순
    // 합은 1 → 5).
    ClothingData areaData(allocator);
    auto areaLod = areaData.lods.TryEmplaceBack(allocator);
    REQUIRE(areaLod);
    const float areaWeights[] = {0.01f, 0.03f, 0.96f};
    REQUIRE(ConstraintTestAddMap(areaLod.Value()->simMesh, allocator,
                                 ClothWeightTarget::AreaStiffness,
                                 Span<const float>(areaWeights, 3)));
    const Vec3 rotated[] = {Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f),
                            Vec3(0.0f, 10.0f, 0.0f)};
    const uint32 triangle[] = {0, 1, 2};
    ConstraintTestDirect areaDirect(allocator);
    REQUIRE(areaDirect.Init(Span<const Vec3>(rotated, 3), Span<const uint32>(triangle, 3)));
    REQUIRE(cloth_solver::BuildLodConstraints(areaDirect.state, areaDirect.lod, areaData.config,
                                              areaLod.Value()->simMesh, allocator));
    const uint32 rotatedTriple[] = {1, 2, 0};
    CHECK(ConstraintTestSameIndices(areaDirect.lod.areas.particles,
                                    Span<const uint32>(rotatedTriple, 3)));
    REQUIRE(areaDirect.lod.areas.stiffnessIndices.Size() == 1);
    CHECK(areaDirect.lod.areas.stiffnessIndices[0] == 4);
}

// 기준 길이는 AddCloth 프레임(scale 2)의 x로 잰다. 중력 0에서 그 pose는 움직이지 않는다. LOD를 바꿔
// scale 1 skin으로 reset해도 기준 길이는 그대로라 spring이 천을 넓힌다.
TEST(ClothConstraint_RestLengthsFromAddFrame) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(ConstraintTestPrepare(data));
    REQUIRE(ConstraintTestAddLod(data, allocator, Span<const Vec3>(ConstraintTestSquare, 4),
                                 Span<const uint32>(ConstraintTestSquareIndices, 6), {}));
    REQUIRE(ConstraintTestAddLod(data, allocator, Span<const Vec3>(ConstraintTestSquare, 3),
                                 Span<const uint32>(ConstraintTestSquareIndices, 3), {}));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = ConstraintTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    frame.componentToWorld.scale = Vec3d(2.0, 2.0, 2.0);

    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    const Span<const Vec3> scaled = solver.Positions(0);
    REQUIRE(scaled.Size() == 4);
    for (usize i = 0; i < 4; ++i) {
        CHECK(scaled[i] == ConstraintTestSquare[i] * 2.0f);
    }

    frame.componentToWorld.scale = Vec3d(1.0, 1.0, 1.0);
    REQUIRE(solver.SetActiveLod(0, 1));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    CHECK(ConstraintTestDistance(solver.Positions(0), 0, 1) > 10.0f);
}

// 윗줄이 고정인 4 × 4 격자가 중력 아래 매달려도(강성 1, 반복 10) 세로 가장자리 길이가 기준 길이
// 근처에 머문다. 같은 입력의 두 solver는 비트 같다.
TEST(ClothConstraint_HangingGridHoldsLength) {
    SystemAllocator allocator;
    constexpr uint32 Side = 4;
    constexpr float Spacing = 10.0f;
    Vec3 grid[Side * Side];
    uint8 kinematic[Side * Side] = {};
    for (uint32 row = 0; row < Side; ++row) {
        for (uint32 column = 0; column < Side; ++column) {
            grid[row * Side + column] = Vec3(static_cast<float>(column) * Spacing, 0.0f,
                                             -static_cast<float>(row) * Spacing);
            kinematic[row * Side + column] = row == 0 ? 1 : 0;
        }
    }

    Array<uint32> indices(allocator);
    for (uint32 row = 0; row + 1 < Side; ++row) {
        for (uint32 column = 0; column + 1 < Side; ++column) {
            const uint32 a = row * Side + column;
            const uint32 b = a + 1;
            const uint32 c = a + Side;
            const uint32 d = c + 1;
            const uint32 cell[] = {a, b, c, c, b, d};
            REQUIRE(indices.TryAppend(Span<const uint32>(cell, 6)));
        }
    }

    ClothingData data(allocator);
    REQUIRE(ConstraintTestPrepare(data));
    REQUIRE(ConstraintTestAddLod(data, allocator, Span<const Vec3>(grid, Side * Side),
                                 indices.View(), Span<const uint8>(kinematic, Side * Side)));
    data.sharedConfig.iterationCount = 10;
    data.sharedConfig.maxIterationCount = 10;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = ConstraintTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.timeDependentIterations = false;

    ClothSolver first(allocator);
    ClothSolver second(allocator);
    REQUIRE(first.AddCloth(data, frame));
    REQUIRE(second.AddCloth(data, frame));
    REQUIRE(first.SetActiveLod(0, 0));
    REQUIRE(second.SetActiveLod(0, 0));
    constexpr uint32 StepCount = 60;
    for (uint32 step = 0; step < StepCount; ++step) {
        REQUIRE(first.Step(frame));
        REQUIRE(second.Step(frame));
    }

    CHECK(first.LastIterationCount() == 10);
    const Span<const Vec3> positions = first.Positions(0);
    const Span<const Vec3> other = second.Positions(0);
    for (usize i = 0; i < Side * Side; ++i) {
        CHECK(positions[i] == other[i]);
    }

    constexpr float AllowedStretch = 0.1f;
    for (uint32 row = 0; row + 1 < Side; ++row) {
        for (uint32 column = 0; column < Side; ++column) {
            const float length =
                ConstraintTestDistance(positions, row * Side + column, (row + 1) * Side + column);
            CHECK(length < Spacing * (1.0f + AllowedStretch));
            CHECK(length > Spacing * (1.0f - AllowedStretch));
        }
    }
}

// 실행 중 강성을 0·0으로 바꾸면 구속은 남지만 움직이지 않아 처음부터 0·0인 천과 비트 같다. 다시
// 1·1로 바꾸면 다음 Step부터 갈린다.
TEST(ClothConstraint_RuntimeStiffnessChange) {
    SystemAllocator allocator;
    const uint8 kinematic[] = {1, 1, 1, 0};
    const Vec3 lifted[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f),
                           Vec3(10.0f, 10.0f, 5.0f)};
    ClothingData changed(allocator);
    ClothingData unconstrained(allocator);
    ClothingData* const both[] = {&changed, &unconstrained};
    for (ClothingData* data : both) {
        REQUIRE(ConstraintTestPrepare(*data));
        REQUIRE(ConstraintTestAddLod(*data, allocator, Span<const Vec3>(lifted, 4),
                                     Span<const uint32>(ConstraintTestSquareIndices, 6),
                                     Span<const uint8>(kinematic, 4)));
    }

    const ClothWeightedValue off{0.0f, 0.0f};
    unconstrained.config.edgeStiffnessWeighted = off;
    unconstrained.config.bendingStiffnessWeighted = off;
    unconstrained.config.areaStiffnessWeighted = off;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = ConstraintTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);

    ClothSolver first(allocator);
    ClothSolver second(allocator);
    REQUIRE(first.AddCloth(changed, frame));
    REQUIRE(second.AddCloth(unconstrained, frame));
    REQUIRE(first.SetActiveLod(0, 0));
    REQUIRE(second.SetActiveLod(0, 0));
    ClothRuntimeSettings runtime = first.RuntimeSettings(0).Value();
    runtime.edgeStiffness = off;
    runtime.bendingStiffness = off;
    runtime.areaStiffness = off;
    REQUIRE(first.SetRuntimeSettings(0, runtime));
    constexpr uint32 StepCount = 5;
    for (uint32 step = 0; step < StepCount; ++step) {
        REQUIRE(first.Step(frame));
        REQUIRE(second.Step(frame));
    }

    for (usize i = 0; i < 4; ++i) {
        CHECK(first.Positions(0)[i] == second.Positions(0)[i]);
    }

    runtime.edgeStiffness = ClothWeightedValue{1.0f, 1.0f};
    REQUIRE(first.SetRuntimeSettings(0, runtime));
    REQUIRE(first.Step(frame));
    REQUIRE(second.Step(frame));
    CHECK(!(first.Positions(0)[3] == second.Positions(0)[3]));
}

// AddCloth의 n번째 할당이 실패하면 OutOfMemory이고 solver는 더하기 전 그대로다(천 수·첫 천 위치·
// 진행). 실패 번호를 늘려 가며 성공할 때까지 모든 할당 자리를 본다.
TEST(ClothConstraint_AddClothRollback) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    const Vec3 lifted[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f),
                           Vec3(5.0f, 5.0f, 7.0f)};
    const uint8 kinematic[] = {1, 1, 1, 0};
    ClothingData data(allocator);
    REQUIRE(ConstraintTestPrepare(data));
    REQUIRE(ConstraintTestAddLod(data, allocator, Span<const Vec3>(lifted, 4),
                                 Span<const uint32>(ConstraintTestSquareIndices, 6),
                                 Span<const uint8>(kinematic, 4)));
    ClothingData elements(allocator);
    REQUIRE(ConstraintTestPrepare(elements));
    elements.config.useBendingElements = true;
    REQUIRE(ConstraintTestAddLod(elements, allocator, Span<const Vec3>(lifted, 4),
                                 Span<const uint32>(ConstraintTestSquareIndices, 6),
                                 Span<const uint8>(kinematic, 4)));
    // CX3d 입자 표 번호 배열(tether 강성·배율, anim drive 강성·감쇠)과 CX3e 압력 요소 평균까지
    // 할당하는 천이다.
    ClothingData attached(allocator);
    REQUIRE(ConstraintTestPrepare(attached));
    REQUIRE(ConstraintTestAddLod(attached, allocator, Span<const Vec3>(lifted, 4),
                                 Span<const uint32>(ConstraintTestSquareIndices, 6),
                                 Span<const uint8>(kinematic, 4)));
    const float attachWeights[] = {0.0f, 0.25f, 0.5f, 1.0f};
    const ClothWeightTarget attachTargets[] = {
        ClothWeightTarget::TetherStiffness, ClothWeightTarget::TetherScale,
        ClothWeightTarget::AnimDriveStiffness, ClothWeightTarget::AnimDriveDamping,
        ClothWeightTarget::Pressure};
    for (ClothWeightTarget target : attachTargets) {
        REQUIRE(ConstraintTestAddMap(attached.lods[0].simMesh, allocator, target,
                                     Span<const float>(attachWeights, 4)));
    }

    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = ConstraintTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);

    const ClothingData* const sources[] = {&data, &elements, &attached};
    for (const ClothingData* added : sources) {
        ClothSolver solver(failing);
        failing.DisableFailure();
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        Vec3 before[4];
        for (usize i = 0; i < 4; ++i) {
            before[i] = solver.Positions(0)[i];
        }

        constexpr uint64 AttemptLimit = 10000;
        bool succeeded = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= AttemptLimit && !succeeded; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto result = solver.AddCloth(*added, frame);
            failing.DisableFailure();
            if (result) {
                succeeded = true;
                break;
            }

            ++failures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(solver.ClothCount() == 1);
            for (usize i = 0; i < 4; ++i) {
                CHECK(solver.Positions(0)[i] == before[i]);
            }
        }

        CHECK(succeeded);
        CHECK(failures > 0);
        CHECK(solver.ClothCount() == 2);
        REQUIRE(solver.SetActiveLod(1, 0));
        REQUIRE(solver.Step(frame));
    }
}

} // namespace cloth_constraint_tests_file
