#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/Common/MeshCluster.h>
#include <MeshTools/StaticMeshClusters.h>
#include <TestSupport/Test.h>

// 정적 메시 삼각형 묶음 순서 시험이다(Docs/Design/Renderer 36.7.2절 VC8b): section 안에서 삼각형을
// 바꾸어 놓기만 함(정점 순서·개수 그대로), 같은 입력이면 같은 순서, 묶음이 좁은 공간에 모임, 묶음
// 하나 이하인 section은 그대로, 중심이 모두 같아도 끝남.
using namespace rocks;

namespace static_mesh_clusters_tests_file {

// 격자 한 변의 칸 수(section 하나 = 칸 GridSide² × 삼각형 둘)와 칸 크기(cm)다.
constexpr uint32 GridSide = 48;
constexpr float CellSize = 10.0f;

// GridSide² 칸을 흩은 순서로 넣은 section과 삼각형 셋인 section이다.
void FillGrid(StaticMeshBuildResult& built) noexcept {
    constexpr uint32 cells = GridSide * GridSide;
    // 칸 수와 서로소인 걸음이라 모든 칸을 한 번씩 지난다.
    constexpr uint32 stride = 1001;
    for (uint32 order = 0; order < cells; ++order) {
        const uint32 cell = order * stride % cells;
        const float x = static_cast<float>(cell % GridSide) * CellSize;
        const float y = static_cast<float>(cell / GridSide) * CellSize;
        const uint32 first = static_cast<uint32>(built.positions.Size());
        CHECK(built.positions.TryPushBack(Vec3(x, y, 0.0f)));
        CHECK(built.positions.TryPushBack(Vec3(x + CellSize, y, 0.0f)));
        CHECK(built.positions.TryPushBack(Vec3(x + CellSize, y + CellSize, 0.0f)));
        CHECK(built.positions.TryPushBack(Vec3(x, y + CellSize, 0.0f)));
        for (const uint32 corner : {0u, 1u, 2u, 0u, 2u, 3u}) {
            CHECK(built.indices.TryPushBack(first + corner));
        }
    }

    MeshBuildSection grid;
    grid.triangleCount = cells * 2;
    CHECK(built.sections.TryPushBack(grid));
    MeshBuildSection small;
    small.firstIndex = static_cast<uint32>(built.indices.Size());
    small.triangleCount = 3;
    for (const uint32 index : {8u, 9u, 10u, 0u, 1u, 2u, 4u, 5u, 6u}) {
        CHECK(built.indices.TryPushBack(index));
    }

    CHECK(built.sections.TryPushBack(small));
}

TEST(StaticMeshClusters_OrdersTrianglesInSpace) {
    SystemAllocator allocator;
    StaticMeshBuildResult source(allocator);
    StaticMeshBuildResult ordered(allocator);
    StaticMeshBuildResult again(allocator);
    FillGrid(source);
    FillGrid(ordered);
    FillGrid(again);
    REQUIRE(OrderStaticMeshClusters(ordered, allocator));
    REQUIRE(OrderStaticMeshClusters(again, allocator));
    REQUIRE(ordered.indices.Size() == source.indices.Size());

    // 결정적이고, 작은 section은 그대로다.
    bool same = true;
    bool smallKept = true;
    const usize smallFirst = source.sections[1].firstIndex;
    for (usize index = 0; index < ordered.indices.Size(); ++index) {
        same = same && ordered.indices[index] == again.indices[index];
        smallKept =
            smallKept && (index < smallFirst || ordered.indices[index] == source.indices[index]);
    }

    CHECK(same && smallKept);

    // 삼각형마다 첫 index가 다르지 않으므로(칸마다 정점 넷) 원본 삼각형 자리를 되찾아 한 번씩
    // 나오는지 본다.
    Array<uint8> seen(allocator);
    REQUIRE(seen.TryResize(source.sections[0].triangleCount));
    bool permutation = true;
    for (uint32 triangle = 0; triangle < source.sections[0].triangleCount; ++triangle) {
        const uint32* corner = ordered.indices.Data() + usize{triangle} * 3;
        const uint32 from = corner[0] / 4 * 2 + (corner[1] % 4 == 1 ? 0u : 1u);
        const uint32* original = source.indices.Data() + usize{from} * 3;
        permutation = permutation && from < seen.Size() && seen[from] == 0 &&
                      corner[0] == original[0] && corner[1] == original[1] &&
                      corner[2] == original[2];
        if (from < seen.Size()) {
            seen[from] = 1;
        }
    }

    CHECK(permutation);

    // 묶음(칸 64개)의 가장 긴 변은 격자 전체(480 cm)보다 훨씬 짧다.
    float longest = 0.0f;
    const uint32 clusters = MeshClusterCount(source.sections[0].triangleCount);
    for (uint32 cluster = 0; cluster < clusters; ++cluster) {
        Vec3 low = ordered.positions[ordered.indices[usize{cluster} * MeshClusterTriangles * 3]];
        Vec3 high = low;
        const uint32 end =
            math::Min((cluster + 1) * MeshClusterTriangles, source.sections[0].triangleCount);
        for (usize index = usize{cluster} * MeshClusterTriangles * 3; index < usize{end} * 3;
             ++index) {
            low = ComponentMin(low, ordered.positions[ordered.indices[index]]);
            high = ComponentMax(high, ordered.positions[ordered.indices[index]]);
        }

        longest = math::Max(longest, math::Max(high.x - low.x, high.y - low.y));
    }

    CHECK(longest <= 24.0f * CellSize);
}

// 모든 삼각형의 중심이 같으면 원래 순서로 끝난다(나누기가 순번으로 갈린다).
TEST(StaticMeshClusters_SameCentersKeepOrder) {
    SystemAllocator allocator;
    StaticMeshBuildResult built(allocator);
    constexpr uint32 triangles = 1000;
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        for (const Vec3& corner :
             {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)}) {
            CHECK(built.indices.TryPushBack(static_cast<uint32>(built.positions.Size())));
            CHECK(built.positions.TryPushBack(corner));
        }
    }

    MeshBuildSection section;
    section.triangleCount = triangles;
    REQUIRE(built.sections.TryPushBack(section));
    REQUIRE(OrderStaticMeshClusters(built, allocator));
    bool kept = true;
    for (uint32 index = 0; index < triangles * 3; ++index) {
        kept = kept && built.indices[index] == index;
    }

    CHECK(kept);
}

} // namespace static_mesh_clusters_tests_file
