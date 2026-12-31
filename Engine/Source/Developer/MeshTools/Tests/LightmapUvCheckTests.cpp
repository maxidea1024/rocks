#include "../Private/LightmapUvScan.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <TestSupport/Test.h>

// 라이트맵 UV 검사기와 해상도·LOD 규칙 시험이다(Docs/Design/Ignis 14.7.4·14.7.5절 IG2c, UE
// CheckLODLightMapUVs·GetLightMapResolution·StaticMeshLight.cpp:373–375·CanLODsShareStaticLighting).
using namespace rocks;
namespace lightmap_uv_check_tests_file {

// UV 삼각형 하나다(빌드 결과 채널 0에 정점 셋으로 넣는다).
struct UvTriangle {
    Vec2 a;
    Vec2 b;
    Vec2 c;
};

// 삼각형마다 정점 셋을 따로 둔 빌드 결과를 만든다(UV 채널 channels개 — 모든 채널이 같은 값).
bool MakeLod(StaticMeshBuildResult& lod, Span<const UvTriangle> triangles,
             uint32 channels = 1) noexcept {
    lod.texCoordChannels = channels;
    for (const UvTriangle& triangle : triangles) {
        const Vec2 uvs[3] = {triangle.a, triangle.b, triangle.c};
        for (const Vec2& uv : uvs) {
            if (!lod.indices.TryPushBack(static_cast<uint32>(lod.positions.Size())) ||
                !lod.positions.TryPushBack(Vec3(uv.x, uv.y, 0.0f))) {
                return false;
            }
        }
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (const UvTriangle& triangle : triangles) {
            if (!lod.texCoords.TryPushBack(triangle.a) || !lod.texCoords.TryPushBack(triangle.b) ||
                !lod.texCoords.TryPushBack(triangle.c)) {
                return false;
            }
        }
    }

    return true;
}

// 시험 준비나 검사가 실패했을 때의 상태다(어느 상태와도 겹치지 않아 모든 시험이 실패한다).
constexpr auto CheckFailed = static_cast<LightmapUvCheckStatus>(NumericLimits<uint8>::Max());

LightmapUvCheck Check(Span<const UvTriangle> triangles, uint32 channel = 0,
                      uint32 channels = 1) noexcept {
    SystemAllocator allocator;
    StaticMeshBuildResult lod(allocator);
    LightmapUvCheck failed;
    failed.status = CheckFailed;
    if (!MakeLod(lod, triangles, channels)) {
        return failed;
    }

    auto checked = CheckLightmapUvs(lod, channel);
    return checked ? checked.Value() : failed;
}

// 단위 정사각형을 대각선으로 나눈 두 삼각형이다(맞닿은 이웃 — 겹침이 아니다).
constexpr UvTriangle SquareLower{Vec2(0, 0), Vec2(1, 0), Vec2(1, 1)};
constexpr UvTriangle SquareUpper{Vec2(0, 0), Vec2(1, 1), Vec2(0, 1)};

// 정상: 맞닿은 이웃은 겹침이 아니고 [0, 1] 안이다.
TEST(LightmapUvCheck_Ok) {
    const UvTriangle square[] = {SquareLower, SquareUpper};
    const LightmapUvCheck checked = Check(square);
    CHECK(checked.status == LightmapUvCheckStatus::Ok);
    CHECK(checked.overlapCount == 0 && checked.outOfBoundsCount == 0);
    CHECK(checked.triangleCount == 2);
}

// 겹친 두 삼각형은 겹침 수 2(쌍마다 2 — UE와 같다). 셋이 겹치면 첫 삼각형이 표시된 뒤에도 남은
// 삼각형과 견주므로 4다(UE CheckLODLightMapUVs는 바깥 삼각형만 표시 여부로 건너뛴다).
TEST(LightmapUvCheck_Overlap) {
    const UvTriangle twice[] = {SquareLower, SquareLower};
    LightmapUvCheck checked = Check(twice);
    CHECK(checked.status == LightmapUvCheckStatus::Bad);
    CHECK(checked.overlapCount == 2 && checked.outOfBoundsCount == 0);

    const UvTriangle thrice[] = {SquareLower, SquareLower, SquareLower};
    checked = Check(thrice);
    CHECK(checked.status == LightmapUvCheckStatus::Bad && checked.overlapCount == 4);

    // 한쪽 무게중심만 다른 쪽 안이어도 겹침이다(큰 삼각형 안의 작은 삼각형).
    const UvTriangle nested[] = {SquareLower,
                                 {Vec2(0.6f, 0.2f), Vec2(0.7f, 0.2f), Vec2(0.7f, 0.3f)}};
    checked = Check(nested);
    CHECK(checked.status == LightmapUvCheckStatus::Bad && checked.overlapCount == 2);
}

// 한 변 cells칸인 격자를 [origin, origin + size] 정사각형에 놓는다(칸마다 삼각형 둘). mirrored면
// 가로로 뒤집는다.
bool AddGrid(Array<UvTriangle>& out, uint32 cells, float origin, float size,
             bool mirrored) noexcept {
    const auto at = [=](uint32 column, uint32 row) noexcept {
        const float u = static_cast<float>(column) / static_cast<float>(cells);
        const float v = static_cast<float>(row) / static_cast<float>(cells);
        return Vec2(origin + size * (mirrored ? 1.0f - u : u), origin + size * v);
    };

    for (uint32 row = 0; row < cells; ++row) {
        for (uint32 column = 0; column < cells; ++column) {
            const Vec2 corner = at(column + 1, row + 1);
            if (!out.TryPushBack({at(column, row), at(column + 1, row), corner}) ||
                !out.TryPushBack({at(column, row), corner, at(column, row + 1)})) {
                return false;
            }
        }
    }

    return true;
}

// 작은 삼각형: 촘촘한 격자 하나는 겹침이 아니고, 같은 자리에 뒤집어 놓은 뒷면을 더하면 모든
// 삼각형이 겹침이다. 짝 판정의 곱은 1/40⁴ 크기라 이 겹침을 하나도 잡지 못한다. 앞뒷면이 한 chart가
// 된 얇은 천에서 나온 결함이다.
TEST(LightmapUvCheck_SmallTrianglesOverlap) {
    constexpr uint32 Cells = 40;
    SystemAllocator allocator;
    Array<UvTriangle> sheet(allocator);
    REQUIRE(AddGrid(sheet, Cells, 0.01f, 0.98f, false));
    LightmapUvCheck checked = Check(sheet.View());
    CHECK(checked.status == LightmapUvCheckStatus::Ok && checked.overlapCount == 0);

    REQUIRE(AddGrid(sheet, Cells, 0.01f, 0.98f, true));
    checked = Check(sheet.View());
    CHECK(checked.status == LightmapUvCheckStatus::Bad && checked.outOfBoundsCount == 0);
    CHECK(checked.overlapCount == checked.triangleCount);
}

// texel 판정의 문턱: 겹친 몫이 덮은 횟수의 1%보다 작으면 알리지 않고, 크면 겹친 자리의 삼각형만
// 센다.
TEST(LightmapUvCheck_TexelOverlapThreshold) {
    constexpr uint32 Cells = 40;
    SystemAllocator allocator;
    Array<UvTriangle> sheet(allocator);
    REQUIRE(AddGrid(sheet, Cells, 0.0f, 1.0f, false));
    REQUIRE(AddGrid(sheet, 2, 0.5f, 0.05f, true));
    LightmapUvCheck checked = Check(sheet.View());
    CHECK(checked.status == LightmapUvCheckStatus::Ok && checked.overlapCount == 0);

    REQUIRE(AddGrid(sheet, 6, 0.0f, 0.15f, true));
    checked = Check(sheet.View());
    CHECK(checked.status == LightmapUvCheckStatus::Bad);
    // 앞의 작은 조각(칸 2 × 2)과 새 조각(칸 6 × 6)이 각각 두 겹이다.
    CHECK(checked.overlapCount == 2 * 2 * (2 * 2 + 6 * 6));
}

// 범위 밖: 성분 하나라도 [−0.001, 1.001] 밖인 삼각형 수다. 경계 안쪽 값은 범위 안이다.
TEST(LightmapUvCheck_OutOfBounds) {
    const UvTriangle outside[] = {{Vec2(0, 0), Vec2(1.0015f, 0), Vec2(0, 0.5f)},
                                  {Vec2(-0.0015f, 0.6f), Vec2(0.1f, 0.6f), Vec2(0, 0.9f)}};
    LightmapUvCheck checked = Check(outside);
    CHECK(checked.status == LightmapUvCheckStatus::Bad);
    CHECK(checked.outOfBoundsCount == 2 && checked.overlapCount == 0);

    const UvTriangle margin[] = {{Vec2(-0.0005f, 0), Vec2(1.0005f, 0), Vec2(0, 1.0005f)}};
    checked = Check(margin);
    CHECK(checked.status == LightmapUvCheckStatus::Ok && checked.outOfBoundsCount == 0);
}

// 빈 채널: 모든 삼각형의 넓이가 0이면 NoArea다. 하나라도 넓이가 있으면 아니고, 범위 밖이면 Bad가
// 먼저다.
TEST(LightmapUvCheck_NoArea) {
    const UvTriangle point{Vec2(0, 0), Vec2(0, 0), Vec2(0, 0)};
    const UvTriangle line{Vec2(0.1f, 0.5f), Vec2(0.2f, 0.5f), Vec2(0.9f, 0.5f)};
    const UvTriangle empty[] = {point, line, point};
    LightmapUvCheck checked = Check(empty);
    CHECK(checked.status == LightmapUvCheckStatus::NoArea);
    CHECK(checked.overlapCount == 0 && checked.outOfBoundsCount == 0 && checked.triangleCount == 3);

    const UvTriangle oneFace[] = {point, SquareLower};
    CHECK(Check(oneFace).status == LightmapUvCheckStatus::Ok);

    const UvTriangle outside[] = {{Vec2(3, 3), Vec2(3, 3), Vec2(3, 3)}};
    CHECK(Check(outside).status == LightmapUvCheckStatus::Bad);
}

// 채널 없음은 Missing, 삼각형 0은 NoTriangles(삼각형 0을 먼저 본다 — UE 순서).
TEST(LightmapUvCheck_MissingAndNoTriangles) {
    const UvTriangle square[] = {SquareLower, SquareUpper};
    LightmapUvCheck checked = Check(square, 1);
    CHECK(checked.status == LightmapUvCheckStatus::Missing);
    CHECK(checked.overlapCount == 0 && checked.outOfBoundsCount == 0 && checked.triangleCount == 2);

    // 채널이 둘이면 채널 1을 검사한다.
    checked = Check(square, 1, 2);
    CHECK(checked.status == LightmapUvCheckStatus::Ok);

    checked = Check({}, 3);
    CHECK(checked.status == LightmapUvCheckStatus::NoTriangles && checked.triangleCount == 0);
}

// ε 경계: 큰 삼각형 (0, 0)·(1, 0)·(0, 1) 안의 점 P는 세 변의 외적 곱이 px·py·1 − px − py라, 작은
// 삼각형의 무게중심 x가 0.0015면(곱 ≥ 0.001) 겹침이고 0.0005면(곱 < 0.001) 겹침이 아니다.
TEST(LightmapUvCheck_EpsilonBoundary) {
    const UvTriangle big{Vec2(0, 0), Vec2(1, 0), Vec2(0, 1)};
    constexpr float Half = 0.0001f;
    const auto sliver = [](float x) noexcept {
        return UvTriangle{Vec2(x - Half, 0.5f), Vec2(x + Half, 0.5f), Vec2(x, 0.5f + Half)};
    };

    const UvTriangle inside[] = {big, sliver(0.0015f)};
    LightmapUvCheck checked = Check(inside);
    CHECK(checked.status == LightmapUvCheckStatus::Bad && checked.overlapCount == 2);

    const UvTriangle outside[] = {big, sliver(0.0005f)};
    checked = Check(outside);
    CHECK(checked.status == LightmapUvCheckStatus::Ok && checked.overlapCount == 0);
}

// 컴포넌트 해상도: override가 켜지면 그 값(0도 그대로 — 범위 판정은 호출자), 아니면 메시 값.
// LOD 해상도: LOD 0은 그대로, 그 밖은 2^lod로 정수 나눗셈하고 32 바닥.
TEST(StaticMeshLightmapRules_Resolution) {
    CHECK(StaticMeshLightmapResolution(64, false, 128) == 64);
    CHECK(StaticMeshLightmapResolution(64, true, 128) == 128);
    CHECK(StaticMeshLightmapResolution(64, true, 0) == 0);

    CHECK(StaticMeshLodLightmapResolution(64, 0) == 64);
    CHECK(StaticMeshLodLightmapResolution(4, 0) == 4);
    CHECK(StaticMeshLodLightmapResolution(1024, 1) == 512);
    CHECK(StaticMeshLodLightmapResolution(256, 2) == 64);
    CHECK(StaticMeshLodLightmapResolution(66, 1) == 33);
    CHECK(StaticMeshLodLightmapResolution(65, 1) == StaticMeshLodLightmapResolutionFloor);
    CHECK(StaticMeshLodLightmapResolution(100, 3) == StaticMeshLodLightmapResolutionFloor);
    CHECK(StaticMeshLodLightmapResolution(4, 1) == StaticMeshLodLightmapResolutionFloor);
    CHECK(StaticMeshLodLightmapResolution(4096, StaticMeshMaxLods - 1) == 32);
}

// LOD 공유: LOD 하나·LOD 1 이상이 모두 원본·baked 없음(축소 LOD)이면 공유, 원본 있는 LOD나 baked
// LOD가 하나라도 있으면 따로 굽는다.
TEST(StaticMeshLightmapRules_LodsShareStaticLighting) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    CHECK(StaticMeshLodsShareStaticLighting(mesh));
    const auto add = [&mesh, &allocator](bool source, bool baked) noexcept {
        StaticMeshSourceLod lod(allocator);
        lod.hasSource = source;
        lod.hasBakedSource = baked;
        return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
    };

    REQUIRE(add(true, false));
    CHECK(StaticMeshLodsShareStaticLighting(mesh));
    REQUIRE(add(false, false));
    mesh.sourceLods[1].reduction.percentTriangles = 0.5f;
    CHECK(StaticMeshLodsShareStaticLighting(mesh));

    // 축소 설정이 켜져 있어도 원본이 있으면 따로 굽는다.
    mesh.sourceLods[1].hasSource = true;
    CHECK(!StaticMeshLodsShareStaticLighting(mesh));
    // baked 원본이 있으면 따로 굽는다. 원본 없는 LOD는 늘 생성 LOD라 쿠킹이 baked를 쓴다
    // (IsStaticMeshLodGenerated — 축소 설정과 상관없다).
    mesh.sourceLods[1].hasSource = false;
    mesh.sourceLods[1].hasBakedSource = true;
    CHECK(!StaticMeshLodsShareStaticLighting(mesh));
    mesh.sourceLods[1].reduction.percentTriangles = 1.0f;
    CHECK(!StaticMeshLodsShareStaticLighting(mesh));

    // 마지막 LOD 하나만 원본이 있어도 따로 굽는다.
    mesh.sourceLods[1].hasBakedSource = false;
    REQUIRE(add(true, false));
    CHECK(!StaticMeshLodsShareStaticLighting(mesh));
}

// 거르기 없는 옛 식이다: 모든 짝을 견주고, 삼각형마다 둘레 상자의 texel을 모두 본다.
uint32 PlainOverlapCount(Span<const UvTriangle> triangles) noexcept {
    using lightmap_uv::EdgeCross;
    using lightmap_uv::UvPoint;
    constexpr uint32 Side = 512;
    SystemAllocator allocator;
    Array<uint8> marked(allocator);
    Array<uint32> owners(allocator);
    if (!marked.TryResize(triangles.Size()) || !owners.TryResize(usize{Side} * Side)) {
        return NumericLimits<uint32>::Max();
    }

    const auto uvsOf = [&triangles](usize index) noexcept {
        const UvTriangle& tri = triangles[index];
        return lightmap_uv::UvTriangle{
            {{tri.a.x, tri.a.y}, {tri.b.x, tri.b.y}, {tri.c.x, tri.c.y}}};
    };
    const auto holds = [](const lightmap_uv::UvTriangle& tri, const UvPoint& p) noexcept {
        for (uint32 k = 0; k < 3; ++k) {
            const UvPoint& a = tri.uv[k];
            const UvPoint& b = tri.uv[(k + 1) % 3];
            if (!(EdgeCross(a, b, p) * EdgeCross(a, b, tri.uv[(k + 2) % 3]) >=
                  static_cast<double>(0.001f))) {
                return false;
            }
        }

        return true;
    };
    uint32 count = 0;
    for (usize current = 0; current < triangles.Size(); ++current) {
        if (marked[current] != 0) {
            continue;
        }

        for (usize other = current + 1; other < triangles.Size(); ++other) {
            if (marked[other] == 0 && (holds(uvsOf(other), Centroid(uvsOf(current))) ||
                                       holds(uvsOf(current), Centroid(uvsOf(other))))) {
                count += 2;
                marked[current] = 1;
                marked[other] = 1;
            }
        }
    }

    uint64 covered = 0;
    uint64 overlapped = 0;
    for (usize index = 0; index < triangles.Size(); ++index) {
        const lightmap_uv::UvTriangle tri = uvsOf(index);
        const double sign = TwiceArea(tri) < 0.0 ? -1.0 : 1.0;
        for (uint32 cell = 0; cell < Side * Side; ++cell) {
            const UvPoint center{(cell % Side + 0.5) / Side, (cell / Side + 0.5) / Side};
            if (EdgeCross(tri.uv[0], tri.uv[1], center) * sign <= 0.0 ||
                EdgeCross(tri.uv[1], tri.uv[2], center) * sign <= 0.0 ||
                EdgeCross(tri.uv[2], tri.uv[0], center) * sign <= 0.0) {
                continue;
            }

            ++covered;
            if (owners[cell] == 0) {
                owners[cell] = static_cast<uint32>(index) + 1;
            } else {
                ++overlapped;
                marked[index] |= 2;
                marked[owners[cell] - 1] |= 2;
            }
        }
    }

    if (static_cast<double>(overlapped) > static_cast<double>(covered) * 0.01) {
        for (const uint8 mark : marked) {
            count += mark == 2 ? 1 : 0;
        }
    }

    return count;
}

// 거르기와 줄 구간: 크기와 모양이 섞인 무작위 삼각형들에서 겹침 수가 거르지 않은 식과 같다.
TEST(LightmapUvCheck_FiltersKeepTheCount) {
    constexpr uint32 Sets = 6;
    constexpr uint32 PerSet = 12;
    uint32 state = 12345;
    const auto next = [&state]() noexcept {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 16777216.0f;
    };
    uint32 clean = 0;
    uint32 dirty = 0;
    for (uint32 set = 0; set < Sets; ++set) {
        // 뒤의 묶음일수록 작아 짝 판정이 놓치고 texel 판정만 잡는 것이 늘어난다.
        const float size = 0.9f / static_cast<float>(1 + 2 * set);
        UvTriangle triangles[PerSet];
        for (UvTriangle& tri : triangles) {
            const Vec2 origin(next() * (1.0f - size), next() * (1.0f - size));
            const auto corner = [&]() noexcept {
                return Vec2(origin.x + next() * size, origin.y + next() * size);
            };
            tri = UvTriangle{corner(), corner(), corner()};
        }

        const LightmapUvCheck checked = Check(triangles);
        CHECK(checked.overlapCount == PlainOverlapCount(triangles));
        ++(checked.overlapCount == 0 ? clean : dirty);
    }

    CHECK(dirty > 0 && clean + dirty == Sets);
}

// 줄 구간: 비스듬하고 가는 삼각형은 둘레 상자(약 26만 칸)가 아니라 줄 수에 비례해 본다.
TEST(LightmapUvScan_ThinTrianglesVisitFewTexels) {
    constexpr uint32 Side = 512;
    const lightmap_uv::UvTriangle needle{{{1.0, 1.0}, {511.0, 509.0}, {511.0, 511.0}}};
    uint64 visited = 0;
    uint64 covered = 0;
    lightmap_uv::VisitCoveredTexels<lightmap_uv::EdgeCenters::Outside>(
        needle, Side, visited, [&covered](uint32, uint32) noexcept { ++covered; });
    CHECK(covered > 0 && visited >= covered);
    CHECK(visited < uint64{8} * Side);

    visited = 0;
    uint64 read = 0;
    lightmap_uv::VisitReadTexels(needle, Side, 1.0, visited,
                                 [&read](uint32, uint32) noexcept { ++read; });
    CHECK(read > covered && visited >= read);
    CHECK(visited < uint64{12} * Side);
}

} // namespace lightmap_uv_check_tests_file
