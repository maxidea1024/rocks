// 빈 칸의 값을 읽을 자리 시험이다(Docs/Design/Terrain 8.9.8절 — 에디터 데이터 빌드): 모든 칸
// 배치에서 정의대로 센 답과 같은지, 경계 정점, 지형 밖, 음수 칸, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/World/TerrainVertexPlace.h"
#include "../Private/World/TerrainVertexSource.h"

namespace rocks::test::vertex_source_tests_file {

namespace {

constexpr int32 SourceQuads = 3;
constexpr int32 SourceSide = SourceQuads + 1;
// 정점 범위 밖까지 본다.
constexpr int32 SourceOutside = 5;

bool SourceOwns(IntVec2 key, IntVec2 vertex) noexcept {
    return vertex.x >= key.x * SourceQuads && vertex.x <= (key.x + 1) * SourceQuads &&
           vertex.y >= key.y * SourceQuads && vertex.y <= (key.y + 1) * SourceQuads;
}

// 정의를 그대로 센 자리다. keys는 행 우선이다.
IntVec2 SourceExpected(Span<const IntVec2> keys, IntVec2 vertex) noexcept {
    IntVec2 low = keys[0];
    IntVec2 high = keys[0];
    for (const IntVec2& key : keys) {
        low = IntVec2(math::Min(low.x, key.x), math::Min(low.y, key.y));
        high = IntVec2(math::Max(high.x, key.x), math::Max(high.y, key.y));
    }

    vertex = IntVec2(math::Clamp(vertex.x, low.x * SourceQuads, (high.x + 1) * SourceQuads),
                     math::Clamp(vertex.y, low.y * SourceQuads, (high.y + 1) * SourceQuads));
    for (const IntVec2& key : keys) {
        if (SourceOwns(key, vertex)) {
            return vertex;
        }
    }

    // 정점을 가진 칸 가운데 마지막 칸이다.
    const IntVec2 cell(math::Min((vertex.x - low.x * SourceQuads) / SourceQuads + low.x, high.x),
                       math::Min((vertex.y - low.y * SourceQuads) / SourceQuads + low.y, high.y));
    IntVec2 best = keys[0];
    int64 bestDistance = -1;
    for (const IntVec2& key : keys) {
        const int64 x = key.x - cell.x;
        const int64 y = key.y - cell.y;
        const int64 distance = x * x + y * y;
        if (bestDistance < 0 || distance < bestDistance) {
            best = key;
            bestDistance = distance;
        }
    }

    return IntVec2(math::Clamp(vertex.x, best.x * SourceQuads, (best.x + 1) * SourceQuads),
                   math::Clamp(vertex.y, best.y * SourceQuads, (best.y + 1) * SourceQuads));
}

} // namespace

// 4 × 3 칸의 모든 배치를 정의대로 센 답과 견준다. 음수 칸에서 시작한다.
TEST(Terrain_VertexSourceMatchesDefinition) {
    constexpr int32 Columns = 4;
    constexpr int32 Rows = 3;
    constexpr IntVec2 First(-2, -1);
    for (uint32 layout = 1; layout < (1u << (Columns * Rows)); ++layout) {
        Array<IntVec2> keys(TerrainAllocator());
        for (int32 cell = 0; cell < Columns * Rows; ++cell) {
            if ((layout >> cell & 1u) != 0) {
                REQUIRE(
                    keys.TryPushBack(IntVec2(First.x + cell % Columns, First.y + cell / Columns)));
            }
        }

        auto made = TerrainVertexSource::Create(SourceQuads, keys.View());
        REQUIRE(made);
        const TerrainVertexSource& source = made.Value();
        const IntVec2 low = source.MinVertex();
        const IntVec2 high = source.MaxVertex();
        for (int32 y = low.y - SourceOutside; y <= high.y + SourceOutside; ++y) {
            for (int32 x = low.x - SourceOutside; x <= high.x + SourceOutside; ++x) {
                const TerrainVertexPlace place = source.Find(IntVec2(x, y));
                REQUIRE(place.component >= 0 && static_cast<usize>(place.component) < keys.Size());
                REQUIRE(place.index >= 0 && place.index < SourceSide * SourceSide);
                const IntVec2 key = keys[static_cast<usize>(place.component)];
                const IntVec2 found(key.x * SourceQuads + place.index % SourceSide,
                                    key.y * SourceQuads + place.index / SourceSide);
                REQUIRE(found == SourceExpected(keys.View(), IntVec2(x, y)));
            }
        }

        for (int32 y = First.y - 1; y <= First.y + Rows; ++y) {
            for (int32 x = First.x - 1; x <= First.x + Columns; ++x) {
                bool isListed = false;
                for (const IntVec2& key : keys) {
                    isListed = isListed || key == IntVec2(x, y);
                }

                REQUIRE(source.HasCell(IntVec2(x, y)) == isListed);
            }
        }
    }
}

TEST(Terrain_VertexSourceRefuses) {
    const IntVec2 keys[] = {IntVec2(0, 0)};
    const auto empty = TerrainVertexSource::Create(SourceQuads, {});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    const auto flat = TerrainVertexSource::Create(0, keys);
    CHECK(!flat && flat.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::vertex_source_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
