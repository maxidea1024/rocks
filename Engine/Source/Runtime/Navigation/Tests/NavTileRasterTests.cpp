// tile 입력을 Recast heightfield에 넣는 규칙의 시험이다(Docs/Design/Navigation 11.6절): 조각이 tile
// 밖 칸을 내지 않음, 겹친 span의 area(Rocks.patch). Recast를 직접 쓰므로 Modular 실행기는 이 파일을
// 뺀다(FoundationTests.Build.cs GlobalStateDirectSources).
#include "../Private/NavTileRaster.h"
#include "NavHeightfieldTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavGeometry.h>
#include <TestSupport/Test.h>

#include <Recast.h>

namespace rocks::test::nav_tile_raster_tests_file {

namespace {

// span 하나의 높이 범위와 area다.
struct TestSpan {
    unsigned short low = 0;
    unsigned short high = 0;
    unsigned char area = RC_NULL_AREA;
};

constexpr int MergeClimb = 4;

// 한 칸짜리 heightfield에 first, second를 차례로 넣고 남은 span을 읽는다. span이 하나가 아니면
// area가 255다.
TestSpan MergeSpans(const TestSpan& first, const TestSpan& second) noexcept {
    constexpr unsigned char NotMerged = 255;
    TestSpan merged;
    merged.area = NotMerged;
    rcContext context(false);
    rcHeightfield* field = rcAllocHeightfield();
    const float low[] = {0.0f, 0.0f, 0.0f};
    const float high[] = {1.0f, 100.0f, 1.0f};
    if (field != nullptr && rcCreateHeightfield(&context, *field, 1, 1, low, high, 1.0f, 1.0f) &&
        rcAddSpan(&context, *field, 0, 0, first.low, first.high, first.area, MergeClimb) &&
        rcAddSpan(&context, *field, 0, 0, second.low, second.high, second.area, MergeClimb)) {
        const rcSpan* span = field->spans[0];
        if (span != nullptr && span->next == nullptr) {
            merged.low = static_cast<unsigned short>(span->smin);
            merged.high = static_cast<unsigned short>(span->smax);
            merged.area = static_cast<unsigned char>(span->area);
        }
    }

    rcFreeHeightField(field);
    return merged;
}

} // namespace

TEST(NavTileRaster_SliceKeepsTileCells) {
    // 월드 [0, 988]² tile 하나의 조각이다. 원소 공간 범위는 [3181, 4207] cm이고 앞뒤 한 칸 여유를
    // 더해 칸 [30, 44)²이다. 그 안 구멍 칸 [30, 36)²은 뺀다.
    constexpr float TileWidth = 988.0f;
    constexpr usize SliceCells = 14;
    constexpr usize HoleCells = 6;
    NavGeometry geometry;
    // 지형 가운데를 원점에 둔다.
    const double half = -nav_heightfield::FieldLength * 0.5;
    REQUIRE(geometry.AddHeightfield(
        nav_heightfield::MakeHills(),
        Transform(Quatd::Identity(), Vec3d(half, half, 0.0), Vec3d::One()), Transform::Identity()));
    rcConfig config{};
    config.cs = 19.0f;
    config.ch = 10.0f;
    config.bmin[0] = config.bmin[2] = -TileWidth;
    config.bmin[1] = -800.0f;
    config.bmax[1] = 1200.0f;
    SystemAllocator allocator;
    Array<float> vertices(allocator);
    Array<int> triangles(allocator);
    REQUIRE(navigation::SliceHeightfield(geometry.heightfields[0], Vec3d::Zero(), config, vertices,
                                         triangles) == ErrorCode::None);
    CHECK(vertices.Size() == (SliceCells + 1) * (SliceCells + 1) * 3);
    CHECK(triangles.Size() == (SliceCells * SliceCells - HoleCells * HoleCells) * 6);
    for (const int vertex : triangles) {
        CHECK(vertex >= 0 && static_cast<usize>(vertex) < vertices.Size() / 3);
    }

    // 지형에서 먼 tile은 아무것도 내지 않는다.
    config.bmin[0] = 20000.0f;
    config.bmax[0] = 20000.0f + TileWidth;
    REQUIRE(navigation::SliceHeightfield(geometry.heightfields[0], Vec3d::Zero(), config, vertices,
                                         triangles) == ErrorCode::None);
    CHECK(vertices.IsEmpty() && triangles.IsEmpty());
}

TEST(NavTileRaster_HigherTopKeepsArea) {
    // 윗면의 차이가 오르기 높이보다 크면 높은 쪽의 area가 남는다(UE mergeSpanData). 넣는 차례와
    // 관계없다.
    const TestSpan steep{0, 30, RC_NULL_AREA};
    const TestSpan ground{5, 10, RC_WALKABLE_AREA};
    const TestSpan merged[] = {MergeSpans(steep, ground), MergeSpans(ground, steep)};
    for (const TestSpan& span : merged) {
        CHECK(span.low == 0 && span.high == 30);
        CHECK(span.area == RC_NULL_AREA);
    }

    // 높은 쪽이 걸을 수 있으면 걸을 수 있다.
    const TestSpan roof{8, 30, RC_WALKABLE_AREA};
    const TestSpan rock{0, 10, RC_NULL_AREA};
    CHECK(MergeSpans(roof, rock).area == RC_WALKABLE_AREA);
    CHECK(MergeSpans(rock, roof).area == RC_WALKABLE_AREA);

    // 차이가 오르기 높이 안이면 큰 area다.
    const TestSpan close{0, 12, RC_NULL_AREA};
    CHECK(MergeSpans(close, ground).area == RC_WALKABLE_AREA);
    CHECK(MergeSpans(ground, close).area == RC_WALKABLE_AREA);
}

} // namespace rocks::test::nav_tile_raster_tests_file
