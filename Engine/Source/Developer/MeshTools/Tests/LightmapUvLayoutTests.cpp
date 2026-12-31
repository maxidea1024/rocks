#include "MeshToolsTestSupport.h"

#include "../Private/LightmapUvLayout.h"
#include "LightmapUvTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <MeshTools/LightmapUvTexels.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Task/WorkerScheduler.h>

// 라이트맵 UV 생성 시험이다(Docs/Design/Ignis 5.3절, 14.7.1·14.7.5절 — UE FLayoutUV 판 10). 겹침은
// 할당기 래스터와 독립된 판정(삼각형 쌍 분리축 검사, double)으로 본다.
using namespace rocks;
namespace lightmap_uv_layout_tests_file {

using namespace rocks::mesh_tools_test;
using mesh_build::LayoutLightmapUvs;
using mesh_build::LightmapUvLayoutFailure;
using mesh_build::LightmapUvLayoutFailureReason;
using mesh_build::LightmapUvLayoutInput;
using mesh_build::LightmapUvLayoutResult;

// 시험 해상도다(설정 값 — 배치 해상도는 2를 뺀 값).
constexpr uint32 Resolution = 64;

// 병렬 시도가 켜지는 해상도다(배치 해상도 R ≥ 1000).
constexpr uint32 ParallelResolution = 1024;

// wedge 단위 메시다. groups는 삼각형마다 따로 놓여야 하는 묶음 번호다(다른 묶음끼리만 겹침을 본다).
struct LayoutMesh {
    explicit LayoutMesh(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), uvs(allocator), groups(allocator),
          overlaps(allocator) {
    }

    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<Vec2> uvs;
    Array<uint32> groups;
    mesh_build::OverlappingWedges overlaps;
};

bool AddTriangle(LayoutMesh& mesh, const Vec3 (&points)[3], const Vec2 (&uvs)[3],
                 const Vec3& normal, uint32 group) noexcept {
    for (uint32 k = 0; k < 3; ++k) {
        if (!mesh.positions.TryPushBack(points[k]) || !mesh.normals.TryPushBack(normal) ||
            !mesh.uvs.TryPushBack(uvs[k])) {
            return false;
        }
    }

    return static_cast<bool>(mesh.groups.TryPushBack(group));
}

// 사각형 p0 p1 p2 p3을 삼각형 (0, 1, 2)·(0, 2, 3)으로 넣는다.
bool AddQuad(LayoutMesh& mesh, const Vec3 (&points)[4], const Vec2 (&uvs)[4], const Vec3& normal,
             uint32 group) noexcept {
    const Vec3 first[3] = {points[0], points[1], points[2]};
    const Vec2 firstUv[3] = {uvs[0], uvs[1], uvs[2]};
    const Vec3 second[3] = {points[0], points[2], points[3]};
    const Vec2 secondUv[3] = {uvs[0], uvs[2], uvs[3]};
    return AddTriangle(mesh, first, firstUv, normal, group) &&
           AddTriangle(mesh, second, secondUv, normal, group);
}

// z = 0 평면 사각형 [x0, x1] × [y0, y1]이다(UV는 uv0에서 시작하는 단위 정사각형, flipU면 u 뒤집기).
bool AddPlaneQuad(LayoutMesh& mesh, float x0, float y0, float x1, float y1, const Vec2& uv0,
                  uint32 group, bool flipU = false) noexcept {
    const Vec3 points[4] = {Vec3(x0, y0, 0), Vec3(x1, y0, 0), Vec3(x1, y1, 0), Vec3(x0, y1, 0)};
    const float u0 = flipU ? uv0.x + 1.0f : uv0.x;
    const float u1 = flipU ? uv0.x : uv0.x + 1.0f;
    const Vec2 uvs[4] = {Vec2(u0, uv0.y), Vec2(u1, uv0.y), Vec2(u1, uv0.y + 1.0f),
                         Vec2(u0, uv0.y + 1.0f)};
    return AddQuad(mesh, points, uvs, Vec3(0, 0, 1), group);
}

// 같은 위치 wedge 테이블을 모든 쌍으로 만든다(FindOverlappingWedges와 같은 규칙 — 다른 wedge만,
// 오름차순).
bool BuildOverlaps(LayoutMesh& mesh) noexcept {
    const uint32 wedges = static_cast<uint32>(mesh.positions.Size());
    if (!mesh.overlaps.starts.TryResize(static_cast<usize>(wedges) + 1)) {
        return false;
    }

    mesh.overlaps.items.Clear();
    for (uint32 wedge = 0; wedge < wedges; ++wedge) {
        mesh.overlaps.starts[wedge] = mesh.overlaps.items.Size();
        for (uint32 other = 0; other < wedges; ++other) {
            if (other != wedge &&
                mesh_build::PointsEqual(mesh.positions[wedge], mesh.positions[other],
                                        MeshPointsSameThreshold) &&
                !mesh.overlaps.items.TryPushBack(other)) {
                return false;
            }
        }
    }

    mesh.overlaps.starts[wedges] = mesh.overlaps.items.Size();
    return true;
}

struct LayoutJob {
    const LightmapUvLayoutInput* input = nullptr;
    LightmapUvLayoutResult* result = nullptr;
    LightmapUvLayoutFailure* failure = nullptr;
    Result<void> status = Result<void>::Success();
};

// 빌더와 같이 결정적 부동소수점 환경 안에서 부른다.
Result<void>
Layout(const LayoutMesh& mesh, uint32 resolution, LightmapUvLayoutResult& result,
       LightmapUvLayoutFailure* failure = nullptr, WorkerScheduler* scheduler = nullptr,
       uint32 parallelThreshold = mesh_build::LightmapUvParallelChartThreshold) noexcept {
    LightmapUvLayoutInput input;
    input.positions = mesh.positions.View();
    input.normals = mesh.normals.View();
    input.texCoords = mesh.uvs.View();
    input.overlapping = &mesh.overlaps;
    input.minLightmapResolution = resolution;
    input.scheduler = scheduler;
    input.parallelChartThreshold = parallelThreshold;
    LayoutJob job{&input, &result, failure, Result<void>::Success()};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<LayoutJob*>(context);
            run.status = LayoutLightmapUvs(*run.input, *run.result, run.failure);
        },
        &job);
    return Move(job.status);
}

bool InUnitSquare(const LightmapUvLayoutResult& result) noexcept {
    for (const Vec2& uv : result.texCoords) {
        if (!(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)) {
            return false;
        }
    }

    return true;
}

bool SameBits(const LightmapUvLayoutResult& a, const LightmapUvLayoutResult& b) noexcept {
    return a.chartCount == b.chartCount && a.texCoords.Size() == b.texCoords.Size() &&
           a.triangleOrder.Size() == b.triangleOrder.Size() &&
           platform::MemoryEquals(a.texCoords.Data(), b.texCoords.Data(),
                                  a.texCoords.Size() * sizeof(Vec2)) &&
           platform::MemoryEquals(a.triangleOrder.Data(), b.triangleOrder.Data(),
                                  a.triangleOrder.Size() * sizeof(uint32)) &&
           platform::MemoryEquals(&a.efficiency, &b.efficiency, sizeof(float));
}

// 결과를 쓰는 삼각형 순서가 모든 삼각형을 한 번씩 담는지다(UE CommitPackedUVs 순서 — chart 범위가
// 정렬된 삼각형을 나눈다).
bool OrderIsPermutation(const LightmapUvLayoutResult& result, usize triangles) noexcept {
    if (result.triangleOrder.Size() != triangles) {
        return false;
    }

    Array<uint8> seen(result.triangleOrder.GetAllocator());
    if (!seen.TryResize(triangles)) {
        return false;
    }

    for (const uint32 triangle : result.triangleOrder) {
        if (triangle >= triangles || seen[triangle] != 0) {
            return false;
        }

        seen[triangle] = 1;
    }

    return true;
}

// 다른 묶음 삼각형 쌍의 내부가 겹치는 수다(공용 판정 — 퇴화 삼각형은 뺀다).
uint32 CountGroupOverlaps(const LayoutMesh& mesh, const LightmapUvLayoutResult& result) noexcept {
    const auto uv = [&result](uint32 triangle, uint32 k) noexcept {
        return result.texCoords[3 * static_cast<usize>(triangle) + k];
    };
    return lightmap_uv_test::CountGroupOverlaps(uv, mesh.groups.View());
}

// 결과를 해상도 resolution의 라이트맵에 놓았을 때 잘못된 texel의 수다. half면 half UV로 반올림한
// 값을 본다(쿠킹한 메시의 기본 형식).
uint32 CountBadTexels(const LayoutMesh& mesh, const LightmapUvLayoutResult& result,
                      uint32 resolution, bool half) noexcept {
    SystemAllocator allocator;
    Array<Vec2> uvs(allocator);
    Array<uint32> indices(allocator);
    for (const Vec2& uv : result.texCoords) {
        const Vec2 rounded(Float16::FromFloat(uv.x).ToFloat(), Float16::FromFloat(uv.y).ToFloat());
        if (!indices.TryPushBack(static_cast<uint32>(uvs.Size())) ||
            !uvs.TryPushBack(half ? rounded : uv)) {
            return NumericLimits<uint32>::Max();
        }
    }

    LightmapUvTexels found(allocator);
    return FindLightmapUvTexels({mesh.positions.View(), uvs.View(), indices.View()}, resolution,
                                found)
               ? found.overlappingCount + found.crowdedCount
               : NumericLimits<uint32>::Max();
}

// 모든 메시가 지켜야 하는 것: 성공, [0, 1] 안, 두 번 돌려 bit 같음, 다른 묶음끼리 겹침 없음, 배치한
// 해상도에서 겹치거나 여백이 모자란 texel 없음(14.19.7절).
void CheckLayout(const LayoutMesh& mesh, uint32 expectedCharts) noexcept {
    SystemAllocator allocator;
    LightmapUvLayoutResult first(allocator);
    LightmapUvLayoutResult second(allocator);
    REQUIRE(Layout(mesh, Resolution, first));
    REQUIRE(Layout(mesh, Resolution, second));
    CHECK(first.chartCount == expectedCharts);
    CHECK(first.texCoords.Size() == mesh.positions.Size());
    CHECK(OrderIsPermutation(first, mesh.groups.Size()));
    CHECK(first.efficiency > 0.0f);
    CHECK(first.efficiency <= 1.0f);
    CHECK(InUnitSquare(first));
    CHECK(SameBits(first, second));
    CHECK(CountGroupOverlaps(mesh, first) == 0);
    CHECK(CountBadTexels(mesh, first, Resolution, false) == 0);
    CHECK(CountBadTexels(mesh, first, Resolution, true) == 0);
}

// 평면 사각형 하나는 chart 하나다.
TEST(LightmapUvLayout_PlaneQuad) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 1);
}

// 면마다 UV 섬이 따로인 상자는 면마다 chart 하나다(모서리는 위치만 같고 UV·법선이 달라 잇지
// 않는다).
TEST(LightmapUvLayout_BoxIslands) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    const float s = 50.0f;
    const Vec3 c[8] = {Vec3(-s, -s, -s), Vec3(s, -s, -s), Vec3(s, s, -s), Vec3(-s, s, -s),
                       Vec3(-s, -s, s),  Vec3(s, -s, s),  Vec3(s, s, s),  Vec3(-s, s, s)};
    const uint32 faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
                                {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    const Vec3 normals[6] = {Vec3(0, 0, -1), Vec3(0, 0, 1), Vec3(0, -1, 0),
                             Vec3(1, 0, 0),  Vec3(0, 1, 0), Vec3(-1, 0, 0)};
    for (uint32 face = 0; face < 6; ++face) {
        const Vec3 points[4] = {c[faces[face][0]], c[faces[face][1]], c[faces[face][2]],
                                c[faces[face][3]]};
        const float u = 2.0f * static_cast<float>(face);
        const Vec2 uvs[4] = {Vec2(u, 0), Vec2(u + 1, 0), Vec2(u + 1, 1), Vec2(u, 1)};
        REQUIRE(AddQuad(mesh, points, uvs, normals[face], face));
    }

    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 6);

    // 배치한 것보다 성긴 라이트맵에서는 섬 사이가 한 texel도 안 된다.
    LightmapUvLayoutResult result(allocator);
    REQUIRE(Layout(mesh, Resolution, result));
    CHECK(CountBadTexels(mesh, result, Resolution / 4, false) > 0);
}

// 폭이 1/32 texel보다 좁은 섬은 래스터에 칠해지지 않아 자리를 받지 못하고 (0, 0)에 놓인다(UE와
// 같다). 다른 섬과 함께 읽는 texel이 표시된다.
TEST(LightmapUvLayout_SliverIslandShowsBadTexels) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
    const Vec3 points[4] = {Vec3(200, 0, 0), Vec3(300, 0, 0), Vec3(300, 0.005f, 0),
                            Vec3(200, 0.005f, 0)};
    const Vec2 uvs[4] = {Vec2(3, 0), Vec2(4, 0), Vec2(4, 0.00005f), Vec2(3, 0.00005f)};
    REQUIRE(AddQuad(mesh, points, uvs, Vec3(0, 0, 1), 1));
    REQUIRE(BuildOverlaps(mesh));
    LightmapUvLayoutResult result(allocator);
    REQUIRE(Layout(mesh, Resolution, result));
    CHECK(result.chartCount == 2);
    CHECK(CountBadTexels(mesh, result, Resolution, false) > 0);
}

// 원본 UV가 모두 같은 사각형인 떨어진 면 넷은 chart 넷으로 겹치지 않게 놓인다.
TEST(LightmapUvLayout_SharedSourceUvsSeparated) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    for (uint32 quad = 0; quad < 4; ++quad) {
        const float x = 200.0f * static_cast<float>(quad);
        REQUIRE(AddPlaneQuad(mesh, x, 0, x + 100, 100, Vec2(0, 0), quad));
    }

    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 4);
}

// 잇기: 맞닿은 두 사각형의 UV가 같은 단위 정사각형(타일)이면 평행 이동 짝으로 이어져 chart 하나다.
// 오른쪽 사각형의 UV를 멀리(u 5–6) 옮기면 잇지 않는다 — UE는 두 경계 판정 모두 지금 chart의 범위를
// 보므로 짝 UV가 지금 chart의 반대 경계에 있어야 한다(UE와 같은 결과를 위해 그대로 옮겼다).
TEST(LightmapUvLayout_TiledStripJoins) {
    SystemAllocator allocator;
    {
        LayoutMesh mesh(allocator);
        REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
        REQUIRE(AddPlaneQuad(mesh, 100, 0, 200, 100, Vec2(0, 0), 1));
        REQUIRE(BuildOverlaps(mesh));
        CheckLayout(mesh, 1);
    }

    LayoutMesh far(allocator);
    REQUIRE(AddPlaneQuad(far, 0, 0, 100, 100, Vec2(0, 0), 0));
    REQUIRE(AddPlaneQuad(far, 100, 0, 200, 100, Vec2(5, 0), 1));
    REQUIRE(BuildOverlaps(far));
    CheckLayout(far, 2);
}

// 잇기는 세로(v 방향)로도 되고, 셋 이상 이어진 줄도 chart 하나가 된다.
TEST(LightmapUvLayout_TiledJoinsVerticalAndChain) {
    SystemAllocator allocator;
    {
        LayoutMesh vertical(allocator);
        REQUIRE(AddPlaneQuad(vertical, 0, 0, 100, 100, Vec2(0, 0), 0));
        REQUIRE(AddPlaneQuad(vertical, 0, 100, 100, 200, Vec2(0, 0), 1));
        REQUIRE(BuildOverlaps(vertical));
        CheckLayout(vertical, 1);
    }

    LayoutMesh chain(allocator);
    constexpr uint32 ChainQuads = 3;
    for (uint32 quad = 0; quad < ChainQuads; ++quad) {
        const float x = 100.0f * static_cast<float>(quad);
        REQUIRE(AddPlaneQuad(chain, x, 0, x + 100, 100, Vec2(0, 0), quad));
    }

    REQUIRE(BuildOverlaps(chain));
    CheckLayout(chain, 1);
}

// 매끈한 원통 옆면에서 조각마다 UV가 같은 타일이면 잇기 짝이 고리를 이룬다. 고리 하나를 끊고 이어
// chart 하나가 된다.
TEST(LightmapUvLayout_TiledRingBreaksLoop) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    constexpr uint32 Segments = 8;
    const float radius = 50.0f;
    const float height = 100.0f;
    for (uint32 segment = 0; segment < Segments; ++segment) {
        const float a0 = math::TwoPi<float> * static_cast<float>(segment) / Segments;
        const float a1 = math::TwoPi<float> * static_cast<float>(segment + 1) / Segments;
        const Vec3 n0(math::Cos(a0), math::Sin(a0), 0);
        const Vec3 n1(math::Cos(a1), math::Sin(a1), 0);
        const Vec3 p0(radius * n0.x, radius * n0.y, 0);
        const Vec3 p1(radius * n1.x, radius * n1.y, 0);
        const Vec3 p2(radius * n1.x, radius * n1.y, height);
        const Vec3 p3(radius * n0.x, radius * n0.y, height);
        const Vec3 first[3] = {p0, p1, p2};
        const Vec2 firstUv[3] = {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1)};
        const Vec3 second[3] = {p0, p2, p3};
        const Vec2 secondUv[3] = {Vec2(0, 0), Vec2(1, 1), Vec2(0, 1)};

        // 꼭짓점 법선(매끈)이라 seam 양쪽 wedge의 법선이 같다.
        const uint32 start = static_cast<uint32>(mesh.positions.Size());
        REQUIRE(AddTriangle(mesh, first, firstUv, n0, segment));
        REQUIRE(AddTriangle(mesh, second, secondUv, n0, segment));
        mesh.normals[start + 1] = n1;
        mesh.normals[start + 2] = n1;
        mesh.normals[start + 4] = n1;
    }

    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 1);
}

// 균일·축별 재조정: 아주 긴 띠와 작은 사각형도 겹치지 않고 [0, 1] 안에 놓인다.
TEST(LightmapUvLayout_RebalanceLongStrip) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    const Vec3 points[4] = {Vec3(0, 0, 0), Vec3(2000, 0, 0), Vec3(2000, 20, 0), Vec3(0, 20, 0)};
    const Vec2 uvs[4] = {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1)};
    REQUIRE(AddQuad(mesh, points, uvs, Vec3(0, 0, 1), 0));
    REQUIRE(AddPlaneQuad(mesh, 3000, 0, 3030, 30, Vec2(3, 3), 1));
    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 2);
}

// 거울 UV: 맞닿은 두 사각형 가운데 하나의 u를 뒤집으면 winding이 달라 묶지 않고, 거울 짝은 잇지
// 않는다.
TEST(LightmapUvLayout_MirroredPairNotJoined) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
    REQUIRE(AddPlaneQuad(mesh, 100, 0, 200, 100, Vec2(0, 0), 1, true));
    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 2);

    // 뒤집은 사각형 하나도 chart 하나다.
    LayoutMesh single(allocator);
    REQUIRE(AddPlaneQuad(single, 0, 0, 100, 100, Vec2(0, 0), 0, true));
    REQUIRE(BuildOverlaps(single));
    CheckLayout(single, 1);
}

// UV가 접힌 사각형: 대각선을 나누는 두 삼각형의 UV 감기 방향이 반대라 chart가 둘로 갈린다. 코너를
// 나누는 두 삼각형이 다른 chart에 들어가는 경우라, 빌더가 코너에 쓰는 값은 결과의 삼각형 순서
// (UE CommitPackedUVs — chart 순서)를 따라야 한다(Docs/Design/Ignis 14.7.2절).
TEST(LightmapUvLayout_FoldedQuadSplits) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    const Vec3 points[4] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(100, 100, 0), Vec3(0, 100, 0)};
    // 둘째 삼각형 (0, 2, 3)의 UV (0, 0)·(1, 1)·(1, 0)은 첫째 (0, 0)·(1, 0)·(1, 1)과 감기가 반대다.
    const Vec2 uvs[4] = {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(1, 0)};
    const Vec3 first[3] = {points[0], points[1], points[2]};
    const Vec2 firstUv[3] = {uvs[0], uvs[1], uvs[2]};
    const Vec3 second[3] = {points[0], points[2], points[3]};
    const Vec2 secondUv[3] = {uvs[0], uvs[2], uvs[3]};
    REQUIRE(AddTriangle(mesh, first, firstUv, Vec3(0, 0, 1), 0));
    REQUIRE(AddTriangle(mesh, second, secondUv, Vec3(0, 0, 1), 1));
    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 2);
}

// 원통 옆면(seam 하나): UV가 이어진 이웃은 묶여 chart 하나다.
TEST(LightmapUvLayout_Cylinder) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    constexpr uint32 Segments = 16;
    const float radius = 50.0f;
    const float height = 100.0f;
    for (uint32 segment = 0; segment < Segments; ++segment) {
        const float a0 = math::TwoPi<float> * static_cast<float>(segment) / Segments;
        const float a1 = math::TwoPi<float> * static_cast<float>(segment + 1) / Segments;
        const float am = 0.5f * (a0 + a1);
        const Vec3 points[4] = {Vec3(radius * math::Cos(a0), radius * math::Sin(a0), 0),
                                Vec3(radius * math::Cos(a1), radius * math::Sin(a1), 0),
                                Vec3(radius * math::Cos(a1), radius * math::Sin(a1), height),
                                Vec3(radius * math::Cos(a0), radius * math::Sin(a0), height)};
        const float u0 = static_cast<float>(segment) / Segments;
        const float u1 = static_cast<float>(segment + 1) / Segments;
        const Vec2 uvs[4] = {Vec2(u0, 0), Vec2(u1, 0), Vec2(u1, 1), Vec2(u0, 1)};
        REQUIRE(AddQuad(mesh, points, uvs, Vec3(math::Cos(am), math::Sin(am), 0), 0));
    }

    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 1);
}

// 퇴화가 섞인 입력: 위치가 한 줄인 삼각형과 UV가 한 점인 삼각형도 배치된다(chart 셋).
TEST(LightmapUvLayout_DegenerateTriangles) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
    const Vec3 line[3] = {Vec3(300, 0, 0), Vec3(350, 0, 0), Vec3(400, 0, 0)};
    const Vec2 lineUv[3] = {Vec2(0, 0), Vec2(0.5f, 0), Vec2(1, 0)};
    REQUIRE(AddTriangle(mesh, line, lineUv, Vec3(0, 0, 1), 1));
    const Vec3 spread[3] = {Vec3(500, 0, 0), Vec3(600, 0, 0), Vec3(500, 100, 0)};
    const Vec2 pointUv[3] = {Vec2(0.3f, 0.3f), Vec2(0.3f, 0.3f), Vec2(0.3f, 0.3f)};
    REQUIRE(AddTriangle(mesh, spread, pointUv, Vec3(0, 0, 1), 2));
    REQUIRE(BuildOverlaps(mesh));
    CheckLayout(mesh, 3);
}

// 실패: chart 수가 R²보다 많음(설정 3 → R 1), UV 면적 합 0, 입력 오류.
TEST(LightmapUvLayout_Failures) {
    SystemAllocator allocator;
    LayoutMesh two(allocator);
    REQUIRE(AddPlaneQuad(two, 0, 0, 100, 100, Vec2(0, 0), 0));
    REQUIRE(AddPlaneQuad(two, 300, 0, 400, 100, Vec2(0, 0), 1));
    REQUIRE(BuildOverlaps(two));
    LightmapUvLayoutResult result(allocator);
    LightmapUvLayoutFailure failure;
    auto tooMany = Layout(two, 3, result, &failure);
    REQUIRE(!tooMany);
    CHECK(tooMany.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.reason == LightmapUvLayoutFailureReason::TooManyCharts);
    CHECK(failure.chartCount == 2);
    CHECK(failure.resolution == 1);

    LayoutMesh flat(allocator);
    const Vec3 points[4] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(100, 100, 0), Vec3(0, 100, 0)};
    const Vec2 zero[4] = {};
    REQUIRE(AddQuad(flat, points, zero, Vec3(0, 0, 1), 0));
    REQUIRE(BuildOverlaps(flat));
    auto noArea = Layout(flat, Resolution, result, &failure);
    REQUIRE(!noArea);
    CHECK(noArea.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.reason == LightmapUvLayoutFailureReason::InvalidArea);
    CHECK(failure.chartCount == 1);

    // 해상도 범위(3–2048)와 겹침 테이블.
    CHECK(Layout(two, 2, result).Error() == ErrorCode::InvalidArgument);
    CHECK(Layout(two, 2049, result).Error() == ErrorCode::InvalidArgument);
    LightmapUvLayoutInput missing;
    missing.positions = two.positions.View();
    missing.normals = two.normals.View();
    missing.texCoords = two.uvs.View();
    missing.minLightmapResolution = Resolution;
    CHECK(LayoutLightmapUvs(missing, result, nullptr).Error() == ErrorCode::InvalidArgument);
}

// 병렬 시도(문턱을 낮춤, R ≥ 1000)는 차례로 한 결과와 bit가 같다. scheduler가 있어도 문턱 아래면
// 차례로 한다.
TEST(LightmapUvLayout_ParallelMatchesSerial) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    constexpr uint32 Quads = 12;
    for (uint32 quad = 0; quad < Quads; ++quad) {
        const float x = 300.0f * static_cast<float>(quad);
        const float size = 40.0f + 15.0f * static_cast<float>(quad % 5);
        REQUIRE(AddPlaneQuad(mesh, x, 0, x + size, size * 0.5f + 20.0f, Vec2(0, 0), quad));
    }

    REQUIRE(BuildOverlaps(mesh));
    LightmapUvLayoutResult serial(allocator);
    REQUIRE(Layout(mesh, ParallelResolution, serial));
    CHECK(serial.chartCount == Quads);
    CHECK(CountGroupOverlaps(mesh, serial) == 0);
    const uint32 workerCounts[] = {1, 4};
    for (uint32 workers : workerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        LightmapUvLayoutResult parallel(allocator);
        REQUIRE(Layout(mesh, ParallelResolution, parallel, nullptr, &scheduler, 1));
        CHECK(SameBits(serial, parallel));
        LightmapUvLayoutResult belowThreshold(allocator);
        REQUIRE(Layout(mesh, ParallelResolution, belowThreshold, nullptr, &scheduler));
        CHECK(SameBits(serial, belowThreshold));
        REQUIRE(scheduler.Shutdown());
    }
}

// 같은 정사각형 둘: 첫 시도(넓이 비 0.5)는 한 변이 R/2 + 여백이라 둘이 들어가지 않고 다음 시도에서
// 성공한다. 병렬에서 첫 성공이 0번이 아니어도 차례로 한 결과와 bit가 같다.
TEST(LightmapUvLayout_ParallelLaterCandidateWins) {
    SystemAllocator allocator;
    LayoutMesh mesh(allocator);
    REQUIRE(AddPlaneQuad(mesh, 0, 0, 100, 100, Vec2(0, 0), 0));
    REQUIRE(AddPlaneQuad(mesh, 300, 0, 400, 100, Vec2(0, 0), 1));
    REQUIRE(BuildOverlaps(mesh));
    LightmapUvLayoutResult serial(allocator);
    REQUIRE(Layout(mesh, ParallelResolution, serial));
    CHECK(serial.chartCount == 2);
    CHECK(CountGroupOverlaps(mesh, serial) == 0);
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(scheduler.Start(config));
    LightmapUvLayoutResult parallel(allocator);
    REQUIRE(Layout(mesh, ParallelResolution, parallel, nullptr, &scheduler, 1));
    CHECK(SameBits(serial, parallel));
    REQUIRE(scheduler.Shutdown());
}

} // namespace lightmap_uv_layout_tests_file
