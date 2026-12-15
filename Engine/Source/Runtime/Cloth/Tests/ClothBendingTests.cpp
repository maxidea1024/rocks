#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3c 시험이다(Docs/Design/ClothSimulation 9.5.5절): 각도·기울기, 요소 목록, rest
// angle, 색칠, buckled, 적용 golden, 강성 번호, 켜짐, 진행. Atan2 다항식은 Core 시험이 본다.
using namespace rocks;
namespace cloth_bending_tests_file {

namespace {

constexpr float BendingTestDelta = 1.0f / 60.0f;
constexpr float BendingTestFree = 1.0f;
constexpr float BendingTestPi = 3.1415926535897932f;
constexpr float BendingTestHalfPi = 1.5707963267948966f;
// 공유 가장자리 중점에서 맞은편 점까지 거리(5√2)다 — 이 높이로 세우면 90° 접힘이다.
constexpr float BendingTestFoldHeight = 7.0710678f;
constexpr double BendingTestAngleTolerance = 1.0e-5;

// 정사각형 두 삼각형이다. 요소는 (1, 2, 0, 3) 하나이고 Folded는 꼭짓점 3을 공유 가장자리 1–2
// 위로 90° 세운다(각도 +π/2).
const Vec3 BendingTestFlat[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f)};
const Vec3 BendingTestFolded[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                  Vec3(0.0f, 10.0f, 0.0f), Vec3(5.0f, 5.0f, BendingTestFoldHeight)};
const uint32 BendingTestSquareIndices[] = {0, 1, 2, 2, 1, 3};

// 단계 함수 시험용 입자 상태와 LOD 하나다(앞 offset칸은 원점·역질량 1).
struct BendingTestDirect {
    explicit BendingTestDirect(Allocator& allocator) noexcept : state(allocator), lod(allocator) {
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

bool BendingTestSameIndices(const Array<uint32>& actual, Span<const uint32> expected) noexcept {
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

bool BendingTestNear(double actual, double expected, double tolerance) noexcept {
    const double difference = actual - expected;
    return (difference < 0.0 ? -difference : difference) <= tolerance;
}

// 요소 e(입자 넷)의 각도를 positions로 잰다.
float BendingTestElementAngle(Span<const Vec3> positions, const Array<uint32>& particles,
                              usize element) noexcept {
    const uint32* corners = particles.Data() + element * 4;
    return cloth_solver::BendingAngle(positions[corners[0]], positions[corners[1]],
                                      positions[corners[2]], positions[corners[3]]);
}

bool BendingTestAddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target,
                       Span<const float> values) noexcept {
    auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!weights) {
        return false;
    }

    weights.Value()->target = target;
    return static_cast<bool>(weights.Value()->values.TryAppend(values));
}

// 굽힘 요소만 켜는 천 설정이다(가장자리·면적 끔).
void BendingTestElementsOnly(ClothConfig& config) noexcept {
    config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    config.bendingStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
    config.useBendingElements = true;
}

// 접힌 정사각형의 rest angle 하나를 flatness·FlatnessRatio map(비면 없음)으로 만든다.
bool BendingTestRest(Allocator& allocator, const ClothWeightedValue& flatness,
                     Span<const float> map, float& outRest) noexcept {
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!map.IsEmpty() &&
        !BendingTestAddMap(mesh, allocator, ClothWeightTarget::FlatnessRatio, map)) {
        return false;
    }

    BendingTestDirect direct(allocator);
    if (!direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                     Span<const uint32>(BendingTestSquareIndices, 6))) {
        return false;
    }

    BendingTestElementsOnly(data.config);
    data.config.flatnessRatio = flatness;
    if (!cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                           allocator) ||
        direct.lod.bendingElements.restAngles.Size() != 1) {
        return false;
    }

    outRest = direct.lod.bendingElements.restAngles[0];
    return true;
}

// 정점마다 법선 +z, 천 본 0 하나인 천 LOD를 더한다(kinematic이 참인 정점은 MaxDistance 0).
bool BendingTestAddLod(ClothingData& data, Allocator& allocator, Span<const Vec3> positions,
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
            !maxDistances.TryPushBack(fixed ? 0.0f : BendingTestFree)) {
            return false;
        }
    }

    return BendingTestAddMap(mesh, allocator, ClothWeightTarget::MaxDistance, maxDistances.View());
}

// 삼각형 0(꼭짓점 0·1·2)이 고정이고 꼭짓점 3만 움직이는 접힌 정사각형 천이다. 중력 0.
bool BendingTestFoldedCloth(ClothingData& data, Allocator& allocator) noexcept {
    const uint8 kinematic[] = {1, 1, 1, 0};
    data.config.useBendingElements = true;
    return data.usedBoneIndices.TryPushBack(0) &&
           BendingTestAddLod(data, allocator, Span<const Vec3>(BendingTestFolded, 4),
                             Span<const uint32>(BendingTestSquareIndices, 6),
                             Span<const uint8>(kinematic, 4));
}

ClothSolverFrame BendingTestFrame(Span<const Mat4> bones) noexcept {
    ClothSolverFrame frame;
    frame.deltaTime = BendingTestDelta;
    frame.boneMatrices = bones;
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    return frame;
}

float BendingTestSolverAngle(const ClothSolver& solver) noexcept {
    const Span<const Vec3> positions = solver.Positions(0);
    return cloth_solver::BendingAngle(positions[1], positions[2], positions[0], positions[3]);
}

} // namespace

// 평평 0, 위로 접힘 +π/2, 아래로 −π/2, 퇴화 삼각형 0, p = q 요소 π. 1e-8 < |C| < 1e-4인 작은
// 삼각형은 각도 0이지만 기울기는 0이 아니어서 적용하면 움직인다.
TEST(ClothBending_AngleAndGradients) {
    const Vec3* flat = BendingTestFlat;
    const Vec3* folded = BendingTestFolded;
    CHECK(cloth_solver::BendingAngle(flat[1], flat[2], flat[0], flat[3]) == 0.0f);
    CHECK(BendingTestNear(cloth_solver::BendingAngle(folded[1], folded[2], folded[0], folded[3]),
                          BendingTestHalfPi, BendingTestAngleTolerance));
    const Vec3 down(5.0f, 5.0f, -BendingTestFoldHeight);
    CHECK(BendingTestNear(cloth_solver::BendingAngle(folded[1], folded[2], folded[0], down),
                          -BendingTestHalfPi, BendingTestAngleTolerance));
    CHECK(cloth_solver::BendingAngle(folded[1], folded[2], Vec3(5.0f, 5.0f, 0.0f), folded[3]) ==
          0.0f);
    CHECK(cloth_solver::BendingAngle(folded[1], folded[2], folded[0], folded[0]) == BendingTestPi);

    // |C1| = 1e-6: GetSafeNormal은 0이고 SafeDivide는 단위 법선이다.
    const Vec3 tiny[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0e-3f, 0.0f, 0.0f),
                         Vec3(0.0f, 1.0e-3f, 0.0f), Vec3(5.0e-4f, 5.0e-4f, 7.0710678e-4f)};
    CHECK(cloth_solver::BendingAngle(tiny[1], tiny[2], tiny[0], tiny[3]) == 0.0f);
    Vec3 gradients[4];
    cloth_solver::BendingGradients(tiny[1], tiny[2], tiny[0], tiny[3], gradients);
    CHECK(gradients[0].LengthSquared() > 0.0f);

    SystemAllocator allocator;
    BendingTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(tiny, 4), {}));
    ClothBendingElements elements(allocator);
    const uint32 element[] = {1, 2, 0, 3};
    REQUIRE(elements.particles.TryAppend(Span<const uint32>(element, 4)));
    REQUIRE(elements.restAngles.TryPushBack(0.5f));
    REQUIRE(elements.buckled.TryPushBack(0));
    elements.stiffness.table[0] = 1.0f;
    cloth_solver::ApplyBendingElements(direct.state, elements);
    float denominator = 0.0f;
    for (usize k = 0; k < 4; ++k) {
        denominator += gradients[k].LengthSquared();
    }

    const float scale = -0.5f / denominator;
    for (usize k = 0; k < 4; ++k) {
        CHECK(direct.state.p[element[k]] == tiny[element[k]] - (scale * 1.0f) * gradients[k]);
    }

    CHECK(!(direct.state.p[3] == tiny[3]));
}

// 정사각형 요소 (1, 2, 0, 3), 비다양체 가장자리의 모든 쌍, 반대 감기 삼각형 둘의 p = q 요소. 네
// 입자 고정 요소만 버리고 순서는 그대로다.
TEST(ClothBending_ElementList) {
    SystemAllocator allocator;
    BendingTestDirect square(allocator);
    REQUIRE(square.Init(Span<const Vec3>(BendingTestFlat, 4),
                        Span<const uint32>(BendingTestSquareIndices, 6)));
    Array<uint32> squareElements(allocator);
    REQUIRE(cloth_solver::CollectAdjacentElements(square.lod, allocator, squareElements));
    const uint32 expectedSquare[] = {1, 2, 0, 3};
    CHECK(BendingTestSameIndices(squareElements, Span<const uint32>(expectedSquare, 4)));

    const Vec3 fan[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(5.0f, 10.0f, 0.0f),
                        Vec3(5.0f, -10.0f, 0.0f), Vec3(5.0f, 0.0f, 10.0f)};
    const uint32 fanIndices[] = {0, 1, 2, 1, 0, 3, 0, 1, 4};
    BendingTestDirect nonManifold(allocator);
    REQUIRE(nonManifold.Init(Span<const Vec3>(fan, 5), Span<const uint32>(fanIndices, 9)));
    Array<uint32> fanElements(allocator);
    REQUIRE(cloth_solver::CollectAdjacentElements(nonManifold.lod, allocator, fanElements));
    const uint32 expectedFan[] = {0, 1, 2, 3, 0, 1, 2, 4, 0, 1, 4, 3};
    CHECK(BendingTestSameIndices(fanElements, Span<const uint32>(expectedFan, 12)));

    const uint32 doubleIndices[] = {0, 1, 2, 1, 0, 2};
    BendingTestDirect doubled(allocator);
    REQUIRE(
        doubled.Init(Span<const Vec3>(BendingTestFlat, 3), Span<const uint32>(doubleIndices, 6)));
    Array<uint32> sameElements(allocator);
    REQUIRE(cloth_solver::CollectAdjacentElements(doubled.lod, allocator, sameElements));
    const uint32 expectedSame[] = {0, 1, 2, 2, 1, 2, 0, 0, 0, 2, 1, 1};
    CHECK(BendingTestSameIndices(sameElements, Span<const uint32>(expectedSame, 12)));

    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    BendingTestElementsOnly(data.config);
    for (uint32 i = 0; i < 4; ++i) {
        nonManifold.state.invM[i] = 0.0f;
    }

    REQUIRE(cloth_solver::BuildLodConstraints(nonManifold.state, nonManifold.lod, data.config,
                                              lod.Value()->simMesh, allocator));
    const ClothBendingElements& elements = nonManifold.lod.bendingElements;
    CHECK(elements.enabled);
    const uint32 trimmed[] = {0, 1, 2, 4, 0, 1, 4, 3};
    CHECK(BendingTestSameIndices(elements.particles, Span<const uint32>(trimmed, 8)));
    CHECK(elements.restAngles.Size() == 2 && elements.buckled.Size() == 2);
    CHECK(elements.stiffnessIndices.IsEmpty() && elements.bucklingIndices.IsEmpty());
}

// map 없는 low 1은 0(지름길), low 0.5는 각도의 절반, map은 (m(e0) + m(e1))의 평균이고 값은 자르지
// 않는다. 길이 다른 map은 없음이다. map이 있으면 low 1·high 0이어도 지름길을 타지 않는다.
TEST(ClothBending_RestAngles) {
    SystemAllocator allocator;
    const float angle = cloth_solver::BendingAngle(BendingTestFolded[1], BendingTestFolded[2],
                                                   BendingTestFolded[0], BendingTestFolded[3]);
    float rest = 0.0f;
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{1.0f, 1.0f}, {}, rest));
    CHECK(rest == 0.0f);
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{0.5f, 0.5f}, {}, rest));
    CHECK(rest == 0.5f * angle);
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{0.0f, 1.0f}, {}, rest));
    CHECK(rest == angle);

    const float averaged[] = {9.0f, 0.2f, 0.4f, 9.0f};
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{0.0f, 1.0f},
                            Span<const float>(averaged, 4), rest));
    CHECK(rest == (1.0f - (0.0f + ((1.0f - 0.0f) * (0.2f + 0.4f)) * 0.5f)) * angle);

    const float outside[] = {0.0f, 1.5f, -0.9f, 0.0f};
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{0.0f, 1.0f},
                            Span<const float>(outside, 4), rest));
    CHECK(rest == (1.0f - (0.0f + ((1.0f - 0.0f) * (1.5f + -0.9f)) * 0.5f)) * angle);

    const float shortMap[] = {0.0f, 0.0f, 0.0f};
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{1.0f, 0.0f},
                            Span<const float>(shortMap, 3), rest));
    CHECK(rest == 0.0f);

    const float full[] = {0.0f, 1.0f, 1.0f, 0.0f};
    REQUIRE(BendingTestRest(allocator, ClothWeightedValue{1.0f, 0.0f}, Span<const float>(full, 4),
                            rest));
    CHECK(rest == angle);
}

// 요소 수(셋)와 무관하게 색칠한다: (1, 3, 2, 8)은 A와 입자를 공유해 색 1, 떨어진 C는 색 0이라
// A·C·B 순서다. rest angle도 같이 옮겨진다.
TEST(ClothBending_AlwaysColored) {
    SystemAllocator allocator;
    const Vec3 positions[] = {
        Vec3(0.0f, 0.0f, 0.0f),    Vec3(10.0f, 0.0f, 0.0f),    Vec3(0.0f, 10.0f, 0.0f),
        Vec3(10.0f, 10.0f, 4.0f),  Vec3(100.0f, 0.0f, 0.0f),   Vec3(110.0f, 0.0f, 0.0f),
        Vec3(100.0f, 10.0f, 0.0f), Vec3(110.0f, 10.0f, -6.0f), Vec3(20.0f, 5.0f, 1.0f)};
    const uint32 indices[] = {0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7, 3, 1, 8};
    BendingTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(positions, 9), Span<const uint32>(indices, 15)));
    Array<uint32> collected(allocator);
    REQUIRE(cloth_solver::CollectAdjacentElements(direct.lod, allocator, collected));
    const uint32 listOrder[] = {1, 2, 0, 3, 1, 3, 2, 8, 5, 6, 4, 7};
    CHECK(BendingTestSameIndices(collected, Span<const uint32>(listOrder, 12)));

    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    BendingTestElementsOnly(data.config);
    REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config,
                                              lod.Value()->simMesh, allocator));
    const ClothBendingElements& elements = direct.lod.bendingElements;
    const uint32 coloredOrder[] = {1, 2, 0, 3, 5, 6, 4, 7, 1, 3, 2, 8};
    CHECK(BendingTestSameIndices(elements.particles, Span<const uint32>(coloredOrder, 12)));
    REQUIRE(elements.restAngles.Size() == 3);
    const Span<const Vec3> view(positions, 9);
    for (usize e = 0; e < 3; ++e) {
        CHECK(elements.restAngles[e] == BendingTestElementAngle(view, elements.particles, e));
    }

    CHECK(elements.restAngles[1] != elements.restAngles[2]);
}

// buckled = π − |각도(x)| < 비율 × (π − |rest|)다. 비율 0이면 거짓, 1이면 rest(π/4)보다 더 접힌
// x에서 참이다. p가 아니라 x로 잰다. buckled면 buckling 강성을 쓴다.
TEST(ClothBending_Buckled) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    BendingTestElementsOnly(data.config);
    data.config.flatnessRatio = ClothWeightedValue{0.5f, 0.5f};
    BendingTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                        Span<const uint32>(BendingTestSquareIndices, 6)));
    REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config,
                                              lod.Value()->simMesh, allocator));
    ClothBendingElements& elements = direct.lod.bendingElements;
    REQUIRE(elements.buckled.Size() == 1);

    elements.bucklingRatio = 0.0f;
    cloth_solver::InitBendingElements(direct.state, elements);
    CHECK(elements.buckled[0] == 0);
    elements.bucklingRatio = 1.0f;
    cloth_solver::InitBendingElements(direct.state, elements);
    CHECK(elements.buckled[0] == 1);

    // x 접힘·p 평평은 참, x 평평·p 접힘은 거짓이다.
    direct.state.p[3] = BendingTestFlat[3];
    cloth_solver::InitBendingElements(direct.state, elements);
    CHECK(elements.buckled[0] == 1);
    direct.state.x[3] = BendingTestFlat[3];
    direct.state.p[3] = BendingTestFolded[3];
    cloth_solver::InitBendingElements(direct.state, elements);
    CHECK(elements.buckled[0] == 0);

    // 굽힘 강성 0·buckling 강성 1: buckled면 움직이고 아니면 그대로다.
    elements.stiffness.table[0] = 0.0f;
    elements.bucklingStiffness.table[0] = 1.0f;
    cloth_solver::ApplyBendingElements(direct.state, elements);
    CHECK(direct.state.p[3] == BendingTestFolded[3]);
    direct.state.x[3] = BendingTestFolded[3];
    cloth_solver::InitBendingElements(direct.state, elements);
    REQUIRE(elements.buckled[0] == 1);
    cloth_solver::ApplyBendingElements(direct.state, elements);
    CHECK(!(direct.state.p[3] == BendingTestFolded[3]));
}

// 요소 하나의 네 입자 이동(같은 float 식), Δ의 π/4 자르기, 분모 0이면 그대로, 고정 입자는 비트가
// 그대로다.
TEST(ClothBending_ApplyGolden) {
    SystemAllocator allocator;
    BendingTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4), {}));
    const float inverseMasses[] = {0.0f, 1.0f, 0.5f, 0.3f};
    for (usize i = 0; i < 4; ++i) {
        direct.state.invM[i] = inverseMasses[i];
    }

    ClothBendingElements elements(allocator);
    const uint32 element[] = {1, 2, 0, 3};
    REQUIRE(elements.particles.TryAppend(Span<const uint32>(element, 4)));
    REQUIRE(elements.restAngles.TryPushBack(0.2f));
    REQUIRE(elements.buckled.TryPushBack(0));
    elements.stiffness.table[0] = 0.3f;

    const Vec3* start = BendingTestFolded;
    Vec3 gradients[4];
    cloth_solver::BendingGradients(start[1], start[2], start[0], start[3], gradients);
    const float angle = cloth_solver::BendingAngle(start[1], start[2], start[0], start[3]);
    const float denominator = ((inverseMasses[1] * gradients[0].LengthSquared() +
                                inverseMasses[2] * gradients[1].LengthSquared()) +
                               inverseMasses[0] * gradients[2].LengthSquared()) +
                              inverseMasses[3] * gradients[3].LengthSquared();

    cloth_solver::ApplyBendingElements(direct.state, elements);
    const float scale = (0.3f * (angle - 0.2f)) / denominator;
    for (usize k = 0; k < 4; ++k) {
        const uint32 particle = element[k];
        CHECK(direct.state.p[particle] ==
              start[particle] - (scale * inverseMasses[particle]) * gradients[k]);
    }

    CHECK(direct.state.p[0] == start[0]);

    // k = 1·rest 0이면 Δ = π/2가 π/4로 잘린다.
    for (usize i = 0; i < 4; ++i) {
        direct.state.p[i] = start[i];
    }

    elements.restAngles[0] = 0.0f;
    elements.stiffness.table[0] = 1.0f;
    cloth_solver::ApplyBendingElements(direct.state, elements);
    const float clamped = (BendingTestPi * 0.25f) / denominator;
    for (usize k = 0; k < 4; ++k) {
        const uint32 particle = element[k];
        CHECK(direct.state.p[particle] ==
              start[particle] - (clamped * inverseMasses[particle]) * gradients[k]);
    }

    // 네 점이 한 자리면 기울기·분모가 0이라 움직이지 않는다.
    const Vec3 same(1.0f, 2.0f, 3.0f);
    for (usize i = 0; i < 4; ++i) {
        direct.state.p[i] = same;
        direct.state.invM[i] = 1.0f;
    }

    cloth_solver::ApplyBendingElements(direct.state, elements);
    for (usize i = 0; i < 4; ++i) {
        CHECK(direct.state.p[i] == same);
    }
}

// 굽힘·buckling 번호는 공유 가장자리 (e0, e1)의 map 평균이다(offset 3). map이 한쪽에만 있으면
// HasWeightMap이 강성마다 따로다.
TEST(ClothBending_StiffnessIndices) {
    SystemAllocator allocator;
    constexpr uint32 Offset = 3;
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    ClothSimMesh& mesh = lod.Value()->simMesh;
    const float bendingWeights[] = {0.0f, 0.5f, 1.0f, 0.0f};
    REQUIRE(BendingTestAddMap(mesh, allocator, ClothWeightTarget::BendingStiffness,
                              Span<const float>(bendingWeights, 4)));
    BendingTestElementsOnly(data.config);
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 1.0f};
    data.config.bucklingStiffnessWeighted = ClothWeightedValue{0.0f, 1.0f};

    BendingTestDirect direct(allocator);
    REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                        Span<const uint32>(BendingTestSquareIndices, 6), Offset));
    REQUIRE(
        cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh, allocator));
    ClothBendingElements& elements = direct.lod.bendingElements;
    const uint32 shifted[] = {4, 5, 3, 6};
    CHECK(BendingTestSameIndices(elements.particles, Span<const uint32>(shifted, 4)));
    // (0.5 + 1) / 2 × 15 = 11.25의 버림이다.
    REQUIRE(elements.stiffnessIndices.Size() == 1);
    CHECK(elements.stiffnessIndices[0] == 11);
    CHECK(elements.bucklingIndices.IsEmpty());
    cloth_solver::PrepareStiffness(elements.stiffness, data.config.bendingStiffnessWeighted,
                                   BendingTestDelta, 1);
    cloth_solver::PrepareStiffness(elements.bucklingStiffness,
                                   data.config.bucklingStiffnessWeighted, BendingTestDelta, 1);
    CHECK(cloth_solver::UsesWeightMap(elements.stiffness));
    CHECK(!cloth_solver::UsesWeightMap(elements.bucklingStiffness));

    ClothingData bucklingData(allocator);
    auto bucklingLod = bucklingData.lods.TryEmplaceBack(allocator);
    REQUIRE(bucklingLod);
    const float bucklingWeights[] = {0.0f, 0.2f, 0.2f, 0.0f};
    REQUIRE(BendingTestAddMap(bucklingLod.Value()->simMesh, allocator,
                              ClothWeightTarget::BucklingStiffness,
                              Span<const float>(bucklingWeights, 4)));
    BendingTestElementsOnly(bucklingData.config);
    BendingTestDirect bucklingDirect(allocator);
    REQUIRE(bucklingDirect.Init(Span<const Vec3>(BendingTestFolded, 4),
                                Span<const uint32>(BendingTestSquareIndices, 6)));
    REQUIRE(cloth_solver::BuildLodConstraints(bucklingDirect.state, bucklingDirect.lod,
                                              bucklingData.config, bucklingLod.Value()->simMesh,
                                              allocator));
    const ClothBendingElements& bucklingElements = bucklingDirect.lod.bendingElements;
    CHECK(bucklingElements.stiffnessIndices.IsEmpty());
    REQUIRE(bucklingElements.bucklingIndices.Size() == 1);
    CHECK(bucklingElements.bucklingIndices[0] == 3);
    CHECK(bucklingElements.stiffness.tableSize == 1);
    CHECK(bucklingElements.bucklingStiffness.tableSize == ClothStiffness::TableCapacity);
}

// 굽힘 0·buckling > 0이면 요소가 켜지고 굽힘 spring은 없다. useBendingElements 거짓이면 요소가
// 없다. 둘 다 0이면 켜지지 않는다.
TEST(ClothBending_Enable) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    auto lod = data.lods.TryEmplaceBack(allocator);
    REQUIRE(lod);
    ClothSimMesh& mesh = lod.Value()->simMesh;
    BendingTestElementsOnly(data.config);

    {
        BendingTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                            Span<const uint32>(BendingTestSquareIndices, 6)));
        data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        data.config.bucklingStiffnessWeighted = ClothWeightedValue{0.0f, 0.5f};
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        CHECK(direct.lod.bendingElements.enabled);
        CHECK(direct.lod.bendingElements.restAngles.Size() == 1);
        CHECK(!direct.lod.bendingSprings.enabled);
    }

    {
        BendingTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                            Span<const uint32>(BendingTestSquareIndices, 6)));
        data.config.bucklingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        CHECK(!direct.lod.bendingElements.enabled);
        CHECK(direct.lod.bendingElements.particles.IsEmpty());
    }

    {
        BendingTestDirect direct(allocator);
        REQUIRE(direct.Init(Span<const Vec3>(BendingTestFolded, 4),
                            Span<const uint32>(BendingTestSquareIndices, 6)));
        data.config.bendingStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        data.config.useBendingElements = false;
        REQUIRE(cloth_solver::BuildLodConstraints(direct.state, direct.lod, data.config, mesh,
                                                  allocator));
        CHECK(!direct.lod.bendingElements.enabled);
        CHECK(direct.lod.bendingElements.particles.IsEmpty());
        CHECK(direct.lod.bendingSprings.enabled);
    }
}

// 꼭짓점 3만 움직이는 90° 접힘이 평평함 1에서 평평해지고 평평함 0에서 접힌 채 머문다. 같은 입력의
// 두 solver는 비트 같다.
TEST(ClothBending_FoldFlattens) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = BendingTestFrame(Span<const Mat4>(bones, 1));
    constexpr uint32 StepCount = 120;
    constexpr float FlatTolerance = 0.05f;

    ClothingData flatten(allocator);
    REQUIRE(BendingTestFoldedCloth(flatten, allocator));
    flatten.config.flatnessRatio = ClothWeightedValue{1.0f, 1.0f};
    ClothSolver first(allocator);
    ClothSolver second(allocator);
    REQUIRE(first.AddCloth(flatten, frame));
    REQUIRE(second.AddCloth(flatten, frame));
    REQUIRE(first.SetActiveLod(0, 0));
    REQUIRE(second.SetActiveLod(0, 0));
    for (uint32 step = 0; step < StepCount; ++step) {
        REQUIRE(first.Step(frame));
        REQUIRE(second.Step(frame));
    }

    const float flattened = BendingTestSolverAngle(first);
    CHECK(flattened < FlatTolerance && flattened > -FlatTolerance);
    for (usize i = 0; i < 4; ++i) {
        CHECK(first.Positions(0)[i] == second.Positions(0)[i]);
    }

    ClothingData keep(allocator);
    REQUIRE(BendingTestFoldedCloth(keep, allocator));
    keep.config.flatnessRatio = ClothWeightedValue{0.0f, 0.0f};
    ClothSolver kept(allocator);
    REQUIRE(kept.AddCloth(keep, frame));
    REQUIRE(kept.SetActiveLod(0, 0));
    for (uint32 step = 0; step < StepCount; ++step) {
        REQUIRE(kept.Step(frame));
    }

    CHECK(BendingTestNear(BendingTestSolverAngle(kept), BendingTestHalfPi, 1.0e-3));
}

// 실행 중 굽힘 강성·buckling 비율 변경이 다음 Step에 반영된다(rest π/4, 처음엔 굽힘 0·buckling 1·
// 비율 0이라 그대로다).
TEST(ClothBending_RuntimeChanges) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = BendingTestFrame(Span<const Mat4>(bones, 1));
    constexpr float MovedMargin = 0.01f;

    for (uint32 variant = 0; variant < 2; ++variant) {
        ClothingData data(allocator);
        REQUIRE(BendingTestFoldedCloth(data, allocator));
        data.config.flatnessRatio = ClothWeightedValue{0.5f, 0.5f};
        data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
        data.config.bucklingStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        data.config.bucklingRatio = 0.0f;
        ClothSolver solver(allocator);
        REQUIRE(solver.AddCloth(data, frame));
        REQUIRE(solver.SetActiveLod(0, 0));
        REQUIRE(solver.Step(frame));
        REQUIRE(solver.Step(frame));
        for (usize i = 0; i < 4; ++i) {
            CHECK(solver.Positions(0)[i] == BendingTestFolded[i]);
        }

        if (variant == 0) {
            data.config.bendingStiffnessWeighted = ClothWeightedValue{1.0f, 1.0f};
        } else {
            data.config.bucklingRatio = 1.0f;
        }

        REQUIRE(solver.Step(frame));
        CHECK(BendingTestSolverAngle(solver) < BendingTestHalfPi - MovedMargin);
    }
}

// LOD 1(요소 없는 삼각형 하나)로 바꾸면 LOD 0의 요소(평평함 1)를 적용하지 않아 LOD 1이 그대로다.
TEST(ClothBending_ActiveLodOnly) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = BendingTestFrame(Span<const Mat4>(bones, 1));
    ClothingData data(allocator);
    REQUIRE(BendingTestFoldedCloth(data, allocator));
    data.config.flatnessRatio = ClothWeightedValue{1.0f, 1.0f};
    REQUIRE(BendingTestAddLod(data, allocator, Span<const Vec3>(BendingTestFlat, 3),
                              Span<const uint32>(BendingTestSquareIndices, 3), {}));
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 1));
    REQUIRE(solver.Step(frame));
    REQUIRE(solver.Step(frame));
    const Span<const Vec3> positions = solver.Positions(0);
    REQUIRE(positions.Size() == 3);
    for (usize i = 0; i < 3; ++i) {
        CHECK(positions[i] == BendingTestFlat[i]);
    }

    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    CHECK(BendingTestSolverAngle(solver) < BendingTestHalfPi);
}

} // namespace cloth_bending_tests_file
