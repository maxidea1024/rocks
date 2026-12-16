#include <Platform/Memory.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

// 천 solver CX6b1 자기 충돌 구 시험이다(Docs/Design/ClothSimulation 12.3.8절): 칸 번호·해시, 켜짐,
// 쌍 차례 golden(UE 사슬 차례 독립 모사 — 해시 충돌 버킷 포함), 좁은 시험, 적용 golden(numpy
// float32 모사 — Gauss-Seidel 차례·성분 나눗셈), 경계, init의 x, 충돌 규칙 뒤 자리, 진행·결정성,
// 할당 실패.
using namespace rocks;
namespace cloth_self_collision_sphere_tests_file {

namespace {

constexpr float SphereTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float SphereTestFree = 1000.0f;
// INT32_MIN >> 1(범위 밖·NaN 칸)이다.
constexpr int32 SphereTestOutOfRangeCell = -1073741824;

Vec3 SphereTestBits(uint32 x, uint32 y, uint32 z) noexcept {
    return Vec3(platform::BitCast<float>(x), platform::BitCast<float>(y),
                platform::BitCast<float>(z));
}

bool SphereTestSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

bool SphereTestSameSpan(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (!SphereTestSameVec(a[i], b[i])) {
            return false;
        }
    }

    return true;
}

// 단계 함수 시험용 입자 상태와 천 하나(LOD 하나 — [0, count) 구간)다. 공기·감쇠·마찰·두께는 0이다.
struct SphereTestDirect {
    SphereTestDirect(Allocator& allocator, ClothingData& data) noexcept
        : state(allocator), cloth(allocator), mesh(allocator) {
        data.config.dampingCoefficient = 0.0f;
        data.config.drag = ClothWeightedValue{0.0f, 0.0f};
        data.config.lift = ClothWeightedValue{0.0f, 0.0f};
        data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
        data.config.frictionCoefficient = 0.0f;
        data.config.collisionThickness = 0.0f;
        data.config.useSelfCollisionSpheres = true;
        data.config.selfCollisionSphereRadius = 1.0f;
        cloth.data = &data;
    }

    // 입자를 놓고 vertices를 자기 충돌 집합으로 LOD를 만든다(v = 0).
    bool Init(Allocator& allocator, Span<const Vec3> positions, Span<const float> inverseMasses,
              Span<const int32> vertices) noexcept {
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
            state.invM[i] = inverseMasses[i];
            state.m[i] = inverseMasses[i] != 0.0f ? 1.0f / inverseMasses[i] : 0.0f;
        }

        if (!mesh.selfCollisionVertices.TryAppend(vertices)) {
            return false;
        }

        auto lod = cloth.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        lod.Value()->offset = 0;
        lod.Value()->count = static_cast<uint32>(count);
        return cloth_solver::BuildLodVelocityField(*lod.Value(), mesh).IsOk() &&
               cloth_solver::BuildLodSelfCollisionSpheres(*lod.Value(), cloth.data->config, mesh)
                   .IsOk();
    }

    ClothSelfCollisionSpheres& Spheres() noexcept {
        return cloth.lods[0].selfCollisionSpheres;
    }

    // 원점 반경 radius 충돌 구 하나를 천 형상으로 둔다(충돌 입자는 원점·정지).
    bool AddCollisionSphere(Allocator& allocator, float radius) noexcept {
        ClothCollisionData collision(allocator);
        ClothCollisionSphere sphere;
        sphere.bone = 0;
        sphere.radius = radius;
        if (!collision.usedBones.TryPushBack(-1) || !collision.spheres.TryPushBack(sphere)) {
            return false;
        }

        Array<cloth_convex::ClothConvexFaces> convexes(allocator);
        if (!cloth_solver::BuildClothCollisionShapes(collision, Vec3d(1.0, 1.0, 1.0), 1.0,
                                                     cloth.collisionShapes, convexes)) {
            return false;
        }

        ClothCollisionParticles& particles = cloth.collisionParticles;
        return particles.x.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)).IsOk() &&
               particles.r.TryPushBack(Quat::Identity()).IsOk() &&
               particles.v.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)).IsOk() &&
               particles.w.TryPushBack(Vec3(0.0f, 0.0f, 0.0f)).IsOk();
    }

    ClothSolverState state;
    ClothSolverCloth cloth;
    ClothSimMesh mesh;
};

// 쌍 차례 golden의 입자다. 1·4·8은 집합 밖(먼 자리), 2·3은 고정이다.
const Vec3 SphereTestOrderPositions[] = {Vec3(0.1f, 0.2f, 0.3f),    Vec3(50.0f, 50.0f, 50.0f),
                                         Vec3(0.5f, 1.1f, 0.2f),    Vec3(1.9f, 0.4f, -0.3f),
                                         Vec3(60.0f, 60.0f, 60.0f), Vec3(-0.7f, 0.3f, 0.1f),
                                         Vec3(2.2f, -0.5f, 0.6f),   Vec3(0.3f, 2.5f, -1.2f),
                                         Vec3(70.0f, 70.0f, 70.0f), Vec3(-2.5f, -2.3f, 1.9f)};
const float SphereTestOrderInverseMasses[] = {1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
                                              1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const int32 SphereTestOrderVertices[] = {0, 2, 3, 5, 6, 7, 9};
// 독립 모사의 쌍 목록이다. 열쇠는 (0,0,0)·(0,0,0)·(0,0,−1)·(−1,0,0)·(1,−1,0)·(0,1,−1)·(−2,−2,0),
// 버킷은 5·5·4·6·1·3·1이다(버킷 1에 다른 열쇠 둘 — 해시 충돌). (2, 3)은 고정 둘이라 빠진다.
const uint32 SphereTestOrderPairs[] = {0, 7, 0, 6, 2, 0, 2, 7, 2, 6, 3, 0,
                                       3, 7, 3, 6, 5, 3, 5, 2, 5, 0, 5, 7};

// 적용 golden의 입자 셋이다(쌍 (0, 2)·(1, 0)·(1, 2) — 0과 2를 두 쌍이 나눈다).
const Vec3 SphereTestApplyPositions[] = {Vec3(0.1f, 0.2f, 0.3f), Vec3(1.3f, 0.45f, -0.1f),
                                         Vec3(2.05f, 0.9f, 0.35f)};
const float SphereTestApplyInverseMasses[] = {1.0f, 0.5f, 2.0f};
const int32 SphereTestApplyVertices[] = {0, 1, 2};
constexpr float SphereTestApplyStiffness = 0.7f;

// 정사각 격자 천이다(columns × rows 정점, 간격 spacing, z = 0 평면).
bool SphereTestGridCloth(ClothingData& data, Allocator& allocator, uint32 columns, uint32 rows,
                         float spacing) noexcept {
    data.config.dampingCoefficient = 0.0f;
    data.config.edgeStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.bendingStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.areaStiffnessWeighted = ClothWeightedValue{0.0f, 0.0f};
    data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.config.useSelfCollisionSpheres = true;
    data.config.selfCollisionSphereRadius = 1.0f;
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    auto distances = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!distances) {
        return false;
    }

    distances.Value()->target = ClothWeightTarget::MaxDistance;
    for (uint32 row = 0; row < rows; ++row) {
        for (uint32 column = 0; column < columns; ++column) {
            ClothVertexBones bones;
            bones.influenceCount = 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            const Vec3 position(static_cast<float>(column) * spacing,
                                static_cast<float>(row) * spacing, 0.0f);
            if (!mesh.positions.TryPushBack(position) ||
                !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                !mesh.boneData.TryPushBack(bones) ||
                !distances.Value()->values.TryPushBack(SphereTestFree) ||
                !mesh.selfCollisionVertices.TryPushBack(
                    static_cast<int32>(row * columns + column))) {
                return false;
            }
        }
    }

    for (uint32 row = 0; row + 1 < rows; ++row) {
        for (uint32 column = 0; column + 1 < columns; ++column) {
            const uint32 corner = row * columns + column;
            const uint32 quad[] = {corner,           corner + 1, corner + columns,
                                   corner + columns, corner + 1, corner + columns + 1};
            if (!mesh.indices.TryAppend(Span<const uint32>(quad, 6))) {
                return false;
            }
        }
    }

    return true;
}

ClothSolverFrame SphereTestFrame(const Mat4* bones) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = SphereTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, -980.0f);
    return frame;
}

// 천을 stepCount번 진행한 위치다.
bool SphereTestRun(Allocator& allocator, const ClothingData& data, uint32 stepCount,
                   Array<Vec3>& out) noexcept {
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SphereTestFrame(bones);
    ClothSolver solver(allocator);
    if (!solver.AddCloth(data, frame) || !solver.SetActiveLod(0, 0)) {
        return false;
    }

    for (uint32 step = 0; step < stepCount; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    out.Clear();
    return static_cast<bool>(out.TryAppend(solver.Positions(0)));
}

} // namespace

// 12.3.3절 4: 칸 번호는 u = t + (t − 0.5f)의 짝수 반올림 >> 1이다. 범위 밖·NaN은 INT32_MIN >>
// 1이다.
TEST(ClothSelfCollisionSphere_Cell) {
    CHECK(cloth_solver::ClothSelfCollisionCell(0.25f, 1.0f) == 0);
    CHECK(cloth_solver::ClothSelfCollisionCell(0.5f, 1.0f) == 0);
    CHECK(cloth_solver::ClothSelfCollisionCell(0.75f, 1.0f) == 0);
    CHECK(cloth_solver::ClothSelfCollisionCell(1.0f, 1.0f) == 1);
    CHECK(cloth_solver::ClothSelfCollisionCell(1.5f, 1.0f) == 1);
    CHECK(cloth_solver::ClothSelfCollisionCell(2.5f, 1.0f) == 2);
    CHECK(cloth_solver::ClothSelfCollisionCell(-0.25f, 1.0f) == -1);
    CHECK(cloth_solver::ClothSelfCollisionCell(-0.5f, 1.0f) == -1);
    // u = −0.5는 짝수 반올림으로 0이다.
    CHECK(cloth_solver::ClothSelfCollisionCell(0.0f, 1.0f) == 0);
    CHECK(cloth_solver::ClothSelfCollisionCell(0.99999994f, 1.0f) == 0);
    CHECK(cloth_solver::ClothSelfCollisionCell(3.0f, 2.0f) == 1);
    // 1e9: u = 2e9 < 2³¹은 변환되고, 1.2e9: u = 2.4e9는 범위 밖이다.
    CHECK(cloth_solver::ClothSelfCollisionCell(1.0e9f, 1.0f) == 1000000000);
    CHECK(cloth_solver::ClothSelfCollisionCell(1.2e9f, 1.0f) == SphereTestOutOfRangeCell);
    CHECK(cloth_solver::ClothSelfCollisionCell(-1.2e9f, 1.0f) == SphereTestOutOfRangeCell);
    CHECK(cloth_solver::ClothSelfCollisionCell(platform::PlatformMath::QuietNaN<float>(), 1.0f) ==
          SphereTestOutOfRangeCell);
}

// 12.3.3절 5: 해시는 int32 wrap 곱의 xor(LOD 자리 −1)다.
TEST(ClothSelfCollisionSphere_Hash) {
    CHECK(cloth_solver::ClothSelfCollisionHash(0, 0, 0) == 0xfbf46ab5u);
    CHECK(cloth_solver::ClothSelfCollisionHash(1, -2, 3) == 0x0cce1f0fu);
    CHECK(cloth_solver::ClothSelfCollisionHash(SphereTestOutOfRangeCell, 0, 0) == 0x3bf46ab5u);
}

// 12.3.1절: 켜짐 조건, 반경 Max(r, 0), 입자 번호 = 정점 + offset, 버킷 수 2의 거듭제곱, 쌍 처음
// 용량.
TEST(ClothSelfCollisionSphere_Build) {
    SystemAllocator allocator;
    ClothSimMesh mesh(allocator);
    const int32 vertices[] = {0, 2, 3, 5, 6, 7, 9};
    REQUIRE(mesh.selfCollisionVertices.TryAppend(Span<const int32>(vertices, 7)));
    ClothConfig config;
    config.useSelfCollisionSpheres = true;
    config.selfCollisionSphereRadius = 1.5f;

    ClothSolverLod lod(allocator);
    lod.offset = 5;
    REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(lod, config, mesh));
    const ClothSelfCollisionSpheres& spheres = lod.selfCollisionSpheres;
    CHECK(spheres.enabled);
    CHECK(spheres.radius == 1.5f);
    REQUIRE(spheres.particles.Size() == 7);
    for (usize i = 0; i < 7; ++i) {
        CHECK(spheres.particles[i] == static_cast<uint32>(vertices[i] + 5));
    }

    CHECK(spheres.heads.Size() == 8);
    CHECK(spheres.pairs.Capacity() >= 7 * 3 * 2);

    // useSelfCollisions가 참이면 구 갈래가 없다(UE else if). 꺼진 설정·빈 집합도 없다.
    ClothConfig collisions = config;
    collisions.useSelfCollisions = true;
    ClothSolverLod collisionsLod(allocator);
    REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(collisionsLod, collisions, mesh));
    CHECK(!collisionsLod.selfCollisionSpheres.enabled);

    ClothConfig off = config;
    off.useSelfCollisionSpheres = false;
    ClothSolverLod offLod(allocator);
    REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(offLod, off, mesh));
    CHECK(!offLod.selfCollisionSpheres.enabled);

    ClothSimMesh empty(allocator);
    ClothSolverLod emptyLod(allocator);
    REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(emptyLod, config, empty));
    CHECK(!emptyLod.selfCollisionSpheres.enabled);

    // 반경 음수·NaN·−0은 +0이다. 항목 하나면 버킷 하나다.
    ClothSimMesh single(allocator);
    REQUIRE(single.selfCollisionVertices.TryPushBack(0));
    const float radii[] = {-2.0f, platform::PlatformMath::QuietNaN<float>(), -0.0f};
    for (const float radius : radii) {
        ClothConfig clamped = config;
        clamped.selfCollisionSphereRadius = radius;
        ClothSolverLod clampedLod(allocator);
        REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(clampedLod, clamped, single));
        CHECK(clampedLod.selfCollisionSpheres.enabled);
        CHECK(platform::BitCast<uint32>(clampedLod.selfCollisionSpheres.radius) == 0u);
        CHECK(clampedLod.selfCollisionSpheres.heads.Size() == 1);
    }
}

// 12.3.3절 6·7: 쌍 목록은 항목 차례로 같은 칸 사슬 뒤 원소, 앞쪽 이웃 13칸 사슬 차례다. 두 고정
// 입자 쌍은 빠진다.
TEST(ClothSelfCollisionSphere_PairOrder) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SphereTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(SphereTestOrderPositions, 10),
                        Span<const float>(SphereTestOrderInverseMasses, 10),
                        Span<const int32>(SphereTestOrderVertices, 7)));
    ClothSelfCollisionSpheres& spheres = direct.Spheres();
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 1.0f));
    REQUIRE(spheres.pairs.Size() == 24);
    for (usize i = 0; i < 24; ++i) {
        CHECK(spheres.pairs[i] == SphereTestOrderPairs[i]);
    }

    // 강성 0·지름 0이면 init이 목록을 비우고 찾지 않는다.
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 0.0f));
    CHECK(spheres.pairs.Size() == 0);
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 1.0f));
    CHECK(spheres.pairs.Size() == 24);
    spheres.radius = 0.0f;
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 1.0f));
    CHECK(spheres.pairs.Size() == 0);
}

// 12.3.4절: 쌍 차례 적용(Gauss-Seidel), (k(d − D))Δp / (w d) 성분 나눗셈 golden이다. 역수 곱이면
// 입자 2의 bit가 다르고, 쌍 차례를 뒤집으면 셋 모두 다르다(numpy float32 모사).
TEST(ClothSelfCollisionSphere_ApplyGolden) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SphereTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(SphereTestApplyPositions, 3),
                        Span<const float>(SphereTestApplyInverseMasses, 3),
                        Span<const int32>(SphereTestApplyVertices, 3)));
    ClothSelfCollisionSpheres& spheres = direct.Spheres();
    REQUIRE(
        cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, SphereTestApplyStiffness));
    const uint32 expectedPairs[] = {0, 2, 1, 0, 1, 2};
    REQUIRE(spheres.pairs.Size() == 6);
    for (usize i = 0; i < 6; ++i) {
        CHECK(spheres.pairs[i] == expectedPairs[i]);
    }

    cloth_solver::ApplySelfCollisionSpheres(direct.state, spheres, SphereTestApplyStiffness);
    CHECK(SphereTestSameVec(direct.state.p[0],
                            SphereTestBits(0xbe55a45cu, 0x3e0af53au, 0x3ece4610u)));
    CHECK(SphereTestSameVec(direct.state.p[1],
                            SphereTestBits(0x3facaae5u, 0x3ed105f9u, 0xbe75e2e2u)));
    CHECK(SphereTestSameVec(direct.state.p[2],
                            SphereTestBits(0x401e2b8cu, 0x3f990985u, 0x3f3469a0u)));
}

// 12.3.4절 3·4: s = D²는 건너뛰고 바로 아래는 적용한다. s = 0은 건너뛴다(CXD27 — NaN 없음).
TEST(ClothSelfCollisionSphere_ApplyBoundary) {
    SystemAllocator allocator;
    const float dynamic[] = {1.0f, 1.0f};
    const int32 both[] = {0, 1};
    const float below = platform::BitCast<float>(0x3fffffffu);
    const Vec3 cases[][2] = {{Vec3(0.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f)},
                             {Vec3(0.0f, 0.0f, 0.0f), Vec3(below, 0.0f, 0.0f)},
                             {Vec3(0.5f, 0.5f, 0.5f), Vec3(0.5f, 0.5f, 0.5f)}};
    for (usize c = 0; c < 3; ++c) {
        ClothingData data(allocator);
        SphereTestDirect direct(allocator, data);
        REQUIRE(direct.Init(allocator, Span<const Vec3>(cases[c], 2), Span<const float>(dynamic, 2),
                            Span<const int32>(both, 2)));
        ClothSelfCollisionSpheres& spheres = direct.Spheres();
        REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 1.0f));
        REQUIRE(spheres.pairs.Size() == 2);
        cloth_solver::ApplySelfCollisionSpheres(direct.state, spheres, 1.0f);
        if (c == 1) {
            CHECK(SphereTestSameVec(direct.state.p[0], SphereTestBits(0xb3800000u, 0u, 0u)));
            CHECK(SphereTestSameVec(direct.state.p[1], SphereTestBits(0x40000000u, 0u, 0u)));
        } else {
            CHECK(SphereTestSameVec(direct.state.p[0], cases[c][0]));
            CHECK(SphereTestSameVec(direct.state.p[1], cases[c][1]));
        }
    }
}

// 12.3.3절 7·12.3.4절: 고정 하나·움직이는 하나 쌍은 남고 고정 입자는 움직이지 않는다.
TEST(ClothSelfCollisionSphere_Kinematic) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SphereTestDirect direct(allocator, data);
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)};
    const float inverseMasses[] = {0.0f, 1.0f};
    const int32 both[] = {0, 1};
    REQUIRE(direct.Init(allocator, Span<const Vec3>(positions, 2),
                        Span<const float>(inverseMasses, 2), Span<const int32>(both, 2)));
    ClothSelfCollisionSpheres& spheres = direct.Spheres();
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(direct.state, spheres, 1.0f));
    REQUIRE(spheres.pairs.Size() == 2);
    cloth_solver::ApplySelfCollisionSpheres(direct.state, spheres, 1.0f);
    CHECK(SphereTestSameVec(direct.state.p[0], positions[0]));
    CHECK(direct.state.p[1] == Vec3(2.0f, 0.0f, 0.0f));
}

// 12.3.2절 1: init은 x로 쌍을 찾는다. x가 멀면 p가 겹쳐도 쌍이 없고, x가 겹치면 p로 적용한다.
TEST(ClothSelfCollisionSphere_InitUsesX) {
    SystemAllocator allocator;
    const float dynamic[] = {1.0f, 1.0f};
    const int32 both[] = {0, 1};
    const Vec3 far[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(5.0f, 0.0f, 0.0f)};
    const Vec3 near[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)};

    ClothingData apartData(allocator);
    SphereTestDirect apart(allocator, apartData);
    REQUIRE(apart.Init(allocator, Span<const Vec3>(far, 2), Span<const float>(dynamic, 2),
                       Span<const int32>(both, 2)));
    apart.state.p[1] = Vec3(1.0f, 0.0f, 0.0f);
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(apart.state, apart.Spheres(), 1.0f));
    CHECK(apart.Spheres().pairs.Size() == 0);

    ClothingData closeData(allocator);
    SphereTestDirect close(allocator, closeData);
    REQUIRE(close.Init(allocator, Span<const Vec3>(near, 2), Span<const float>(dynamic, 2),
                       Span<const int32>(both, 2)));
    close.state.p[1] = Vec3(1.5f, 0.0f, 0.0f);
    REQUIRE(cloth_solver::InitSelfCollisionSpheres(close.state, close.Spheres(), 1.0f));
    REQUIRE(close.Spheres().pairs.Size() == 2);
    cloth_solver::ApplySelfCollisionSpheres(close.state, close.Spheres(), 1.0f);
    CHECK(close.state.p[0] == Vec3(-0.25f, 0.0f, 0.0f));
    CHECK(close.state.p[1] == Vec3(1.75f, 0.0f, 0.0f));
}

// 12.3.2절: substep 진행은 init(x) 뒤 반복마다 충돌 규칙 → 구 적용이다. 같은 함수를 그 차례로
// 손으로 부른 값과 bit가 같고, 구 → 충돌 차례와는 다르다. 반복 수 2도 같다.
TEST(ClothSelfCollisionSphere_AfterCollision) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(2.5f, 0.0f, 0.0f), Vec3(4.0f, 0.1f, 0.0f)};
    const float dynamic[] = {1.0f, 1.0f};
    const int32 both[] = {0, 1};
    const uint32 iterationCounts[] = {1, 2};
    for (const uint32 iterationCount : iterationCounts) {
        ClothingData advancedData(allocator);
        SphereTestDirect advanced(allocator, advancedData);
        REQUIRE(advanced.Init(allocator, Span<const Vec3>(positions, 2),
                              Span<const float>(dynamic, 2), Span<const int32>(both, 2)));
        REQUIRE(advanced.AddCollisionSphere(allocator, 3.0f));
        // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
        advanced.cloth.config = advanced.cloth.data->config;
        REQUIRE(cloth_solver::AdvanceOneTimeStep(advanced.state, advanced.cloth,
                                                 advanced.cloth.lods[0], SphereTestDelta,
                                                 iterationCount));

        ClothingData manualData(allocator);
        SphereTestDirect manual(allocator, manualData);
        REQUIRE(manual.Init(allocator, Span<const Vec3>(positions, 2),
                            Span<const float>(dynamic, 2), Span<const int32>(both, 2)));
        REQUIRE(manual.AddCollisionSphere(allocator, 3.0f));
        ClothingData reversedData(allocator);
        SphereTestDirect reversed(allocator, reversedData);
        REQUIRE(reversed.Init(allocator, Span<const Vec3>(positions, 2),
                              Span<const float>(dynamic, 2), Span<const int32>(both, 2)));
        REQUIRE(reversed.AddCollisionSphere(allocator, 3.0f));
        REQUIRE(cloth_solver::InitSelfCollisionSpheres(manual.state, manual.Spheres(), 1.0f));
        REQUIRE(cloth_solver::InitSelfCollisionSpheres(reversed.state, reversed.Spheres(), 1.0f));
        REQUIRE(manual.Spheres().pairs.Size() == 2);
        for (uint32 iteration = 0; iteration < iterationCount; ++iteration) {
            cloth_solver::ApplyClothCollisions(manual.state, manual.cloth, manual.cloth.lods[0],
                                               SphereTestDelta, 0.0f, 0.0f);
            cloth_solver::ApplySelfCollisionSpheres(manual.state, manual.Spheres(), 1.0f);
            cloth_solver::ApplySelfCollisionSpheres(reversed.state, reversed.Spheres(), 1.0f);
            cloth_solver::ApplyClothCollisions(reversed.state, reversed.cloth,
                                               reversed.cloth.lods[0], SphereTestDelta, 0.0f, 0.0f);
        }

        for (usize i = 0; i < 2; ++i) {
            CHECK(SphereTestSameVec(advanced.state.x[i], manual.state.p[i]));
        }

        CHECK(!SphereTestSameVec(advanced.state.x[0], reversed.state.p[0]));
        // 구가 충돌 뒤에 밀어 입자 0은 충돌 구(반경 3) 안에 남는다.
        CHECK(advanced.state.x[0].x < 3.0f);
    }
}

// 12.3.8절 진행: 겹친 격자(간격 1, 지름 2)는 벌어지고, 꺼진 갈래(설정 끔·useSelfCollisions·강성 0·
// 음수·반경 0·음수·빈 집합)는 구 없는 천과 bit가 같다. 같은 입력 두 solver는 같은 bit다.
TEST(ClothSelfCollisionSphere_Progress) {
    SystemAllocator allocator;
    constexpr uint32 stepCount = 10;
    ClothingData enabled(allocator);
    REQUIRE(SphereTestGridCloth(enabled, allocator, 3, 3, 1.0f));
    Array<Vec3> pushed(allocator);
    REQUIRE(SphereTestRun(allocator, enabled, stepCount, pushed));
    Array<Vec3> again(allocator);
    REQUIRE(SphereTestRun(allocator, enabled, stepCount, again));
    CHECK(SphereTestSameSpan(pushed.View(), again.View()));

    ClothingData baselineData(allocator);
    REQUIRE(SphereTestGridCloth(baselineData, allocator, 3, 3, 1.0f));
    baselineData.config.useSelfCollisionSpheres = false;
    Array<Vec3> baseline(allocator);
    REQUIRE(SphereTestRun(allocator, baselineData, stepCount, baseline));
    CHECK(!SphereTestSameSpan(pushed.View(), baseline.View()));
    // 가운데 정점(4)과 이웃(5)의 xy 거리가 1보다 벌어진다(중력은 z만 — 구 없는 천은 1 그대로).
    const Vec3 gap = pushed[5] - pushed[4];
    CHECK(gap.x * gap.x + gap.y * gap.y > 1.0f);
    const Vec3 baselineGap = baseline[5] - baseline[4];
    CHECK(baselineGap.x == 1.0f);

    for (uint32 variant = 0; variant < 6; ++variant) {
        ClothingData off(allocator);
        REQUIRE(SphereTestGridCloth(off, allocator, 3, 3, 1.0f));
        if (variant == 0) {
            off.config.useSelfCollisions = true;
        } else if (variant == 1) {
            off.config.selfCollisionSphereStiffness = 0.0f;
        } else if (variant == 2) {
            off.config.selfCollisionSphereStiffness = -1.0f;
        } else if (variant == 3) {
            off.config.selfCollisionSphereRadius = 0.0f;
        } else if (variant == 4) {
            off.config.selfCollisionSphereRadius = -1.0f;
        } else {
            off.lods[0].simMesh.selfCollisionVertices.Clear();
        }

        Array<Vec3> positions(allocator);
        REQUIRE(SphereTestRun(allocator, off, stepCount, positions));
        CHECK(SphereTestSameSpan(positions.View(), baseline.View()));
    }
}

// 12.3.5절: 항목 300개(UE 병렬 문턱 256 위)도 단일 스레드 차례라 두 번 돌려 같은 bit다.
TEST(ClothSelfCollisionSphere_ManyEntriesDeterministic) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    REQUIRE(SphereTestGridCloth(data, allocator, 20, 15, 1.5f));
    REQUIRE(data.lods[0].simMesh.selfCollisionVertices.Size() == 300);
    Array<Vec3> first(allocator);
    REQUIRE(SphereTestRun(allocator, data, 3, first));
    Array<Vec3> second(allocator);
    REQUIRE(SphereTestRun(allocator, data, 3, second));
    CHECK(SphereTestSameSpan(first.View(), second.View()));

    ClothingData off(allocator);
    REQUIRE(SphereTestGridCloth(off, allocator, 20, 15, 1.5f));
    off.config.useSelfCollisionSpheres = false;
    Array<Vec3> baseline(allocator);
    REQUIRE(SphereTestRun(allocator, off, 3, baseline));
    CHECK(!SphereTestSameSpan(first.View(), baseline.View()));
}

// 12.3.6절: AddCloth의 n번째 할당 실패는 OutOfMemory다(구 자료 포함 모든 할당 자리).
TEST(ClothSelfCollisionSphere_AddClothAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    ClothingData data(allocator);
    REQUIRE(SphereTestGridCloth(data, allocator, 3, 3, 1.0f));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SphereTestFrame(bones);
    bool added = false;
    for (uint64 attempt = 1; attempt < 1000 && !added; ++attempt) {
        failing.FailOnAttempt(attempt);
        ClothSolver solver(failing);
        auto result = solver.AddCloth(data, frame);
        if (result) {
            added = true;
            CHECK(solver.ClothCount() == 1);
        } else {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(solver.ClothCount() == 0);
        }
    }

    CHECK(added);
}

// 12.3.6절(CXD26): 쌍 목록을 늘리지 못하면 Step은 끝까지 진행하고 OutOfMemory다. 그 substep은 구
// 규칙 없는 진행과 bit가 같고, 다음 Step은 성공한다.
TEST(ClothSelfCollisionSphere_StepAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    // 10개가 한 칸 안에 모여 45쌍 > 처음 용량 30쌍이다.
    ClothingData data(allocator);
    REQUIRE(SphereTestGridCloth(data, allocator, 5, 2, 0.3f));
    data.config.selfCollisionSphereRadius = 2.0f;
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SphereTestFrame(bones);

    ClothSolver solver(failing);
    failing.DisableFailure();
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    failing.FailOnAttempt(1);
    auto stepped = solver.Step(frame);
    REQUIRE(!stepped);
    CHECK(stepped.Error() == ErrorCode::OutOfMemory);

    ClothingData off(allocator);
    REQUIRE(SphereTestGridCloth(off, allocator, 5, 2, 0.3f));
    off.config.useSelfCollisionSpheres = false;
    Array<Vec3> baseline(allocator);
    REQUIRE(SphereTestRun(allocator, off, 1, baseline));
    CHECK(SphereTestSameSpan(solver.Positions(0), baseline.View()));

    failing.DisableFailure();
    REQUIRE(solver.Step(frame));
    Array<Vec3> baselineTwo(allocator);
    REQUIRE(SphereTestRun(allocator, off, 2, baselineTwo));
    CHECK(!SphereTestSameSpan(solver.Positions(0), baselineTwo.View()));
}

} // namespace cloth_self_collision_sphere_tests_file
