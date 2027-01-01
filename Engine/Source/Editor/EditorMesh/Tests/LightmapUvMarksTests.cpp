#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/LightmapUvMarks.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/LightmapUvTexels.h>
#include <TestSupport/Test.h>

// 잘못된 라이트맵 texel을 UV 상자에 칠할 네모로 바꾸는 시험이다(Docs/Design/Ignis 14.19.7절):
// 가장자리, 가로로 합치기, 촘촘한 격자의 묶음.
namespace lightmap_uv_marks_tests_file {

using namespace rocks;
using editor::CollectLightmapUvMarks;
using editor::LightmapUvMark;

namespace {

struct MarkBench {
    // 한 변 resolution의 깨끗한 격자다.
    explicit MarkBench(uint32 resolution) noexcept : texels(allocator), marks(allocator) {
        texels.resolution = resolution;
        ready = texels.texels.TryResize(static_cast<usize>(resolution) * resolution).IsOk();
    }

    void Put(uint32 u, uint32 v, LightmapUvTexel kind) noexcept {
        texels.texels[static_cast<usize>(v) * texels.resolution + u] = kind;
        ++(kind == LightmapUvTexel::Overlapping ? texels.overlappingCount : texels.crowdedCount);
    }

    bool Collect() noexcept {
        return CollectLightmapUvMarks(texels, marks).IsOk();
    }

    SystemAllocator allocator;
    LightmapUvTexels texels;
    Array<LightmapUvMark> marks;
    bool ready = false;
};

} // namespace

// 가로로 이어진 texel은 종류가 달라도 네모 하나이고, 줄이 다르면 따로다. 앞 내용은 버린다.
TEST(LightmapUvMarks_MergesRows) {
    MarkBench bench(10);
    REQUIRE(bench.ready && bench.marks.TryPushBack({}));
    bench.Put(1, 1, LightmapUvTexel::Overlapping);
    bench.Put(2, 1, LightmapUvTexel::Crowded);
    bench.Put(4, 1, LightmapUvTexel::Crowded);
    bench.Put(8, 8, LightmapUvTexel::Overlapping);
    REQUIRE(bench.Collect() && bench.marks.Size() == 3u);
    // 안쪽의 한 변은 8이다.
    CHECK((bench.marks[0] == LightmapUvMark{{0.0f, 0.0f}, {0.25f, 0.125f}}));
    CHECK((bench.marks[1] == LightmapUvMark{{0.375f, 0.0f}, {0.5f, 0.125f}}));
    CHECK((bench.marks[2] == LightmapUvMark{{0.875f, 0.875f}, {1.0f, 1.0f}}));
}

// 가장자리 한 texel은 UV 0–1 밖이라 칠하지 않는다. 해상도 1·2는 모두 안쪽이다.
TEST(LightmapUvMarks_SkipsBorder) {
    MarkBench bordered(4);
    REQUIRE(bordered.ready);
    for (uint32 at = 0; at < 4; ++at) {
        bordered.Put(at, 0, LightmapUvTexel::Crowded);
        bordered.Put(3, at, LightmapUvTexel::Crowded);
    }

    CHECK(bordered.Collect() && bordered.marks.IsEmpty());

    MarkBench whole(2);
    REQUIRE(whole.ready);
    whole.Put(1, 0, LightmapUvTexel::Overlapping);
    REQUIRE(whole.Collect() && whole.marks.Size() == 1u);
    CHECK((whole.marks[0] == LightmapUvMark{{0.5f, 0.0f}, {1.0f, 0.5f}}));

    MarkBench clean(4);
    CHECK(clean.ready && clean.Collect() && clean.marks.IsEmpty());
}

// 안쪽이 512를 넘으면 묶는다. 묶음에 하나라도 있으면 칠하고, 끝의 모자란 묶음은 1에서 끝난다.
TEST(LightmapUvMarks_GroupsFineGrids) {
    // 안쪽 512는 그대로다.
    MarkBench whole(514);
    REQUIRE(whole.ready);
    whole.Put(1, 1, LightmapUvTexel::Overlapping);
    REQUIRE(whole.Collect() && whole.marks.Size() == 1u);
    CHECK(whole.marks[0].max == Vec2(1.0f / 512.0f, 1.0f / 512.0f));

    // 안쪽 513은 두 texel씩이고, 마지막 묶음에는 하나만 있다.
    MarkBench grouped(515);
    REQUIRE(grouped.ready);
    grouped.Put(2, 2, LightmapUvTexel::Overlapping);
    grouped.Put(513, 513, LightmapUvTexel::Crowded);
    REQUIRE(grouped.Collect() && grouped.marks.Size() == 2u);
    CHECK((grouped.marks[0] == LightmapUvMark{{0.0f, 0.0f}, {2.0f / 513.0f, 2.0f / 513.0f}}));
    CHECK((grouped.marks[1] == LightmapUvMark{{512.0f / 513.0f, 512.0f / 513.0f}, {1.0f, 1.0f}}));
}

} // namespace lightmap_uv_marks_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
