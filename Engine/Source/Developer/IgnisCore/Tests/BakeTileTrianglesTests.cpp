// tile 삼각형 목록 시험(Docs/Design/Ignis 14.10.12절): 목록으로 만든 표본점이 모든 삼각형을 훑은
// 것과 같은지 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Estimate/BakeTileTriangles.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "BakeFileTestScene.h"

namespace rocks::ignis::test::bake_tile_triangles_tests_file {

namespace {

constexpr uint32 GridResolution = 150;
constexpr uint32 GridCells = 40;

// 판 하나의 메시를 칸이 많은 격자로 바꾼다. 칸마다 UV를 조금 비틀어 tile 경계에 걸치게 한다.
bool MakeGrid(BakeScene& scene, uint32 instance) noexcept {
    BakeMesh& mesh = scene.meshes[scene.instances[instance].mesh];
    mesh = BakeMesh(scene.GetAllocator());
    bool isDone = true;
    for (uint32 y = 0; y <= GridCells; ++y) {
        for (uint32 x = 0; x <= GridCells; ++x) {
            const float u = static_cast<float>(x) / GridCells;
            const float v = static_cast<float>(y) / GridCells;
            const float skew = 0.004f * static_cast<float>((x * 7 + y * 3) % 5);
            isDone = isDone && mesh.positions.TryPushBack(Vec3(u * 50.0f, v * 50.0f, 0.0f)) &&
                     mesh.normals.TryPushBack(Vec3::UnitZ()) &&
                     mesh.tangents.TryPushBack(Vec4(1.0f, 0.0f, 0.0f, 1.0f)) &&
                     mesh.uv0.TryPushBack(Vec2(u, v)) &&
                     mesh.lightmapUvs.TryPushBack(
                         Vec2(math::Min(u + skew, 1.0f), math::Min(v + skew, 1.0f)));
        }
    }

    constexpr uint32 Stride = GridCells + 1;
    for (uint32 y = 0; y < GridCells; ++y) {
        for (uint32 x = 0; x < GridCells; ++x) {
            const uint32 first = y * Stride + x;
            const uint32 indices[] = {first, first + Stride + 1, first + 1,
                                      first, first + Stride,     first + Stride + 1};
            isDone = isDone && mesh.indices.TryAppend(Span<const uint32>(indices, 6));
        }
    }

    return isDone && mesh.sections.TryPushBack(BakeMeshSection{0, GridCells * GridCells * 2});
}

bool SamePoints(const BakeTexelPoints& left, const BakeTexelPoints& right) noexcept {
    if (left.points.Size() != right.points.Size() ||
        left.firstPoint.Size() != right.firstPoint.Size() ||
        left.coverage.Size() != right.coverage.Size()) {
        return false;
    }

    for (usize index = 0; index < left.points.Size(); ++index) {
        const BakeTexelPoint& a = left.points[index];
        const BakeTexelPoint& b = right.points[index];
        if (a.triangle != b.triangle || a.weightB != b.weightB || a.weightC != b.weightC ||
            a.position != b.position) {
            return false;
        }
    }

    return platform::MemoryCompare(left.firstPoint.Data(), right.firstPoint.Data(),
                                   left.firstPoint.Size() * sizeof(uint32)) == 0 &&
           platform::MemoryCompare(left.coverage.Data(), right.coverage.Data(),
                                   left.coverage.Size()) == 0;
}

} // namespace

TEST(BakeTileTriangles_MatchFullScan) {
    SystemAllocator allocator;
    BakeFileTestScene made(1, 1, allocator);
    REQUIRE(made.IsReady());
    BakeScene& scene = made.Scene();
    REQUIRE(MakeGrid(scene, scene.allocations[0].instance));
    scene.allocations[0].resolution = GridResolution;
    auto units = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(units);
    REQUIRE(units.Value().Size() == 9);
    auto tiles = BakeTileTriangles::TryMake(scene, 0, allocator);
    REQUIRE(tiles);

    for (const BakeWorkUnit& unit : units.Value()) {
        const Span<const uint32> listed = tiles.Value().In(unit.rect);
        // tile마다 전체보다 훨씬 적어야 뜻이 있다.
        CHECK(!listed.IsEmpty());
        CHECK(listed.Size() < usize{GridCells} * GridCells);
        for (usize index = 1; index < listed.Size(); ++index) {
            CHECK(listed[index - 1] < listed[index]);
        }

        auto full = MakeBakeUnitData(scene, unit, allocator);
        auto fast = MakeBakeUnitData(scene, unit, tiles.Value(), allocator);
        REQUIRE(full);
        REQUIRE(fast);
        CHECK(SamePoints(full.Value().points, fast.Value().points));
    }
}

TEST(BakeTileTriangles_RejectsWrongInput) {
    SystemAllocator allocator;
    BakeFileTestScene made(2, 1, allocator);
    REQUIRE(made.IsReady());
    BakeScene& scene = made.Scene();
    CHECK(BakeTileTriangles::TryMake(scene, 2, allocator).Error() == ErrorCode::InvalidArgument);

    // 다른 할당의 목록을 쓰면 거부한다.
    auto tiles = BakeTileTriangles::TryMake(scene, 1, allocator);
    REQUIRE(tiles);
    auto units = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(units);
    CHECK(MakeBakeUnitData(scene, units.Value()[0], tiles.Value(), allocator).Error() ==
          ErrorCode::InvalidArgument);

    scene.meshes[scene.instances[scene.allocations[1].instance].mesh].lightmapUvs.Clear();
    CHECK(BakeTileTriangles::TryMake(scene, 1, allocator).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ignis::test::bake_tile_triangles_tests_file
