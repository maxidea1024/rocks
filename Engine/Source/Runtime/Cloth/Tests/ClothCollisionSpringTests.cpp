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

// 천 solver CX6b2 collision spring 시험이다(Docs/Design/ClothSimulation 12.4.11절): 켜짐·값, 동적
// 부분 메시, 이웃 끔, LOD 함수, 삼각형 계층 해시 차례 golden, 최근접 점 golden, 제약 찾기 golden,
// 적용 golden(numpy float32 독립 모사 — UE 식·Gauss-Seidel 차례), 충돌 규칙 뒤 자리, 진행·결정성,
// 할당.
using namespace rocks;
namespace cloth_collision_spring_tests_file {

namespace {

constexpr float SpringTestDelta = 1.0f / 60.0f;
// 동적 입자의 MaxDistance 값이다(최대 거리 구속이 닿지 않게 크다).
constexpr float SpringTestFree = 1000.0f;
// 진행 시험 아래층의 MaxDistance다(고정 문턱 0.1 위 — 움직이지만 거의 제자리).
constexpr float SpringTestPinned = 0.2f;

bool SpringTestSameFloat(float value, uint32 expected) noexcept {
    return platform::BitCast<uint32>(value) == expected;
}

bool SpringTestSameVec(const Vec3& value, const uint32* expected) noexcept {
    return SpringTestSameFloat(value.x, expected[0]) && SpringTestSameFloat(value.y, expected[1]) &&
           SpringTestSameFloat(value.z, expected[2]);
}

bool SpringTestSameSpan(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (platform::BitCast<uint32>(a[i].x) != platform::BitCast<uint32>(b[i].x) ||
            platform::BitCast<uint32>(a[i].y) != platform::BitCast<uint32>(b[i].y) ||
            platform::BitCast<uint32>(a[i].z) != platform::BitCast<uint32>(b[i].z)) {
            return false;
        }
    }

    return true;
}

// 단계 함수 시험용 입자 상태와 천 하나(LOD 하나 — [0, count) 구간)다. 공기·감쇠·마찰·두께는 0이다.
struct SpringTestDirect {
    SpringTestDirect(Allocator& allocator, ClothingData& data) noexcept
        : state(allocator), cloth(allocator), mesh(allocator) {
        data.config.dampingCoefficient = 0.0f;
        data.config.drag = ClothWeightedValue{0.0f, 0.0f};
        data.config.lift = ClothWeightedValue{0.0f, 0.0f};
        data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
        data.config.frictionCoefficient = 0.0f;
        data.config.collisionThickness = 0.0f;
        data.config.useSelfCollisions = true;
        data.config.selfCollisionFriction = 0.0f;
        cloth.data = &data;
    }

    // 입자를 놓고(x = p = 보간 애니메이션 위치) LOD sim 삼각형 triangles로 LOD를 만든다(v = 0).
    bool Init(Allocator& allocator, Span<const Vec3> positions, Span<const float> inverseMasses,
              Span<const uint32> triangles) noexcept {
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

        auto lod = cloth.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        lod.Value()->offset = 0;
        lod.Value()->count = static_cast<uint32>(count);
        if (!lod.Value()->triangles.TryAppend(triangles)) {
            return false;
        }

        return cloth_solver::BuildLodVelocityField(*lod.Value(), mesh).IsOk() &&
               cloth_solver::BuildLodCollisionSprings(state, *lod.Value(), cloth.data->config,
                                                      allocator)
                   .IsOk();
    }

    ClothCollisionSprings& Springs() noexcept {
        return cloth.lods[0].collisionSprings;
    }

    // collision spring init을 직접 부른다(엉킴 풀기는 꺼져 있다 — 12.5절).
    void InitSprings(ClothCollisionSprings& springs) noexcept {
        ClothSolverLod& lod = cloth.lods[0];
        CHECK(cloth_solver::InitCollisionSprings(state, springs, lod.selfIntersections, lod.offset,
                                                 lod.count)
                  .IsOk());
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

// 해시 차례 golden의 삼각형 일곱(정점 셋씩 따로 — 크기가 달라 LOD 12·−13·1·−1·12·11·2).
const Vec3 SpringTestHashPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(3000.0f, 0.0f, 0.0f),
                                        Vec3(0.0f, 10.0f, 0.0f),
                                        Vec3(5.0f, 5.0f, 5.0f),
                                        Vec3(5.00010014f, 5.0f, 5.0f),
                                        Vec3(5.0f, 5.00010014f, 5.0f),
                                        Vec3(1.0f, 1.0f, 1.0f),
                                        Vec3(2.5f, 1.0f, 1.0f),
                                        Vec3(1.0f, 2.0f, 1.20000005f),
                                        Vec3(-1.0f, -1.0f, -1.0f),
                                        Vec3(-0.699999988f, -1.0f, -1.0f),
                                        Vec3(-1.0f, -0.800000012f, -1.0f),
                                        Vec3(100.0f, 0.0f, 0.0f),
                                        Vec3(100.0f, 3000.0f, 0.0f),
                                        Vec3(100.0f, 0.0f, 1.0f),
                                        Vec3(0.0f, 0.0f, 50.0f),
                                        Vec3(0.0f, 2000.0f, 50.0f),
                                        Vec3(1.0f, 0.0f, 50.0f),
                                        Vec3(7.0f, 7.0f, 7.0f),
                                        Vec3(10.0f, 7.0f, 7.0f),
                                        Vec3(7.0f, 8.0f, 7.0f)};
// t = 0의 독립 모사 결과다.
const int32 SpringTestHashThinKeys[] = {0,  0,  0, 12, 40960, 40960, 40960, -13, 0, 0,  0, 1,  0,
                                        1,  0,  1, 1,  0,     0,     1,     1,   1, 0,  1, -2, -2,
                                        -2, -1, 0, 0,  0,     12,    0,     0,   0, 11, 1, 1,  1,
                                        2,  1,  2, 1,  2,     2,     1,     1,   2, 2,  2, 1,  2};
const uint32 SpringTestHashThinTriangles[] = {0, 1, 2, 2, 2, 2, 3, 4, 5, 6, 6, 6, 6};
const int32 SpringTestHashThinNext[] = {-1, -1, -1, 0, -1, -1, -1, 3, 5, 6, -1, 7, -1};
const int32 SpringTestHashThinHeads[] = {-1, 1, 10, 9, 11, 12, 4, -1, -1, 8, -1, 2, -1, -1, -1, -1};
const int32 SpringTestHashThinLods[] = {12, -13, 11, -1, 1, 2};
const uint32 SpringTestHashThinLodSizes[] = {0x45800000u, 0x39000000u, 0x45000000u,
                                             0x3f000000u, 0x40000000u, 0x40800000u};
// t = 1의 독립 모사 결과다.
const int32 SpringTestHashThickKeys[] = {0,  0, 0, 12, 1, 1,  1, 2, 0, 0,  0, 2, -1, -1,
                                         -1, 2, 0, 0,  0, 12, 0, 0, 0, 11, 1, 1, 1,  2,
                                         1,  2, 1, 2,  2, 1,  1, 2, 2, 2,  1, 2};
const uint32 SpringTestHashThickTriangles[] = {0, 1, 2, 3, 4, 5, 6, 6, 6, 6};
const int32 SpringTestHashThickNext[] = {-1, -1, -1, -1, 0, -1, 1, -1, 4, -1};
const int32 SpringTestHashThickHeads[] = {-1, -1, 7, 6, 8, 9, 2, -1, -1, 5, -1, -1, -1, 3, -1, -1};
const int32 SpringTestHashThickLods[] = {12, 11, 2};
const uint32 SpringTestHashThickLodSizes[] = {0x45800000u, 0x45000000u, 0x40800000u};

// 최근접 점 golden의 입력(삼각형 셋·점)과 결과(Q·무게) bit다: 내부, 변 01·02·12, 꼭짓점 0·1·2,
// 퇴화(점, p0 = p1, p0 = p2, 일직선 둘, p1 = p2).
const Vec3 SpringTestClosestInputs[] = {Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(0.600000024f, 0.5f, 0.899999976f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(1.0f, -1.0f, 0.300000012f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(-0.800000012f, 0.899999976f, 0.100000001f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(1.5f, 1.5f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(-1.0f, -1.0f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(3.0f, -0.5f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.100000001f),
                                        Vec3(0.300000012f, 1.70000005f, -0.200000003f),
                                        Vec3(0.200000003f, 3.0f, 0.0f),
                                        Vec3(1.0f, 1.0f, 1.0f),
                                        Vec3(1.0f, 1.0f, 1.0f),
                                        Vec3(1.0f, 1.0f, 1.0f),
                                        Vec3(2.0f, 0.0f, 1.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 1.0f, 0.0f),
                                        Vec3(0.300000012f, 0.899999976f, 0.5f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.5f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(0.400000006f, 0.600000024f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(3.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 1.0f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(4.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(2.5f, 1.0f, 0.0f),
                                        Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(0.5f, 1.0f, 0.0f)};
const uint32 SpringTestClosestBits[] = {
    0x3f255418u, 0x3ec4aae7u, 0xbc856fe4u, 0x3ef85675u, 0x3e93f9b8u, 0x3e675fa6u, 0x3f819894u,
    0x00000000u, 0x3d4f5a87u, 0x3efcced8u, 0x3f019894u, 0x00000000u, 0x3e012fcfu, 0x3f3703bbu,
    0xbdac3fbfu, 0x3f145829u, 0x00000000u, 0x3ed74faeu, 0x3f80d9b6u, 0x3f7e4c94u, 0xbd9a35e6u,
    0x00000000u, 0x3ed4d316u, 0x3f159675u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x00000000u, 0x40000000u, 0x00000000u, 0x3dcccccdu, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3e99999au, 0x3fd9999au, 0xbe4ccccdu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f19999au,
    0x3f19999au, 0x00000000u, 0x3eccccccu, 0x00000000u, 0x3f19999au, 0x3f0f5c2au, 0x3e8f5c2au,
    0x00000000u, 0x3ee147acu, 0x3f0f5c2au, 0x00000000u, 0x40000000u, 0x00000000u, 0x00000000u,
    0x3eaaaaaau, 0x00000000u, 0x3f2aaaabu, 0x40200000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x3f000000u, 0x3f000000u, 0x3f000000u, 0x00000000u, 0x00000000u, 0x3f000000u, 0x3f000000u,
    0x00000000u};

// 제약 찾기 golden: 3 × 3 격자 두 층(아래 z = 0, 위 z ≈ 0.6)이다. 아래 0·1·3은 고정(삼각형
// (0, 1, 3)이 빠진다), 위 15의 기준 위치는 아래층에 붙어 있어 걸러진다. 위 13은 아래 4 바로 위라
// 동점 φ 여섯이다.
const Vec3 SpringTestFindPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.0f),
                                        Vec3(0.0f, 1.0f, 0.0f),
                                        Vec3(1.0f, 1.0f, 0.0f),
                                        Vec3(2.0f, 1.0f, 0.0f),
                                        Vec3(0.0f, 2.0f, 0.0f),
                                        Vec3(1.0f, 2.0f, 0.0f),
                                        Vec3(2.0f, 2.0f, 0.0f),
                                        Vec3(0.200000003f, 0.100000001f, 0.600000024f),
                                        Vec3(1.14999998f, 0.0500000007f, 0.620000005f),
                                        Vec3(2.0999999f, 0.119999997f, 0.579999983f),
                                        Vec3(0.219999999f, 0.949999988f, 0.610000014f),
                                        Vec3(1.0f, 1.0f, 0.600000024f),
                                        Vec3(2.04999995f, 1.10000002f, 0.589999974f),
                                        Vec3(0.180000007f, 2.01999998f, 0.629999995f),
                                        Vec3(1.12f, 2.07999992f, 0.569999993f),
                                        Vec3(2.20000005f, 1.89999998f, 0.600000024f)};
const Vec3 SpringTestFindReference[] = {Vec3(0.0f, 0.0f, 0.0f),
                                        Vec3(1.0f, 0.0f, 0.0f),
                                        Vec3(2.0f, 0.0f, 0.0f),
                                        Vec3(0.0f, 1.0f, 0.0f),
                                        Vec3(1.0f, 1.0f, 0.0f),
                                        Vec3(2.0f, 1.0f, 0.0f),
                                        Vec3(0.0f, 2.0f, 0.0f),
                                        Vec3(1.0f, 2.0f, 0.0f),
                                        Vec3(2.0f, 2.0f, 0.0f),
                                        Vec3(0.200000003f, 0.100000001f, 0.600000024f),
                                        Vec3(1.14999998f, 0.0500000007f, 0.620000005f),
                                        Vec3(2.0999999f, 0.119999997f, 0.579999983f),
                                        Vec3(0.219999999f, 0.949999988f, 0.610000014f),
                                        Vec3(1.0f, 1.0f, 0.600000024f),
                                        Vec3(2.04999995f, 1.10000002f, 0.589999974f),
                                        Vec3(0.100000001f, 2.0f, 0.0500000007f),
                                        Vec3(1.12f, 2.07999992f, 0.569999993f),
                                        Vec3(2.20000005f, 1.89999998f, 0.600000024f)};
const float SpringTestFindInverseMasses[] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                             1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 SpringTestFindTriangles[] = {
    0, 1,  3,  3,  1,  4,  1,  2,  4,  4,  2,  5,  3,  4,  6,  6,  4,  7,  4,  5,  7,  7,  5,  8,
    9, 10, 12, 12, 10, 13, 10, 11, 13, 13, 11, 14, 12, 13, 15, 15, 13, 16, 13, 14, 16, 16, 14, 17};
const uint32 SpringTestFindDynamicTriangles[] = {
    3,  1,  4,  1,  2,  4,  4,  2,  5,  3,  4,  6,  6,  4,  7,  4,  5,  7,  7,  5,  8,  9, 10,
    12, 12, 10, 13, 10, 11, 13, 13, 11, 14, 12, 13, 15, 15, 13, 16, 13, 14, 16, 16, 14, 17};
const uint32 SpringTestFindVertices[] = {4, 2, 5, 6, 7, 8, 9, 10, 12, 13, 11, 14, 15, 16, 17};
const uint32 SpringTestFindConstraints[] = {
    2,  13, 11, 14, 5,  16, 14, 17, 8,  13, 14, 16, 9,  3, 1,  4, 10, 4, 2,  5, 10, 1,
    2,  4,  10, 3,  1,  4,  12, 6,  4,  7,  12, 3,  4,  6, 12, 3, 1,  4, 13, 6, 4,  7,
    13, 3,  4,  6,  13, 4,  2,  5,  11, 1,  2,  4,  14, 4, 2,  5, 17, 7, 5,  8};
const uint32 SpringTestFindBarys[] = {
    0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u,
    0x3ef84d4au, 0x3f03d95bu, 0x3ee66666u, 0x3f0ccccdu, 0x00000000u, 0x3ee66668u, 0x3f0cccccu,
    0x00000000u, 0x3f4ccccdu, 0x3e199998u, 0x3d4ccccdu, 0x00000000u, 0x3f733333u, 0x3d4ccccdu,
    0x3ebae148u, 0x3f228f5cu, 0x00000000u, 0x3f47ae14u, 0x3e6147aeu, 0x00000000u, 0x3f47ae14u,
    0x3d4cccd0u, 0x3e2e147au, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3f7d70a3u, 0x3c23d73cu,
    0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3dccccd0u, 0x3f666666u};
const uint8 SpringTestFindFlips[] = {1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
constexpr float SpringTestFindThickness = 0.3f;

// 적용 golden: 삼각형 (0, 1, 2)와 입자 3(제약 둘 — 두 번째는 뒤집음), 고정 삼각형 (4, 5, 6)
// (δ > h로 건너뜀), 고정 입자 7(w = 0으로 건너뜀)이다.
const Vec3 SpringTestApplyX[] = {Vec3(0.0f, 0.0f, 0.0f),
                                 Vec3(2.0f, 0.200000003f, 0.100000001f),
                                 Vec3(0.300000012f, 1.79999995f, -0.100000001f),
                                 Vec3(0.699999988f, 0.600000024f, 0.349999994f),
                                 Vec3(5.0f, 5.0f, -5.0f),
                                 Vec3(6.0f, 5.0f, -5.0f),
                                 Vec3(5.0f, 6.0f, -5.0f),
                                 Vec3(5.5f, 5.5f, -2.0f)};
const Vec3 SpringTestApplyP[] = {Vec3(0.0500000007f, -0.0199999996f, 0.00999999978f),
                                 Vec3(1.97000003f, 0.24000001f, 0.100000001f),
                                 Vec3(0.310000002f, 1.81999993f, -0.129999995f),
                                 Vec3(0.819999993f, 0.530000031f, 0.0499999821f),
                                 Vec3(5.0f, 5.0f, -5.0f),
                                 Vec3(6.0f, 5.0f, -5.0f),
                                 Vec3(5.0f, 6.0f, -5.0f),
                                 Vec3(5.5f, 5.5f, -2.0f)};
const float SpringTestApplyInverseMasses[] = {1.0f, 0.5f, 2.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
const uint32 SpringTestApplyTriangles[] = {0, 1, 2, 4, 5, 6};
const uint32 SpringTestApplyConstraints[] = {3, 0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 6, 7, 4, 5, 6};
const Vec3 SpringTestApplyBarys[] = {
    Vec3(0.200000003f, 0.300000012f, 0.5f), Vec3(0.25f, 0.25f, 0.5f),
    Vec3(0.300000012f, 0.300000012f, 0.400000006f), Vec3(0.300000012f, 0.300000012f, 0.400000006f)};
const uint8 SpringTestApplyFlips[] = {0, 1, 0, 0};
constexpr float SpringTestApplyThickness = 0.4f;
constexpr float SpringTestApplyFriction = 0.6f;
const uint32 SpringTestApplyFrictionless[] = {
    0x3d441cf3u, 0xbc65ee45u, 0x3d073042u, 0x3ffc158du, 0x3e781f10u, 0x3dd3e9aeu,
    0x3e9b55ccu, 0x3febab01u, 0xbd8f8f6eu, 0x3f539cc8u, 0x3f024396u, 0xbc223cf0u,
    0x40a00000u, 0x40a00000u, 0xc0a00000u, 0x40c00000u, 0x40a00000u, 0xc0a00000u,
    0x40a00000u, 0x40c00000u, 0xc0a00000u, 0x40b00000u, 0x40b00000u, 0xc0000000u};
const uint32 SpringTestApplyFrictional[] = {
    0x3d7130acu, 0xbcaa2936u, 0x3d0d7d22u, 0x3ffd0d3bu, 0x3e734d3cu, 0x3dd5f6e0u,
    0x3eb61599u, 0x3fe78887u, 0xbd810dbeu, 0x3f463ce2u, 0x3f0a888bu, 0xbc8b2530u,
    0x40a00000u, 0x40a00000u, 0xc0a00000u, 0x40c00000u, 0x40a00000u, 0xc0a00000u,
    0x40a00000u, 0x40c00000u, 0xc0a00000u, 0x40b00000u, 0x40b00000u, 0xc0000000u};

// 이웃 끔 시험: 2 × 9 띠 격자(정점 0–17)와 삼각형 없는 정점 18이다.
const uint32 SpringTestStripTriangles[] = {
    0, 1, 9,  9,  1, 10, 1, 2, 10, 10, 2, 11, 2, 3, 11, 11, 3, 12, 3, 4, 12, 12, 4, 13,
    4, 5, 13, 13, 5, 14, 5, 6, 14, 14, 6, 15, 6, 7, 15, 15, 7, 16, 7, 8, 16, 16, 8, 17};
const uint32 SpringTestStripNeighbors0[] = {1, 2, 3, 4, 5, 9, 10, 11, 12, 13};
const uint32 SpringTestStripNeighbors9[] = {0, 1, 2, 3, 4, 5, 10, 11, 12, 13, 14};

// 두 층 천이다: 아래층(4 × 4, z = 0, MaxDistance 0.2)과 위층(4 × 4, z = 2.5, 자유)이 이어지지
// 않는다. 두께 1(h = 2, 질의 3)이고 기준 위치 거리 2.5는 거르기 문턱 2보다 멀다.
bool SpringTestLayerCloth(ClothingData& data, Allocator& allocator) noexcept {
    constexpr uint32 columns = 4;
    constexpr uint32 rows = 4;
    constexpr float upperHeight = 2.5f;
    data.config.dampingCoefficient = 0.0f;
    data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.config.useSelfCollisions = true;
    data.config.selfCollisionThickness = 1.0f;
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
    for (uint32 layer = 0; layer < 2; ++layer) {
        for (uint32 row = 0; row < rows; ++row) {
            for (uint32 column = 0; column < columns; ++column) {
                ClothVertexBones bones;
                bones.influenceCount = 1;
                bones.boneIndices[0] = 0;
                bones.boneWeights[0] = 1.0f;
                const float shift = layer == 0 ? 0.0f : 0.3f;
                const Vec3 position(static_cast<float>(column) + shift,
                                    static_cast<float>(row) + shift,
                                    layer == 0 ? 0.0f : upperHeight);
                if (!mesh.positions.TryPushBack(position) ||
                    !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                    !mesh.boneData.TryPushBack(bones) ||
                    !distances.Value()->values.TryPushBack(layer == 0 ? SpringTestPinned
                                                                      : SpringTestFree)) {
                    return false;
                }
            }
        }

        for (uint32 row = 0; row + 1 < rows; ++row) {
            for (uint32 column = 0; column + 1 < columns; ++column) {
                const uint32 corner = layer * rows * columns + row * columns + column;
                const uint32 quad[] = {corner,           corner + 1, corner + columns,
                                       corner + columns, corner + 1, corner + columns + 1};
                if (!mesh.indices.TryAppend(Span<const uint32>(quad, 6))) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 자리 시험: 아래 삼각형 (0, 1, 2)와 위 삼각형 (3, 4, 5)(0.3 위 — 두께 0.4)가 원점 반경 3 충돌 구
// 안에 걸친다. 위 삼각형의 기준 위치를 멀리 두어 거르기에 걸리지 않게 한다.
bool SpringTestPrepareAfter(Allocator& allocator, SpringTestDirect& direct,
                            ClothingData& data) noexcept {
    const Vec3 positions[] = {Vec3(2.5f, 0.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                              Vec3(2.5f, 1.5f, 0.0f), Vec3(2.8f, 0.3f, 0.3f),
                              Vec3(4.3f, 0.3f, 0.3f), Vec3(2.8f, 1.8f, 0.3f)};
    const float dynamic[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    const uint32 triangles[] = {0, 1, 2, 3, 4, 5};
    data.config.selfCollisionThickness = 0.4f;
    if (!direct.Init(allocator, Span<const Vec3>(positions, 6), Span<const float>(dynamic, 6),
                     Span<const uint32>(triangles, 6)) ||
        !direct.AddCollisionSphere(allocator, 3.0f)) {
        return false;
    }

    for (usize i = 3; i < 6; ++i) {
        direct.state.interpolatedAnimPositions[i] = positions[i] + Vec3(0.0f, 0.0f, 5.0f);
    }

    return true;
}

ClothSolverFrame SpringTestFrame(const Mat4* bones) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = SpringTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, -980.0f);
    return frame;
}

// 천을 stepCount번 진행한 위치다.
bool SpringTestRun(Allocator& allocator, const ClothingData& data, uint32 stepCount,
                   Array<Vec3>& out) noexcept {
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SpringTestFrame(bones);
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

// 12.4.1절: useSelfCollisions가 켜짐이다(켜지면 구 갈래가 없다). t = Max(t, 0), μ = Clamp(μ, 0,
// 1)다.
TEST(ClothCollisionSpring_Enable) {
    SystemAllocator allocator;
    ClothingData offData(allocator);
    SpringTestDirect off(allocator, offData);
    offData.config.useSelfCollisions = false;
    REQUIRE(off.Init(allocator, Span<const Vec3>(SpringTestFindPositions, 18),
                     Span<const float>(SpringTestFindInverseMasses, 18),
                     Span<const uint32>(SpringTestFindTriangles, 48)));
    CHECK(!off.Springs().enabled);
    CHECK(off.Springs().triangles.IsEmpty());
    CHECK(off.Springs().constraints.IsEmpty());

    // 구도 켜고 집합이 있어도 useSelfCollisions면 구 갈래가 없다(UE else if).
    ClothSimMesh mesh(allocator);
    REQUIRE(mesh.selfCollisionVertices.TryPushBack(0));
    ClothConfig both;
    both.useSelfCollisions = true;
    both.useSelfCollisionSpheres = true;
    ClothSolverLod sphereLod(allocator);
    REQUIRE(cloth_solver::BuildLodSelfCollisionSpheres(sphereLod, both, mesh));
    CHECK(!sphereLod.selfCollisionSpheres.enabled);

    const float thicknesses[] = {-1.0f, platform::PlatformMath::QuietNaN<float>(), -0.0f, 2.5f};
    const uint32 thicknessBits[] = {0u, 0u, 0u, 0x40200000u};
    const float frictions[] = {-1.0f, 2.0f, platform::PlatformMath::QuietNaN<float>(), 0.3f};
    const uint32 frictionBits[] = {0u, 0x3f800000u, 0x3f800000u, 0x3e99999au};
    for (usize c = 0; c < 4; ++c) {
        ClothingData data(allocator);
        SpringTestDirect direct(allocator, data);
        data.config.selfCollisionThickness = thicknesses[c];
        data.config.selfCollisionFriction = frictions[c];
        REQUIRE(direct.Init(allocator, Span<const Vec3>(SpringTestFindPositions, 18),
                            Span<const float>(SpringTestFindInverseMasses, 18),
                            Span<const uint32>(SpringTestFindTriangles, 48)));
        CHECK(direct.Springs().enabled);
        CHECK(SpringTestSameFloat(direct.Springs().thickness, thicknessBits[c]));
        CHECK(SpringTestSameFloat(direct.Springs().friction, frictionBits[c]));
    }
}

// 12.4.3절·12.4.8절: 세 꼭짓점 고정 삼각형은 빠지고 동적 정점은 첫 등장 차례·invM > 0이다. 버퍼
// 크기는 AddCloth에 정해진다.
TEST(ClothCollisionSpring_SubMesh) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SpringTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(SpringTestFindPositions, 18),
                        Span<const float>(SpringTestFindInverseMasses, 18),
                        Span<const uint32>(SpringTestFindTriangles, 48)));
    const ClothCollisionSprings& springs = direct.Springs();
    REQUIRE(springs.triangles.Size() == sizeof(SpringTestFindDynamicTriangles) / sizeof(uint32));
    for (usize i = 0; i < springs.triangles.Size(); ++i) {
        CHECK(springs.triangles[i] == SpringTestFindDynamicTriangles[i]);
    }

    REQUIRE(springs.vertices.Size() == sizeof(SpringTestFindVertices) / sizeof(uint32));
    for (usize i = 0; i < springs.vertices.Size(); ++i) {
        CHECK(springs.vertices[i] == SpringTestFindVertices[i]);
    }

    const usize triangleCount = springs.triangles.Size() / 3;
    CHECK(springs.elementKeys.Size() == triangleCount * 8 * 4);
    CHECK(springs.elementTriangles.Size() == triangleCount * 8);
    CHECK(springs.heads.Size() == 32);
    CHECK(springs.candidates.Size() == triangleCount);
    CHECK(springs.resultOrder.Size() == triangleCount);
    CHECK(springs.constraints.Size() == springs.vertices.Size() * 3 * 4);
    CHECK(springs.flips.Size() == springs.vertices.Size() * 3);

    // 모든 꼭짓점이 고정이면 동적 삼각형이 없고 init은 제약 0이다.
    const float kinematic[] = {0.0f, 0.0f, 0.0f};
    const uint32 single[] = {0, 1, 2};
    ClothingData fixedData(allocator);
    SpringTestDirect fixedCloth(allocator, fixedData);
    REQUIRE(fixedCloth.Init(allocator, Span<const Vec3>(SpringTestFindPositions, 3),
                            Span<const float>(kinematic, 3), Span<const uint32>(single, 3)));
    CHECK(fixedCloth.Springs().enabled);
    CHECK(fixedCloth.Springs().triangles.IsEmpty());
    CHECK(fixedCloth.Springs().vertices.IsEmpty());
    fixedCloth.InitSprings(fixedCloth.Springs());
    CHECK(fixedCloth.Springs().constraintCount == 0);
}

// 12.4.3절: 이웃 끔은 전체 삼각형 그래프 거리 1…5다(거리 5는 꺼지고 6은 켜진다). 삼각형 없는
// 정점의 이웃은 비어 있다(CXD28).
TEST(ClothCollisionSpring_Neighbors) {
    SystemAllocator allocator;
    Vec3 positions[19];
    float inverseMasses[19];
    for (usize i = 0; i < 19; ++i) {
        positions[i] = Vec3(static_cast<float>(i % 9), static_cast<float>(i / 9), 0.0f);
        inverseMasses[i] = 1.0f;
    }

    ClothingData data(allocator);
    SpringTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(positions, 19),
                        Span<const float>(inverseMasses, 19),
                        Span<const uint32>(SpringTestStripTriangles,
                                           sizeof(SpringTestStripTriangles) / sizeof(uint32))));
    const ClothCollisionSprings& springs = direct.Springs();
    REQUIRE(springs.neighborStarts.Size() == 20);
    const usize count0 = sizeof(SpringTestStripNeighbors0) / sizeof(uint32);
    REQUIRE(springs.neighborStarts[1] - springs.neighborStarts[0] == count0);
    for (usize i = 0; i < count0; ++i) {
        CHECK(springs.neighbors[springs.neighborStarts[0] + i] == SpringTestStripNeighbors0[i]);
    }

    const usize count9 = sizeof(SpringTestStripNeighbors9) / sizeof(uint32);
    REQUIRE(springs.neighborStarts[10] - springs.neighborStarts[9] == count9);
    for (usize i = 0; i < count9; ++i) {
        CHECK(springs.neighbors[springs.neighborStarts[9] + i] == SpringTestStripNeighbors9[i]);
    }

    CHECK(springs.neighborStarts[19] == springs.neighborStarts[18]);
    CHECK(springs.neighborStarts[19] == springs.neighbors.Size());
}

// 12.4.4절 2: L(s)·C(l)와 SSE FloorToInt32·CeilToInt32(x.5 짝수 반올림)다. s = 0은 1 / 0 = 무한이
// 범위 밖(INT32_MIN >> 1)이라 −31, s = 무한은 30이다. 해시 넷째 성분은 LOD다.
TEST(ClothCollisionSpring_Lod) {

    CHECK(cloth_solver::ClothCollisionSpringLod(0.3f) == -1);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(-1), 0x3f000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(0.5f) == -1);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(-1), 0x3f000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(0.75f) == 0);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(0), 0x3f800000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(1.0f) == 0);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(0), 0x3f800000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(1.5f) == 1);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(1), 0x40000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(4.0f) == 2);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(2), 0x40800000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(5.0f) == 3);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(3), 0x41000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(0.25f) == -2);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(-2), 0x3e800000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(2.0f) == 1);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(1), 0x40000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(0.0f) == -31);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(-31), 0x30000000u));
    CHECK(cloth_solver::ClothCollisionSpringLod(platform::PlatformMath::Infinity<float>()) == 30);
    CHECK(SpringTestSameFloat(cloth_solver::ClothCollisionSpringCellSize(30), 0x4e800000u));
    CHECK(cloth_solver::ClothSseFloorToInt32(2.5f) == 2);
    CHECK(cloth_solver::ClothSseCeilToInt32(2.5f) == 3);
    CHECK(cloth_solver::ClothSseFloorToInt32(-0.5f) == -1);
    CHECK(cloth_solver::ClothSseCeilToInt32(-0.5f) == 0);
    CHECK(cloth_solver::ClothSseFloorToInt32(1.0f) == 1);
    CHECK(cloth_solver::ClothSseCeilToInt32(1.0f) == 1);
    CHECK(cloth_solver::ClothSseFloorToInt32(1.5f) == 1);
    CHECK(cloth_solver::ClothSseCeilToInt32(1.5f) == 2);
    CHECK(cloth_solver::ClothSseFloorToInt32(-1.5f) == -2);
    CHECK(cloth_solver::ClothSseCeilToInt32(-1.5f) == -1);
    CHECK(cloth_solver::ClothSseFloorToInt32(0.49999997f) == 0);
    CHECK(cloth_solver::ClothSseCeilToInt32(0.49999997f) == 1);
    CHECK(cloth_solver::ClothCollisionSpringHash(1, -2, 3, -1) ==
          cloth_solver::ClothSelfCollisionHash(1, -2, 3));
    CHECK(cloth_solver::ClothCollisionSpringHash(0, 0, 0, 5) == 0x1439ea77u);
    CHECK(cloth_solver::ClothCollisionSpringHash(7, -3, 2, -13) == 0x20c004f7u);
}

// 12.4.4절: 원소 열쇠·삼각형·사슬·버킷과 쓴 LOD 차례([−10, 10] 밖은 처음 쓴 차례, 안은 오름차순)를
// 독립 모사와 대조한다. t = 1이면 최소 LOD 2(L(4t))가 작은 삼각형을 올린다.
TEST(ClothCollisionSpring_HashOrder) {
    SystemAllocator allocator;
    uint32 triangles[21];
    float inverseMasses[21];
    for (uint32 i = 0; i < 21; ++i) {
        triangles[i] = i;
        inverseMasses[i] = 1.0f;
    }

    const float thicknesses[] = {0.0f, 1.0f};
    const int32* const keys[] = {SpringTestHashThinKeys, SpringTestHashThickKeys};
    const uint32* const elementTriangles[] = {SpringTestHashThinTriangles,
                                              SpringTestHashThickTriangles};
    const int32* const nexts[] = {SpringTestHashThinNext, SpringTestHashThickNext};
    const int32* const heads[] = {SpringTestHashThinHeads, SpringTestHashThickHeads};
    const int32* const lods[] = {SpringTestHashThinLods, SpringTestHashThickLods};
    const uint32* const lodSizes[] = {SpringTestHashThinLodSizes, SpringTestHashThickLodSizes};
    const usize elementCounts[] = {sizeof(SpringTestHashThinTriangles) / sizeof(uint32),
                                   sizeof(SpringTestHashThickTriangles) / sizeof(uint32)};
    const usize lodCounts[] = {sizeof(SpringTestHashThinLods) / sizeof(int32),
                               sizeof(SpringTestHashThickLods) / sizeof(int32)};
    for (usize run = 0; run < 2; ++run) {
        ClothingData data(allocator);
        SpringTestDirect direct(allocator, data);
        data.config.selfCollisionThickness = thicknesses[run];
        REQUIRE(direct.Init(allocator, Span<const Vec3>(SpringTestHashPositions, 21),
                            Span<const float>(inverseMasses, 21),
                            Span<const uint32>(triangles, 21)));
        ClothCollisionSprings& springs = direct.Springs();
        direct.InitSprings(springs);
        REQUIRE(springs.elementCount == elementCounts[run]);
        for (usize e = 0; e < elementCounts[run]; ++e) {
            for (usize k = 0; k < 4; ++k) {
                CHECK(springs.elementKeys[e * 4 + k] == keys[run][e * 4 + k]);
            }

            CHECK(springs.elementTriangles[e] == elementTriangles[run][e]);
            CHECK(springs.elementNext[e] == nexts[run][e]);
        }

        REQUIRE(springs.heads.Size() == 16);
        for (usize b = 0; b < 16; ++b) {
            CHECK(springs.heads[b] == heads[run][b]);
        }

        REQUIRE(springs.usedLodCount == lodCounts[run]);
        for (usize u = 0; u < lodCounts[run]; ++u) {
            CHECK(springs.usedLods[u] == lods[run][u]);
            CHECK(SpringTestSameFloat(springs.usedLodSizes[u], lodSizes[run][u]));
        }
    }
}

// 12.4.4절 4: 아주 큰 유한 좌표(칸 크기가 LOD 30에 묶임)의 삼각형은 칸이 8을 넘어 원소를 넣지
// 않는다(UE ensureAlways 뒤 뺌). 상자와 쓴 LOD는 그대로 기록한다.
TEST(ClothCollisionSpring_OversizedTriangle) {
    constexpr float hugeCoordinate = 3.0e9f;
    constexpr int32 largestLod = 30;
    // 빈 버킷 머리 값이다(UE INDEX_NONE).
    constexpr int32 emptyBucket = -1;
    SystemAllocator allocator;
    const Vec3 positions[] = {{-hugeCoordinate, -hugeCoordinate, 0.0f},
                              {hugeCoordinate, -hugeCoordinate, 0.0f},
                              {-hugeCoordinate, hugeCoordinate, 0.0f}};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f};
    const uint32 triangles[] = {0, 1, 2};
    ClothingData data(allocator);
    SpringTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, Span<const Vec3>(positions, 3),
                        Span<const float>(inverseMasses, 3), Span<const uint32>(triangles, 3)));
    ClothCollisionSprings& springs = direct.Springs();
    direct.InitSprings(springs);
    CHECK(springs.elementCount == 0);
    for (const int32 head : springs.heads) {
        CHECK(head == emptyBucket);
    }

    REQUIRE(springs.boundsMax.Size() == 1);
    CHECK(springs.boundsMax[0].x == hugeCoordinate);
    CHECK(springs.boundsMin[0].y == -hugeCoordinate);
    REQUIRE(springs.usedLodCount == 1);
    CHECK(springs.usedLods[0] == largestLod);
}

// 12.4.5절 3: UE FindClosestPointAndBaryOnTriangle 전체 식(영역 판정·퇴화)의 Q·무게 bit다.
TEST(ClothCollisionSpring_Closest) {
    constexpr usize caseCount = sizeof(SpringTestClosestInputs) / sizeof(Vec3) / 4;
    for (usize c = 0; c < caseCount; ++c) {
        const Vec3* input = SpringTestClosestInputs + c * 4;
        Vec3 bary(-1.0f, -1.0f, -1.0f);
        const Vec3 closest =
            cloth_solver::ClothClosestPointOnTriangle(input[0], input[1], input[2], input[3], bary);
        CHECK(SpringTestSameVec(closest, SpringTestClosestBits + c * 6));
        CHECK(SpringTestSameVec(bary, SpringTestClosestBits + c * 6 + 3));
    }
}

// 12.4.5절: 제약 목록(입자·삼각형·무게·뒤집음)이 독립 모사와 같다. 셋 넘는 결과의 φ 정렬(동점 —
// 불안정 선택 정렬 차례), 기준 위치 거르기, 이웃 끔, 고정 삼각형 제외를 포함한다. init은 p가 아니라
// x로 찾는다(12.4.2절).
TEST(ClothCollisionSpring_FindGolden) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    SpringTestDirect direct(allocator, data);
    data.config.selfCollisionThickness = SpringTestFindThickness;
    REQUIRE(direct.Init(allocator, Span<const Vec3>(SpringTestFindPositions, 18),
                        Span<const float>(SpringTestFindInverseMasses, 18),
                        Span<const uint32>(SpringTestFindTriangles, 48)));
    for (usize i = 0; i < 18; ++i) {
        direct.state.interpolatedAnimPositions[i] = SpringTestFindReference[i];
        direct.state.p[i] = SpringTestFindPositions[i] + Vec3(3.0f, -2.0f, 7.0f);
    }

    ClothCollisionSprings& springs = direct.Springs();
    direct.InitSprings(springs);
    const usize count = sizeof(SpringTestFindFlips) / sizeof(uint8);
    REQUIRE(springs.constraintCount == count);
    for (usize c = 0; c < count; ++c) {
        for (usize k = 0; k < 4; ++k) {
            CHECK(springs.constraints[c * 4 + k] == SpringTestFindConstraints[c * 4 + k]);
        }

        CHECK(SpringTestSameVec(springs.barys[c], SpringTestFindBarys + c * 3));
        CHECK(springs.flips[c] == SpringTestFindFlips[c]);
    }

    // 다시 부르면 같은 목록이다(이전 substep 자료를 비운다).
    direct.InitSprings(springs);
    CHECK(springs.constraintCount == count);
}

// 12.4.6절: 제약 차례 적용(Gauss-Seidel), 마찰 0·0.6, 뒤집음, δ > h 건너뜀, w ≤ 1e-7 건너뜀을 독립
// 모사와 bit 대조한다. 차례를 뒤집으면 입자 3이 다르다.
TEST(ClothCollisionSpring_ApplyGolden) {
    SystemAllocator allocator;
    const float frictions[] = {0.0f, SpringTestApplyFriction};
    const uint32* const expected[] = {SpringTestApplyFrictionless, SpringTestApplyFrictional};
    for (usize run = 0; run < 3; ++run) {
        ClothingData data(allocator);
        SpringTestDirect direct(allocator, data);
        REQUIRE(direct.Init(allocator, Span<const Vec3>(SpringTestApplyX, 8),
                            Span<const float>(SpringTestApplyInverseMasses, 8),
                            Span<const uint32>(SpringTestApplyTriangles, 6)));
        for (usize i = 0; i < 8; ++i) {
            direct.state.p[i] = SpringTestApplyP[i];
        }

        ClothCollisionSprings& springs = direct.Springs();
        REQUIRE(springs.flips.Size() >= 4);
        springs.thickness = SpringTestApplyThickness;
        springs.friction = run == 0 ? frictions[0] : frictions[1];
        for (usize c = 0; c < 4; ++c) {
            const usize source = run == 2 ? 3 - c : c;
            for (usize k = 0; k < 4; ++k) {
                springs.constraints[c * 4 + k] = SpringTestApplyConstraints[source * 4 + k];
            }

            springs.barys[c] = SpringTestApplyBarys[source];
            springs.flips[c] = SpringTestApplyFlips[source];
        }

        springs.constraintCount = 4;
        cloth_solver::ApplyCollisionSprings(direct.state, springs);
        if (run < 2) {
            for (usize i = 0; i < 8; ++i) {
                CHECK(SpringTestSameVec(direct.state.p[i], expected[run] + i * 3));
            }
        } else {
            CHECK(!SpringTestSameVec(direct.state.p[3], SpringTestApplyFrictional + 9));
        }
    }
}

// 12.4.2절: substep 진행은 init(x) 뒤 반복마다 충돌 규칙 → collision spring 적용이다. 같은 함수를
// 그 차례로 손으로 부른 값과 bit가 같고, spring → 충돌 차례와는 다르다. 반복 수 2도 같다.
TEST(ClothCollisionSpring_AfterCollision) {
    SystemAllocator allocator;
    const uint32 iterationCounts[] = {1, 2};
    for (const uint32 iterationCount : iterationCounts) {
        ClothingData advancedData(allocator);
        SpringTestDirect advanced(allocator, advancedData);
        REQUIRE(SpringTestPrepareAfter(allocator, advanced, advancedData));
        ClothingData manualData(allocator);
        SpringTestDirect manual(allocator, manualData);
        REQUIRE(SpringTestPrepareAfter(allocator, manual, manualData));
        ClothingData reversedData(allocator);
        SpringTestDirect reversed(allocator, reversedData);
        REQUIRE(SpringTestPrepareAfter(allocator, reversed, reversedData));

        // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
        advanced.cloth.config = advanced.cloth.data->config;
        REQUIRE(cloth_solver::AdvanceOneTimeStep(advanced.state, advanced.cloth,
                                                 advanced.cloth.lods[0], SpringTestDelta,
                                                 iterationCount));
        manual.InitSprings(manual.Springs());
        reversed.InitSprings(reversed.Springs());
        REQUIRE(manual.Springs().constraintCount > 0);
        for (uint32 iteration = 0; iteration < iterationCount; ++iteration) {
            cloth_solver::ApplyClothCollisions(manual.state, manual.cloth, manual.cloth.lods[0],
                                               SpringTestDelta, 0.0f, 0.0f);
            cloth_solver::ApplyCollisionSprings(manual.state, manual.Springs());
            cloth_solver::ApplyCollisionSprings(reversed.state, reversed.Springs());
            cloth_solver::ApplyClothCollisions(reversed.state, reversed.cloth,
                                               reversed.cloth.lods[0], SpringTestDelta, 0.0f, 0.0f);
        }

        CHECK(SpringTestSameSpan(advanced.state.x.View(), manual.state.p.View()));
        CHECK(!SpringTestSameSpan(advanced.state.x.View(), reversed.state.p.View()));
    }
}

// 12.4.11절 진행: 6 step 동안 떨어지는 위층은 같은 자리 아래층 정점보다 1 넘게 위에 남고, 끈 천은
// 아래층을 지나간다. 같은 입력 두 solver는 같은 bit다.
TEST(ClothCollisionSpring_Progress) {
    SystemAllocator allocator;
    constexpr uint32 stepCount = 6;
    ClothingData data(allocator);
    REQUIRE(SpringTestLayerCloth(data, allocator));
    Array<Vec3> enabled(allocator);
    REQUIRE(SpringTestRun(allocator, data, stepCount, enabled));
    Array<Vec3> again(allocator);
    REQUIRE(SpringTestRun(allocator, data, stepCount, again));
    CHECK(SpringTestSameSpan(enabled.View(), again.View()));

    ClothingData offData(allocator);
    REQUIRE(SpringTestLayerCloth(offData, allocator));
    offData.config.useSelfCollisions = false;
    Array<Vec3> off(allocator);
    REQUIRE(SpringTestRun(allocator, offData, stepCount, off));
    for (usize i = 16; i < 32; ++i) {
        CHECK(enabled[i].z > enabled[i - 16].z + 1.0f);
        CHECK(off[i].z < off[i - 16].z);
    }
}

// 12.4.8절: AddCloth의 n번째 할당 실패는 OutOfMemory이고 solver는 그대로다.
TEST(ClothCollisionSpring_AddClothAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    ClothingData data(allocator);
    REQUIRE(SpringTestLayerCloth(data, allocator));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SpringTestFrame(bones);
    bool added = false;
    for (uint64 attempt = 1; attempt < 2000 && !added; ++attempt) {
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

// 12.4.8절: Step은 할당하지 않는다(첫 할당이 실패하는 allocator로도 성공하고 같은 bit다).
TEST(ClothCollisionSpring_StepAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    ClothingData data(allocator);
    REQUIRE(SpringTestLayerCloth(data, allocator));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = SpringTestFrame(bones);
    ClothSolver solver(failing);
    failing.DisableFailure();
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < 3; ++step) {
        failing.FailOnAttempt(1);
        REQUIRE(solver.Step(frame));
    }

    Array<Vec3> expected(allocator);
    REQUIRE(SpringTestRun(allocator, data, 3, expected));
    CHECK(SpringTestSameSpan(solver.Positions(0), expected.View()));
}

} // namespace cloth_collision_spring_tests_file
