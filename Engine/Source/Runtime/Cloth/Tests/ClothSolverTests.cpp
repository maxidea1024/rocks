#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothMath.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX3a 시험이다(Docs/Design/ClothSimulation 9.2.9절): skin 역순 합, sim 삼각형 목록,
// 질량 세 방식과 고정 입자, 활성화 reset, 자유 낙하·감쇠, 중력 세 갈래, 반복·substep 수, 고정 입자
// 보간, 지역 감쇠, delta 0, 법선, 결정성, 오류.
using namespace rocks;
namespace cloth_solver_tests_file {

namespace {

constexpr float SolverTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(고정 문턱 0.1 이상 — 최대 거리 구속이 닿지 않게 크다).
constexpr float SolverTestFree = 1000.0f;
constexpr float SolverTestTolerance = 1.0e-4f;
constexpr double SolverTestLn2 = 0.69314718055994530942;

// 한 변 10 cm 정사각형 두 삼각형(감김 +z)과 쓰이지 않는 정점 4다.
const Vec3 SolverTestSquare[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                 Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f),
                                 Vec3(50.0f, 50.0f, 0.0f)};
const uint32 SolverTestSquareIndices[] = {0, 1, 2, 2, 1, 3};
const Vec3 SolverTestTriangle[] = {Vec3(0.0f, 0.0f, 100.0f), Vec3(10.0f, 0.0f, 100.0f),
                                   Vec3(0.0f, 10.0f, 100.0f)};
const uint32 SolverTestTriangleIndices[] = {0, 1, 2};
const float SolverTestTriangleFree[] = {SolverTestFree, SolverTestFree, SolverTestFree};

// 천 LOD 하나를 더한다. 정점마다 법선 +z, 천 본 0 하나(weight 1)다. maxDistances가 비면 MaxDistance
// map을 두지 않는다.
bool SolverTestAddLod(ClothingData& data, Allocator& allocator, Span<const Vec3> positions,
                      Span<const uint32> indices, Span<const float> maxDistances) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    if (!mesh.positions.TryAppend(positions) || !mesh.indices.TryAppend(indices)) {
        return false;
    }

    for (usize i = 0; i < positions.Size(); ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones)) {
            return false;
        }
    }

    if (!maxDistances.IsEmpty()) {
        auto weights = mesh.weightMaps.TryEmplaceBack(allocator);
        if (!weights) {
            return false;
        }

        weights.Value()->target = ClothWeightTarget::MaxDistance;
        if (!weights.Value()->values.TryAppend(maxDistances)) {
            return false;
        }
    }

    return true;
}

// 천 본 0 = 메시 본 0인 천 데이터 값을 놓는다(감쇠 0 — 시험마다 바꾼다). 적분만 보도록 9.4절 구속을
// 끈다.
bool SolverTestPrepare(ClothingData& data) noexcept {
    data.config.dampingCoefficient = 0.0f;
    data.config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    return static_cast<bool>(data.usedBoneIndices.TryPushBack(0));
}

ClothSolverFrame SolverTestFrame(const Mat4* bones, usize count, float delta) noexcept {
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.deltaTime = delta;
    frame.boneMatrices = Span<const Mat4>(bones, count);
    return frame;
}

bool SolverTestSame(Span<const Vec3> actual, Span<const Vec3> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize i = 0; i < actual.Size(); ++i) {
        if (!(actual[i] == expected[i])) {
            return false;
        }
    }

    return true;
}

bool SolverTestNear(float actual, float expected, float tolerance) noexcept {
    const float difference = actual > expected ? actual - expected : expected - actual;
    return difference <= tolerance;
}

// 단계 함수 시험용 입자 상태다. LOD 하나가 [0, count) 구간이다.
struct SolverTestDirect {
    SolverTestDirect(Allocator& allocator, const ClothingData& data) noexcept
        : state(allocator), cloth(allocator) {
        cloth.data = &data;
    }

    bool Resize(Allocator& allocator, uint32 count) noexcept {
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

        for (uint32 i = 0; i < count; ++i) {
            state.m[i] = 1.0f;
            state.invM[i] = 1.0f;
        }

        auto lod = cloth.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        lod.Value()->offset = 0;
        lod.Value()->count = count;
        // 압력 배열은 AddCloth처럼 잡는다(삼각형이 없어 요소 힘은 0개, 입자 가속도는 count개).
        const ClothSimMesh mesh(allocator);
        return static_cast<bool>(cloth_solver::BuildLodVelocityField(*lod.Value(), mesh));
    }

    ClothSolverState state;
    ClothSolverCloth cloth;
};

} // namespace

// 영향 셋 정점은 마지막 영향부터 더한다: (−1e8 + 1e8) + 1 = 1(앞에서부터면 0). 영향 둘 정점은
// 회전·이동 본의 가중 합이고 componentToWorld scale 2다(solver 원점 0·배율 1). 법선도 같은 합 뒤
// 정규화다.
TEST(ClothSolver_SkinSumsInfluencesInReverse) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 2.0f, 3.0f)};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(positions, 2), {}, {}));
    const int32 usedBones[] = {3, 0, 1, 2};
    REQUIRE(data.usedBoneIndices.TryAppend(Span<const int32>(usedBones, 4)));
    ClothSimMesh& mesh = data.lods[0].simMesh;
    mesh.normals[1] = Vec3(1.0f, 0.0f, 0.0f);
    ClothVertexBones three;
    three.influenceCount = 3;
    three.boneIndices[0] = 1;
    three.boneIndices[1] = 2;
    three.boneIndices[2] = 3;
    three.boneWeights[0] = 1.0f;
    three.boneWeights[1] = 1.0f;
    three.boneWeights[2] = 1.0f;
    mesh.boneData[0] = three;
    ClothVertexBones two;
    two.influenceCount = 2;
    two.boneIndices[0] = 1;
    two.boneIndices[1] = 0;
    two.boneWeights[0] = 0.25f;
    two.boneWeights[1] = 0.75f;
    mesh.boneData[1] = two;

    // 메시 본 3은 x → y 회전이다(행 벡터: (x, y, z) → (−y, x, z)).
    const Mat4 bones[] = {
        Mat4::Translation(Vec3(1.0f, 0.0f, 0.0f)), Mat4::Translation(Vec3(1.0e8f, 0.0f, 0.0f)),
        Mat4::Translation(Vec3(-1.0e8f, 0.0f, 0.0f)),
        Mat4::FromRows(Vec4(0.0f, 1.0f, 0.0f, 0.0f), Vec4(-1.0f, 0.0f, 0.0f, 0.0f),
                       Vec4(0.0f, 0.0f, 1.0f, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f))};
    ClothSolverFrame frame = SolverTestFrame(bones, 4, 0.0f);
    frame.componentToWorld.scale = Vec3d(2.0, 2.0, 2.0);

    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, frame);
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    const Vec3 expected[] = {Vec3(2.0f, 0.0f, 0.0f), Vec3(-2.0f, 2.5f, 6.0f)};
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(expected, 2)));

    Vec3 skinned[2];
    Vec3 normals[2];
    const Transform3f componentToSolver = cloth_solver::ComponentToSolver(
        frame.componentToWorld, frame.solverOrigin, frame.solverScale);
    cloth_solver::SkinLod(data, mesh, frame, componentToSolver, Span<Vec3>(skinned, 2),
                          Span<Vec3>(normals, 2));
    CHECK(skinned[0] == expected[0] && skinned[1] == expected[1]);
    CHECK(normals[0] == cloth_math::GetSafeNormal(Vec3(0.0f, 0.0f, 6.0f)));
    CHECK(normals[1] == cloth_math::GetSafeNormal(Vec3(0.5f, 1.5f, 0.0f)));
}

// 같은 정점이 둘 이상인 삼각형은 뒤에서부터 지우고 마지막 삼각형을 그 자리로 옮긴다. 그 목록
// 순서로 질량(면적 1/3씩)·법선이 쌓인다.
TEST(ClothSolver_CullsDegenerateTrianglesBySwap) {
    SystemAllocator allocator;
    ClothSimMesh mesh(allocator);
    const uint32 indices[] = {0, 1, 2, 1, 1, 3, 2, 1, 3, 4, 4, 4, 2, 3, 4};
    REQUIRE(mesh.indices.TryAppend(Span<const uint32>(indices, 15)));
    Array<uint32> triangles(allocator);
    REQUIRE(cloth_solver::BuildSimTriangles(mesh, triangles));
    const uint32 expectedTriangles[] = {0, 1, 2, 2, 3, 4, 2, 1, 3};
    REQUIRE(triangles.Size() == 9);
    for (usize i = 0; i < 9; ++i) {
        CHECK(triangles[i] == expectedTriangles[i]);
    }

    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f),  Vec3(10.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f),
                              Vec3(0.0f, 20.0f, 0.0f), Vec3(50.0f, 50.0f, 0.0f)};
    const float free[] = {SolverTestFree, SolverTestFree, SolverTestFree,
                          SolverTestFree, SolverTestFree, SolverTestFree};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(positions, 6),
                             Span<const uint32>(indices, 15), Span<const float>(free, 6)));
    data.config.massMode = ClothMassMode::TotalMass;
    data.config.totalMass = 1.5f;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, SolverTestFrame(bones, 1, 0.0f));
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));

    // 세 삼각형 모두 면적 50, 전체 150 → 밀도 0.01이다.
    const float third = 50.0f / 3.0f;
    const float density = 1.5f / 150.0f;
    const float expectedMasses[] = {
        third * density,           (third + third) * density, ((third + third) + third) * density,
        (third + third) * density, third * density,           data.config.minPerParticleMass};
    const Span<const float> masses = solver.Masses(0);
    REQUIRE(masses.Size() == 6);
    for (usize i = 0; i < 6; ++i) {
        CHECK(masses[i] == expectedMasses[i]);
    }

    const Vec3 face = cloth_math::GetSafeNormal(Vec3(0.0f, 0.0f, -100.0f));
    const Vec3 expectedNormals[] = {cloth_math::GetSafeNormal(face),
                                    cloth_math::GetSafeNormal(face + face),
                                    cloth_math::GetSafeNormal((face + face) + face),
                                    cloth_math::GetSafeNormal(face + face),
                                    cloth_math::GetSafeNormal(face),
                                    Vec3(0.0f, 0.0f, 0.0f)};
    CHECK(SolverTestSame(solver.Normals(0), Span<const Vec3>(expectedNormals, 6)));
}

// 세 질량 방식(면적은 AddCloth 프레임 skin pose — scale 2면 4배), 쓰이지 않은 정점의 하한,
// MaxDistance 0.05·0.1·0.2의 고정·동적·동적, map 없으면 모두 고정, 통계 수.
TEST(ClothSolver_MassModesAndKinematicParticles) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = SolverTestFrame(bones, 1, 0.0f);
    frame.componentToWorld.scale = Vec3d(2.0, 2.0, 2.0);
    const float maxDistances[] = {0.05f, 0.1f, 0.2f, SolverTestFree, SolverTestFree};

    // scale 2 정사각형: 삼각형마다 면적 200, 전체 400이다.
    const float third = 200.0f / 3.0f;
    const float areas[] = {third, third + third, third + third, third, 0.0f};
    const ClothMassMode modes[] = {ClothMassMode::UniformMass, ClothMassMode::TotalMass,
                                   ClothMassMode::Density};
    for (const ClothMassMode mode : modes) {
        ClothingData data(allocator);
        REQUIRE(SolverTestPrepare(data));
        REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 5),
                                 Span<const uint32>(SolverTestSquareIndices, 6),
                                 Span<const float>(maxDistances, 5)));
        data.config.massMode = mode;
        data.config.uniformMass = 0.5f;
        data.config.totalMass = 2.0f;
        data.config.density = 0.35f;
        ClothSolver solver(allocator);
        auto cloth = solver.AddCloth(data, frame);
        REQUIRE(cloth);
        REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
        const Span<const float> masses = solver.Masses(0);
        const Span<const float> inverseMasses = solver.InverseMasses(0);
        REQUIRE(masses.Size() == 5 && inverseMasses.Size() == 5);
        const float floor = data.config.minPerParticleMass;
        for (usize i = 0; i < 5; ++i) {
            float expected = floor;
            if (i < 4) {
                if (mode == ClothMassMode::UniformMass) {
                    expected = 0.5f;
                } else if (mode == ClothMassMode::TotalMass) {
                    expected = areas[i] * (2.0f / 400.0f);
                } else {
                    expected = areas[i] * (0.35f / (100.0f * 100.0f));
                }
            }

            CHECK(masses[i] == expected);
            CHECK(inverseMasses[i] == (i == 0 ? 0.0f : 1.0f / expected));
        }

        CHECK(solver.KinematicParticleCount(0, 0) == 1);
        CHECK(solver.DynamicParticleCount(0, 0) == 4);
    }

    ClothingData unpainted(allocator);
    REQUIRE(SolverTestPrepare(unpainted));
    REQUIRE(SolverTestAddLod(unpainted, allocator, Span<const Vec3>(SolverTestSquare, 5),
                             Span<const uint32>(SolverTestSquareIndices, 6), {}));
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(unpainted, frame);
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    CHECK(solver.KinematicParticleCount(0, 0) == 5);
    CHECK(solver.DynamicParticleCount(0, 0) == 0);
    for (const float inverseMass : solver.InverseMasses(0)) {
        CHECK(inverseMass == 0.0f);
    }
}

// 프레임 A로 더하고 프레임 B로 첫 Step을 하면 B의 skin에서 정지 상태로 출발한다(중력·감쇠 0). LOD를
// 끄고 다시 켜거나 다른 LOD로 바꾸면 그 프레임 skin으로 reset이다. 고정 입자는 skin을 따라간다.
TEST(ClothSolver_ActivationResetsToFrameSkin) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    const float maxDistances[] = {0.0f, SolverTestFree, SolverTestFree, SolverTestFree};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 4),
                             Span<const uint32>(SolverTestSquareIndices, 6),
                             Span<const float>(maxDistances, 4)));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                             Span<const uint32>(SolverTestTriangleIndices, 3),
                             Span<const float>(SolverTestTriangleFree, 3)));

    Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = SolverTestFrame(bones, 1, SolverTestDelta);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, frame);
    REQUIRE(cloth);
    CHECK(solver.ActiveLod(0) == ClothNoLod);
    CHECK(solver.Positions(0).IsEmpty());
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(SolverTestSquare, 4)));

    const auto moved = [](const Vec3* source, usize count, float z, Vec3* out) noexcept {
        for (usize i = 0; i < count; ++i) {
            out[i] = source[i] + Vec3(0.0f, 0.0f, z);
        }
    };

    Vec3 expected[4];
    bones[0] = Mat4::Translation(Vec3(0.0f, 0.0f, 5.0f));
    REQUIRE(solver.Step(frame));
    moved(SolverTestSquare, 4, 5.0f, expected);
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(expected, 4)));

    // 이어서 진행하면 동적 입자는 정지한 채이고 고정 입자(정점 0)만 skin을 따라간다.
    bones[0] = Mat4::Translation(Vec3(0.0f, 0.0f, 9.0f));
    REQUIRE(solver.Step(frame));
    expected[0] = SolverTestSquare[0] + Vec3(0.0f, 0.0f, 9.0f);
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(expected, 4)));

    REQUIRE(solver.SetActiveLod(cloth.Value(), ClothNoLod));
    CHECK(solver.Positions(0).IsEmpty());
    CHECK(solver.KinematicParticleCount(0, solver.ActiveLod(0)) == 0);
    REQUIRE(solver.Step(frame));

    bones[0] = Mat4::Translation(Vec3(0.0f, 0.0f, 20.0f));
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    REQUIRE(solver.Step(frame));
    moved(SolverTestSquare, 4, 20.0f, expected);
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(expected, 4)));

    bones[0] = Mat4::Translation(Vec3(0.0f, 0.0f, 30.0f));
    REQUIRE(solver.SetActiveLod(cloth.Value(), 1));
    REQUIRE(solver.Step(frame));
    moved(SolverTestTriangle, 3, 30.0f, expected);
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(expected, 3)));
    CHECK(solver.ActiveLod(0) == 1);
    CHECK(solver.DynamicParticleCount(0, solver.ActiveLod(0)) == 3);
}

// bounds(13.3.10절): 천이 없거나 진행 전이면 (L, 0, 0), 진행한 LOD 입자의 상자·구를 L·s로 옮긴다.
// 기대 값은 시험 안에서 같은 식(float 상자·반지름, double 배율)으로 계산한다.
TEST(ClothSolver_CalculateBounds) {
    SystemAllocator allocator;
    ClothSolver empty(allocator);
    const BoxSphereBounds<double> none = empty.CalculateBounds();
    CHECK(none.origin == Vec3d(0.0, 0.0, 0.0) && none.boxExtent == Vec3d(0.0, 0.0, 0.0) &&
          none.sphereRadius == 0.0);

    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    const float maxDistances[] = {0.0f, SolverTestFree, SolverTestFree, SolverTestFree};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 4),
                             Span<const uint32>(SolverTestSquareIndices, 6),
                             Span<const float>(maxDistances, 4)));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                             Span<const uint32>(SolverTestTriangleIndices, 3),
                             Span<const float>(SolverTestTriangleFree, 3)));
    Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = SolverTestFrame(bones, 1, SolverTestDelta);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    frame.solverOrigin = Vec3d(100.0, -20.0, 5.0);
    frame.solverScale = 2.0;
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    // 진행 전에는 진행한 LOD가 없다.
    const BoxSphereBounds<double> before = solver.CalculateBounds();
    CHECK(before.origin == frame.solverOrigin && before.sphereRadius == 0.0);

    REQUIRE(solver.SetActiveLod(1, 1));
    REQUIRE(solver.Step(frame));
    const Span<const Vec3> first = solver.Positions(0);
    const Span<const Vec3> second = solver.Positions(1);
    REQUIRE(first.Size() == 4 && second.Size() == 3);
    const float largest = NumericLimits<float>::Max();
    Vec3 low(largest, largest, largest);
    Vec3 high(-largest, -largest, -largest);
    const auto grow = [&](Span<const Vec3> points) noexcept {
        for (const Vec3& x : points) {
            low = Vec3(x.x <= low.x ? x.x : low.x, x.y <= low.y ? x.y : low.y,
                       x.z <= low.z ? x.z : low.z);
            high = Vec3(x.x >= high.x ? x.x : high.x, x.y >= high.y ? x.y : high.y,
                        x.z >= high.z ? x.z : high.z);
        }
    };
    grow(first);
    grow(second);
    const Vec3 size = high - low;
    const Vec3 center = size * 0.5f + low;
    float squared = 0.0f;
    const auto radius = [&](Span<const Vec3> points) noexcept {
        for (const Vec3& x : points) {
            const Vec3 d = x - center;
            const float length = d.x * d.x + d.y * d.y + d.z * d.z;
            squared = length >= squared ? length : squared;
        }
    };
    radius(first);
    radius(second);
    const BoxSphereBounds<double> bounds = solver.CalculateBounds();
    const Vec3d expectedOrigin =
        frame.solverOrigin + Vec3d(static_cast<double>(static_cast<float>(center.x * 2.0)),
                                   static_cast<double>(static_cast<float>(center.y * 2.0)),
                                   static_cast<double>(static_cast<float>(center.z * 2.0)));
    CHECK(bounds.origin == expectedOrigin);
    CHECK(bounds.boxExtent == Vec3d(static_cast<double>(size.x * 0.5f) * 2.0,
                                    static_cast<double>(size.y * 0.5f) * 2.0,
                                    static_cast<double>(size.z * 0.5f) * 2.0));
    CHECK(bounds.sphereRadius == static_cast<double>(math::Sqrt(squared)) * 2.0);
    // 두 천 입자가 모두 들었다(천 1은 월드 z = 100이라 상자 z 반 크기가 50이다).
    CHECK(bounds.boxExtent.z > 45.0);

    // 진행한 LOD를 끄고 진행하면 그 천은 빠진다.
    REQUIRE(solver.SetActiveLod(1, ClothNoLod));
    REQUIRE(solver.Step(frame));
    const BoxSphereBounds<double> single = solver.CalculateBounds();
    CHECK(single.boxExtent.z < 1.0);
}

// 감쇠 0이면 한 스텝 뒤 x = x0 + (g dt) dt(적분 식 그대로), 감쇠 0.01이면 x = x0 + g dt ×
// integrated, 감쇠 1이면 움직이지 않는다.
TEST(ClothSolver_FreeFallAndDamping) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SolverTestFrame(bones, 1, SolverTestDelta);
    const float dampings[] = {0.0f, 0.01f, 1.0f};
    for (const float damping : dampings) {
        ClothingData data(allocator);
        REQUIRE(SolverTestPrepare(data));
        REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                                 Span<const uint32>(SolverTestTriangleIndices, 3),
                                 Span<const float>(SolverTestTriangleFree, 3)));
        data.config.dampingCoefficient = damping;
        // 자유 낙하 식에는 공기 힘이 없다(12.2절 공기역학을 끈다).
        data.config.drag = ClothWeightedValue{0.0f, 0.0f};
        data.config.lift = ClothWeightedValue{0.0f, 0.0f};
        ClothSolver solver(allocator);
        auto cloth = solver.AddCloth(data, frame);
        REQUIRE(cloth);
        REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
        REQUIRE(solver.Step(frame));
        const Span<const Vec3> x = solver.Positions(0);
        REQUIRE(x.Size() == 3);
        const Vec3 velocity = frame.gravity * SolverTestDelta;
        if (damping == 0.0f) {
            for (usize i = 0; i < 3; ++i) {
                CHECK(x[i] == SolverTestTriangle[i] + velocity * SolverTestDelta);
            }

            // 두 번째 스텝: x2 = x1 + (v1 + g dt) dt ≈ x0 + 3 g dt².
            REQUIRE(solver.Step(frame));
            const float expectedZ = SolverTestTriangle[0].z +
                                    3.0f * frame.gravity.z * SolverTestDelta * SolverTestDelta;
            CHECK(SolverTestNear(solver.Positions(0)[0].z, expectedZ, SolverTestTolerance));
        } else if (damping < 1.0f) {
            const double logValue =
                deterministic::Log2(1.0 - static_cast<double>(damping)) * SolverTestLn2 * 60.0;
            const double powDt = deterministic::Pow(1.0 - static_cast<double>(damping),
                                                    60.0 * static_cast<double>(SolverTestDelta));
            const double integrated = (powDt - 1.0) / logValue;
            const float expectedZ =
                SolverTestTriangle[0].z + static_cast<float>(velocity.z * integrated);
            CHECK(SolverTestNear(x[0].z, expectedZ, SolverTestTolerance));
            CHECK(x[0].z > SolverTestTriangle[0].z + velocity.z * SolverTestDelta);
        } else {
            CHECK(SolverTestSame(x, Span<const Vec3>(SolverTestTriangle, 3)));
        }
    }
}

// 기본은 천 override 값, override 꺼짐이면 frame 중력 × gravityScale, interactor override(허용
// 거짓)이면 천 override가 켜져 있어도 frame 중력 × gravityScale이다. gravityMultiplier를 곱한다.
TEST(ClothSolver_GravitySelection) {
    ClothConfig config;
    config.useGravityOverride = true;
    config.gravity = Vec3(0.0f, 0.0f, -500.0f);
    config.gravityScale = 2.0f;
    ClothSolverFrame frame;
    // 이 시험 값은 smoothing 없는 delta 기준이다(10.2.2절).
    frame.timeStepSmoothing = false;
    frame.gravity = Vec3(0.0f, 0.0f, -100.0f);
    CHECK(cloth_solver::ClothGravity(config, frame) == Vec3(0.0f, 0.0f, -500.0f));

    config.useGravityOverride = false;
    CHECK(cloth_solver::ClothGravity(config, frame) == Vec3(0.0f, 0.0f, -200.0f));

    config.useGravityOverride = true;
    frame.clothGravityOverrideAllowed = false;
    CHECK(cloth_solver::ClothGravity(config, frame) == Vec3(0.0f, 0.0f, -200.0f));

    frame.gravityMultiplier = 2.0f;
    CHECK(cloth_solver::ClothGravity(config, frame) == Vec3(0.0f, 0.0f, -400.0f));
    frame.clothGravityOverrideAllowed = true;
    CHECK(cloth_solver::ClothGravity(config, frame) == Vec3(0.0f, 0.0f, -1000.0f));
}

// 반복 수 = clamp(floor(60 × delta × 설정 + 0.5), 1, 최대)다. 22.5는 23(짝수 반올림이면 22)이다.
TEST(ClothSolver_IterationAndSubstepCounts) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                             Span<const uint32>(SolverTestTriangleIndices, 3),
                             Span<const float>(SolverTestTriangleFree, 3)));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = SolverTestFrame(bones, 1, 1.0f / 30.0f);
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, frame);
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    CHECK(solver.LastIterationCount() == 0);

    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 2 && solver.LastSubstepCount() == 1);

    ClothSolverIterations iterations = solver.Iterations();
    iterations.iterationCount = 6;
    iterations.maxIterationCount = 30;
    solver.SetIterations(iterations);
    frame.deltaTime = 0.0625f;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 23);

    iterations.iterationCount = 5;
    iterations.maxIterationCount = 10;
    solver.SetIterations(iterations);
    frame.deltaTime = 1.0f;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 10);

    frame.deltaTime = 0.001f;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 1);

    iterations.iterationCount = 3;
    solver.SetIterations(iterations);
    frame.deltaTime = 1.0f / 30.0f;
    frame.timeDependentIterations = false;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 3);

    iterations.iterationCount = 40;
    iterations.maxIterationCount = 0;
    solver.SetIterations(iterations);
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastIterationCount() == 1);

    iterations.iterationCount = 1;
    iterations.maxIterationCount = 10;
    iterations.subdivisionCount = 4;
    solver.SetIterations(iterations);
    frame.timeDependentIterations = true;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastSubstepCount() == 4 && solver.LastIterationCount() == 2);

    frame.deltaTime = 0.0f;
    REQUIRE(solver.Step(frame));
    CHECK(solver.LastSubstepCount() == 0 && solver.LastIterationCount() == 0);
}

// substep 2의 첫 substep에서 고정 입자는 (old + new) / 2에 있고 속도는 skin 속도다.
TEST(ClothSolver_KinematicFollowsInterpolatedSkin) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SolverTestDirect direct(allocator, data);
    REQUIRE(direct.Resize(allocator, 1));
    ClothSolverState& state = direct.state;
    state.invM[0] = 0.0f;
    state.animPositions[0] = Vec3(0.0f, 0.0f, 10.0f);
    ClothSolverLod& lod = direct.cloth.lods[0];
    const float delta = 1.0f / 7.0f;
    const float substepDelta = delta / 2.0f;

    // 그룹 변환 항등·원점 이동 0의 시뮬레이션 전 변환(10.2.5절)이다. 성분 나눗셈은
    // ClothInertia_PreSimulationTransforms가 본다.
    state.p[0] = state.x[0];
    state.animVelocities[0] = (state.animPositions[0] - state.oldAnimPositions[0]) / delta;
    const Vec3 skinVelocity = Vec3(0.0f, 0.0f, 10.0f) / delta;
    cloth_solver::InterpolateAnimation(state, lod, 0.5f);
    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    direct.cloth.config = direct.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(state, direct.cloth, lod, substepDelta, 1));
    CHECK(state.x[0] == Vec3(0.0f, 0.0f, 5.0f));
    CHECK(SolverTestNear(state.v[0].z, skinVelocity.z, SolverTestTolerance * skinVelocity.z));

    cloth_solver::InterpolateAnimation(state, lod, 1.0f);
    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    direct.cloth.config = direct.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(state, direct.cloth, lod, substepDelta, 1));
    CHECK(state.x[0] == Vec3(0.0f, 0.0f, 10.0f));
}

// 순수 병진은 지역 감쇠가 바꾸지 않는다. 네 점 (±1, 0, 0)·(0, ±1, 0)이 ω = (0, 0, 1)로 돌면
// I = diag(2, 2, 4), Ω = (0, 0, 1)이고 점 (1, 0, 0)의 Dv = (0, −2c, 0)이다.
TEST(ClothSolver_LocalDampingCentersOnMass) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    data.config.dampingCoefficient = 0.0f;
    data.config.localDampingCoefficient = 0.25f;
    const Vec3 points[] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(-1.0f, 0.0f, 0.0f),
                           Vec3(0.0f, -1.0f, 0.0f)};
    const Vec3 spin(0.0f, 0.0f, 1.0f);
    const float dt = SolverTestDelta;

    SolverTestDirect translating(allocator, data);
    REQUIRE(translating.Resize(allocator, 4));
    for (usize i = 0; i < 4; ++i) {
        translating.state.x[i] = points[i];
        translating.state.v[i] = Vec3(3.0f, 0.0f, 0.0f);
    }

    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    translating.cloth.config = translating.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(translating.state, translating.cloth,
                                             translating.cloth.lods[0], dt, 1));
    for (usize i = 0; i < 4; ++i) {
        CHECK(translating.state.x[i] == points[i] + Vec3(3.0f, 0.0f, 0.0f) * dt);
    }

    SolverTestDirect rotating(allocator, data);
    REQUIRE(rotating.Resize(allocator, 4));
    for (usize i = 0; i < 4; ++i) {
        rotating.state.x[i] = points[i];
        rotating.state.v[i] = Cross(spin, points[i]);
    }

    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    rotating.cloth.config = rotating.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(rotating.state, rotating.cloth, rotating.cloth.lods[0],
                                             dt, 1));
    // v = (0, 1, 0) + Dv(0, −0.5, 0) = (0, 0.5, 0) — 회전 성분이 (1 − 2c)배다.
    CHECK(rotating.state.x[0] == Vec3(1.0f, 0.5f * dt, 0.0f));
    CHECK(rotating.state.x[1] == Vec3(-0.5f * dt, 1.0f, 0.0f));
}

// delta 0은 입자를 바꾸지 않고(NaN 없음) 법선만 다시 계산한다.
TEST(ClothSolver_ZeroDeltaKeepsParticles) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                             Span<const uint32>(SolverTestTriangleIndices, 3),
                             Span<const float>(SolverTestTriangleFree, 3)));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolverFrame frame = SolverTestFrame(bones, 1, SolverTestDelta);
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, frame);
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    REQUIRE(solver.Step(frame));
    Vec3 before[3];
    for (usize i = 0; i < 3; ++i) {
        before[i] = solver.Positions(0)[i];
    }

    frame.deltaTime = 0.0f;
    REQUIRE(solver.Step(frame));
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(before, 3)));
    const Vec3 face = cloth_math::GetSafeNormal(Vec3(0.0f, 0.0f, -100.0f));
    for (const Vec3& normal : solver.Normals(0)) {
        CHECK(normal == cloth_math::GetSafeNormal(face));
    }

    REQUIRE(solver.Step(frame));
    for (const Vec3& position : solver.Positions(0)) {
        CHECK(position.IsFinite());
    }
}

// Update 자리가 아닌 Step(delta 0 ∧ LOD 그대로 — 9.8.3절)은 상태를 바꾸지 않는다: 본을 옮긴 delta 0
// Step을 끼운 진행이 끼우지 않은 진행과 같은 bit다(고정 입자 보간·skin 속도가 지난 진행의 skin에서
// 출발한다).
TEST(ClothSolver_IdleStepChangesNothing) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    data.sharedConfig.subdivisionCount = 2;
    const float maxDistances[] = {0.0f, SolverTestFree, SolverTestFree, SolverTestFree};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 4),
                             Span<const uint32>(SolverTestSquareIndices, 6),
                             Span<const float>(maxDistances, 4)));
    const Mat4 rest[] = {Mat4::Identity()};
    const Mat4 raised[] = {Mat4::Translation(Vec3(0.0f, 0.0f, 5.0f))};
    const Mat4 elsewhere[] = {Mat4::Translation(Vec3(3.0f, 0.0f, 40.0f))};
    const ClothSolverFrame first = SolverTestFrame(rest, 1, SolverTestDelta);
    const ClothSolverFrame next = SolverTestFrame(raised, 1, SolverTestDelta);
    const ClothSolverFrame idle = SolverTestFrame(elsewhere, 1, 0.0f);

    ClothSolver plain(allocator);
    ClothSolver paused(allocator);
    ClothSolver* const solvers[] = {&plain, &paused};
    for (ClothSolver* solver : solvers) {
        REQUIRE(solver->AddCloth(data, first));
        REQUIRE(solver->SetActiveLod(0, 0));
        REQUIRE(solver->Step(first));
    }

    REQUIRE(paused.Step(idle));
    CHECK(paused.LastIterationCount() == 0 && paused.LastSubstepCount() == 0);
    for (uint32 step = 0; step < 2; ++step) {
        REQUIRE(plain.Step(next));
        REQUIRE(paused.Step(next));
        CHECK(SolverTestSame(paused.Positions(0), plain.Positions(0)));
        CHECK(SolverTestSame(paused.Normals(0), plain.Normals(0)));
    }

    // 고정 입자는 지난 진행 skin(0)에서 새 skin(5)으로 보간해 따라간다.
    CHECK(plain.Positions(0)[0] == SolverTestSquare[0] + Vec3(0.0f, 0.0f, 5.0f));
}

// 평면 격자의 법선은 감김 반대(−z) 단위 벡터이고 쓰이지 않은 정점은 0이다.
TEST(ClothSolver_NormalsOppositeWinding) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 5),
                             Span<const uint32>(SolverTestSquareIndices, 6), {}));
    const Mat4 bones[] = {Mat4::Identity()};
    ClothSolver solver(allocator);
    auto cloth = solver.AddCloth(data, SolverTestFrame(bones, 1, 0.0f));
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    const Vec3 face = cloth_math::GetSafeNormal(Vec3(0.0f, 0.0f, -100.0f));
    CHECK(face == Vec3(0.0f, 0.0f, -1.0f));
    const Vec3 expected[] = {cloth_math::GetSafeNormal(face),
                             cloth_math::GetSafeNormal(face + face),
                             cloth_math::GetSafeNormal(face + face),
                             cloth_math::GetSafeNormal(face), Vec3(0.0f, 0.0f, 0.0f)};
    CHECK(SolverTestSame(solver.Normals(0), Span<const Vec3>(expected, 5)));
}

// 같은 입력(움직이는 본, 지역 감쇠, substep 2)을 두 solver에 넣으면 비트 같은 결과다.
TEST(ClothSolver_Deterministic) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    const float maxDistances[] = {0.0f, SolverTestFree, SolverTestFree, SolverTestFree};
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestSquare, 4),
                             Span<const uint32>(SolverTestSquareIndices, 6),
                             Span<const float>(maxDistances, 4)));
    data.config.dampingCoefficient = 0.05f;
    data.config.localDampingCoefficient = 0.1f;
    // 9.4절 구속도 켠다.
    data.config.edgeStiffnessWeighted = ClothWeightedValue{0.5f, 1.0f};
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.5f, 1.0f};
    data.config.areaStiffnessWeighted = ClothWeightedValue{0.5f, 1.0f};
    data.sharedConfig.subdivisionCount = 2;
    Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SolverTestFrame(bones, 1, SolverTestDelta);
    ClothSolver first(allocator);
    ClothSolver second(allocator);
    REQUIRE(first.AddCloth(data, frame));
    REQUIRE(second.AddCloth(data, frame));
    REQUIRE(first.SetActiveLod(0, 0));
    REQUIRE(second.SetActiveLod(0, 0));
    constexpr uint32 StepCount = 20;
    for (uint32 step = 0; step < StepCount; ++step) {
        bones[0] = Mat4::Translation(
            Vec3(static_cast<float>(step), 0.0f, 0.5f * static_cast<float>(step)));
        REQUIRE(first.Step(frame));
        REQUIRE(second.Step(frame));
    }

    CHECK(SolverTestSame(first.Positions(0), second.Positions(0)));
    CHECK(SolverTestSame(first.Normals(0), second.Normals(0)));
    CHECK(!(first.Positions(0)[1] == SolverTestSquare[1]));
}

// 오류: LOD 없음, 짧은 boneMatrices(길이 = 최대 번호), 음수 본 번호, 음수·NaN·무한 delta, 범위 밖
// 천·LOD 번호. 실패한 호출은 아무것도 바꾸지 않는다. 비활성 천의 본은 Step이 보지 않는다.
TEST(ClothSolver_Errors) {
    SystemAllocator allocator;
    const Mat4 bones[] = {Mat4::Identity(), Mat4::Identity()};
    ClothSolver solver(allocator);
    ClothingData empty(allocator);
    auto noLods = solver.AddCloth(empty, SolverTestFrame(bones, 2, 0.0f));
    CHECK(!noLods && noLods.Error() == ErrorCode::InvalidArgument);
    CHECK(solver.ClothCount() == 0);

    ClothingData data(allocator);
    REQUIRE(SolverTestPrepare(data));
    REQUIRE(data.usedBoneIndices.TryPushBack(2));
    REQUIRE(SolverTestAddLod(data, allocator, Span<const Vec3>(SolverTestTriangle, 3),
                             Span<const uint32>(SolverTestTriangleIndices, 3),
                             Span<const float>(SolverTestTriangleFree, 3)));
    auto shortBones = solver.AddCloth(data, SolverTestFrame(bones, 2, 0.0f));
    CHECK(!shortBones && shortBones.Error() == ErrorCode::InvalidArgument);
    CHECK(solver.ClothCount() == 0);

    data.usedBoneIndices[1] = -1;
    auto negativeBone = solver.AddCloth(data, SolverTestFrame(bones, 2, 0.0f));
    CHECK(!negativeBone && negativeBone.Error() == ErrorCode::InvalidArgument);
    CHECK(solver.ClothCount() == 0);

    data.usedBoneIndices[1] = 1;
    auto cloth = solver.AddCloth(data, SolverTestFrame(bones, 2, 0.0f));
    REQUIRE(cloth);
    REQUIRE(solver.SetActiveLod(cloth.Value(), 0));
    CHECK(!solver.SetActiveLod(1, 0));
    CHECK(!solver.SetActiveLod(0, 1));
    CHECK(!solver.SetActiveLod(0, -2));
    CHECK(solver.ActiveLod(0) == 0);
    CHECK(solver.Positions(1).IsEmpty());

    const float invalidDeltas[] = {-SolverTestDelta, platform::PlatformMath::QuietNaN<float>(),
                                   platform::PlatformMath::Infinity<float>()};
    for (const float delta : invalidDeltas) {
        auto stepped = solver.Step(SolverTestFrame(bones, 2, delta));
        CHECK(!stepped && stepped.Error() == ErrorCode::InvalidArgument);
    }

    auto shortStep = solver.Step(SolverTestFrame(bones, 1, SolverTestDelta));
    CHECK(!shortStep && shortStep.Error() == ErrorCode::InvalidArgument);
    CHECK(SolverTestSame(solver.Positions(0), Span<const Vec3>(SolverTestTriangle, 3)));
    CHECK(solver.LastSubstepCount() == 0);

    REQUIRE(solver.SetActiveLod(0, ClothNoLod));
    CHECK(solver.Step(SolverTestFrame(bones, 1, SolverTestDelta)));
}

} // namespace cloth_solver_tests_file
