// 빈 칸 높이 잇기 시험이다(Docs/Design/Terrain 7.9.8절): UE 보간식을 따로 옮긴 참조와 모든 이웃
// 조합에서 정점마다 비교, 이웃과 겹치는 정점은 이웃과 같은 값, 모서리 옮기기 순서, 입력 거부.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_missing_heights_tests_file {

namespace {

constexpr int32 MissingSmallQuads = 7;
constexpr int32 MissingEvenQuads = 126;
constexpr int32 MissingLargeQuads = 510;
// 이웃 여덟의 조합 수다(0은 이웃 없음).
constexpr uint32 MissingNeighborMasks = 256;
constexpr uint32 MissingAllNeighbors = MissingNeighborMasks - 1;
// 높이 무늬를 만드는 LCG다(16 bit 전체 범위를 쓴다).
constexpr uint32 MissingRandomMultiplier = 1664525u;
constexpr uint32 MissingRandomIncrement = 1013904223u;
constexpr uint32 MissingRandomShift = 16;

// 이웃 번호다(UE UpdateAddCollision의 0–7 — 0 1 2 / 3 4 / 5 6 7).
enum MissingNeighbor : uint32 {
    UpperLeft,
    Up,
    UpperRight,
    Left,
    Right,
    LowerLeft,
    Down,
    LowerRight
};

// 빈 칸 하나와 이웃 여덟이 겹치는 정점의 높이다. 이웃들이 나눠 쓰는 정점은 값이 하나다.
struct MissingRing {
    explicit MissingRing(int32 quads) noexcept : last(static_cast<usize>(quads)) {
        uint32 state = static_cast<uint32>(quads);
        for (Array<uint16>* line : {&left, &right, &top, &bottom}) {
            REQUIRE(line->TryResize(last + 1));
            for (uint16& value : *line) {
                state = state * MissingRandomMultiplier + MissingRandomIncrement;
                value = static_cast<uint16>(state >> MissingRandomShift);
            }
        }

        // 모서리는 두 줄이 같은 정점이다.
        top[0] = left[0];
        top[last] = right[0];
        bottom[0] = left[last];
        bottom[last] = right[last];
    }

    TerrainMissingHeights Select(uint32 mask) const noexcept {
        TerrainMissingHeights out;
        const auto has = [mask](MissingNeighbor neighbor) noexcept {
            return (mask & (1u << neighbor)) != 0;
        };
        if (has(Left)) {
            out.left = left.View();
        }

        if (has(Right)) {
            out.right = right.View();
        }

        if (has(Up)) {
            out.top = top.View();
        }

        if (has(Down)) {
            out.bottom = bottom.View();
        }

        if (has(UpperLeft)) {
            out.corners[0] = left[0];
        }

        if (has(UpperRight)) {
            out.corners[1] = right[0];
        }

        if (has(LowerLeft)) {
            out.corners[2] = left[last];
        }

        if (has(LowerRight)) {
            out.corners[3] = right[last];
        }

        return out;
    }

    usize last = 0;
    SystemAllocator allocator;
    Array<uint16> left{allocator};
    Array<uint16> right{allocator};
    Array<uint16> top{allocator};
    Array<uint16> bottom{allocator};
};

// UE FillCornerValues를 그대로 옮긴 것이다(LandscapeDataAccess.h).
void ReferenceFillCorners(uint8& cornerSet, uint16 (&values)[4]) noexcept {
    uint8 original = cornerSet;
    if (cornerSet == 0) {
        return;
    }

    const auto copy = [&](uint32 to, uint32 from) noexcept {
        if ((cornerSet & (1u << to)) == 0) {
            values[to] = values[from];
            cornerSet = static_cast<uint8>(cornerSet | (1u << to));
        }
    };
    while (cornerSet != 15) {
        if ((original & 1) != 0) {
            copy(1, 0);
            copy(2, 0);
        }

        if ((original & 2) != 0) {
            copy(0, 1);
            copy(3, 1);
        }

        if ((original & 4) != 0) {
            copy(0, 2);
            copy(3, 2);
        }

        if ((original & 8) != 0) {
            copy(1, 3);
            copy(2, 3);
        }

        original = cornerSet;
    }
}

// UE GetHeightDataInternal의 정점 하나 계산이다(Dist·Exist·Value 배열 모양 그대로).
uint16 ReferenceVertex(const MissingRing& ring, uint32 mask, uint8 cornerSet,
                       const uint16 (&cornerValues)[4], int32 quads, int32 x, int32 y) noexcept {
    const auto has = [mask](MissingNeighbor neighbor) noexcept {
        return (mask & (1u << neighbor)) != 0;
    };
    uint16 value[4] = {};
    const int32 dist[4] = {x, quads - x, y, quads - y};
    const auto along = [quads](uint16 from, uint16 to, int32 position) noexcept {
        const int32 dist1 = position;
        const int32 dist2 = quads - position;
        return static_cast<uint16>(static_cast<float>(dist2 * from + dist1 * to) /
                                   static_cast<float>(dist1 + dist2));
    };
    value[0] =
        has(Left) ? ring.left[static_cast<usize>(y)] : along(cornerValues[0], cornerValues[2], y);
    value[1] =
        has(Right) ? ring.right[static_cast<usize>(y)] : along(cornerValues[1], cornerValues[3], y);
    value[2] =
        has(Up) ? ring.top[static_cast<usize>(x)] : along(cornerValues[0], cornerValues[1], x);
    value[3] =
        has(Down) ? ring.bottom[static_cast<usize>(x)] : along(cornerValues[2], cornerValues[3], x);

    const float valueX = static_cast<float>(dist[1] * value[0] + dist[0] * value[1]) /
                         static_cast<float>(dist[0] + dist[1]);
    const float valueY = static_cast<float>(dist[3] * value[2] + dist[2] * value[3]) /
                         static_cast<float>(dist[2] + dist[3]);
    const int32 distX = dist[0] < dist[1] ? dist[0] : dist[1];
    const int32 distY = dist[2] < dist[3] ? dist[2] : dist[3];
    if (distX + distY > 0) {
        return static_cast<uint16>(
            ((valueX * static_cast<float>(distY)) + (valueY * static_cast<float>(distX))) /
            static_cast<float>(distX + distY));
    }

    if ((cornerSet & 1) != 0 && dist[0] == 0 && dist[2] == 0) {
        return cornerValues[0];
    }

    if ((cornerSet & 2) != 0 && dist[1] == 0 && dist[2] == 0) {
        return cornerValues[1];
    }

    if ((cornerSet & 4) != 0 && dist[0] == 0 && dist[3] == 0) {
        return cornerValues[2];
    }

    return cornerValues[3];
}

// mask 조합의 결과를 참조와 견주고, 이웃과 겹치는 정점이 이웃 값인지 본다. 다르면 첫 정점에서
// 멈춘다.
bool MissingMatches(const MissingRing& ring, uint32 mask, int32 quads) noexcept {
    const usize verts = ring.last + 1;
    SystemAllocator allocator;
    Array<uint16> filled(allocator);
    if (!filled.TryResize(verts * verts) || !ring.Select(mask).Fill(quads, filled.View())) {
        return false;
    }

    const auto has = [mask](MissingNeighbor neighbor) noexcept {
        return (mask & (1u << neighbor)) != 0;
    };
    uint16 corners[4] = {};
    uint8 cornerSet = 0;
    const bool known[4] = {
        has(UpperLeft) || has(Left) || has(Up), has(UpperRight) || has(Right) || has(Up),
        has(LowerLeft) || has(Left) || has(Down), has(LowerRight) || has(Right) || has(Down)};
    const uint16 shared[4] = {ring.left[0], ring.right[0], ring.left[ring.last],
                              ring.right[ring.last]};
    for (uint32 corner = 0; corner < 4; ++corner) {
        if (known[corner]) {
            corners[corner] = shared[corner];
            cornerSet = static_cast<uint8>(cornerSet | (1u << corner));
        }
    }

    ReferenceFillCorners(cornerSet, corners);
    for (int32 y = 0; y <= quads; ++y) {
        for (int32 x = 0; x <= quads; ++x) {
            const uint16 actual = filled[static_cast<usize>(y) * verts + static_cast<usize>(x)];
            if (actual != ReferenceVertex(ring, mask, cornerSet, corners, quads, x, y)) {
                return false;
            }

            const usize column = static_cast<usize>(x);
            const usize row = static_cast<usize>(y);
            if ((has(Left) && x == 0 && actual != ring.left[row]) ||
                (has(Right) && x == quads && actual != ring.right[row]) ||
                (has(Up) && y == 0 && actual != ring.top[column]) ||
                (has(Down) && y == quads && actual != ring.bottom[column])) {
                return false;
            }
        }
    }

    // 대각선 이웃과 겹치는 정점이다.
    return (!has(UpperLeft) || filled[0] == shared[0]) &&
           (!has(UpperRight) || filled[ring.last] == shared[1]) &&
           (!has(LowerLeft) || filled[ring.last * verts] == shared[2]) &&
           (!has(LowerRight) || filled[ring.last * verts + ring.last] == shared[3]);
}

} // namespace

// 이웃 조합 255가지 모두에서 UE 식과 같고, 이웃과 겹치는 정점은 이웃의 값이다.
TEST(TerrainMissingHeights_EveryNeighborSet) {
    const MissingRing ring(MissingSmallQuads);
    for (uint32 mask = 1; mask < MissingNeighborMasks; ++mask) {
        CHECK(MissingMatches(ring, mask, MissingSmallQuads));
    }
}

// 큰 component(짝수와 상한)에서도 같다. float 계산의 반올림이 가장 큰 자리다.
TEST(TerrainMissingHeights_LargeComponents) {
    for (const int32 quads : {MissingEvenQuads, MissingLargeQuads}) {
        const MissingRing ring(quads);
        CHECK(MissingMatches(ring, MissingAllNeighbors, quads));
        CHECK(MissingMatches(ring, 1u << Left, quads));
        CHECK(MissingMatches(ring, 1u << Right, quads));
        CHECK(MissingMatches(ring, 1u << Up, quads));
        CHECK(MissingMatches(ring, 1u << Down, quads));
        CHECK(MissingMatches(ring, 1u << UpperLeft, quads));
        CHECK(MissingMatches(ring, (1u << Left) | (1u << Right), quads));
        CHECK(MissingMatches(ring, (1u << Right) | (1u << Down), quads));
    }
}

// 모서리 옮기기: 하나면 모두 그 값, 마주 보는 둘이면 번호가 작은 쪽이 옮긴다, 없으면 거짓이다.
TEST(TerrainMissingHeights_SpreadCorners) {
    constexpr uint16 First = 100;
    constexpr uint16 Second = 200;
    for (usize only = 0; only < TerrainMissingHeights::CornerCount; ++only) {
        Optional<uint16> corners[TerrainMissingHeights::CornerCount];
        corners[only] = First;
        CHECK(TerrainMissingHeights::SpreadCorners(corners));
        for (const Optional<uint16>& corner : corners) {
            CHECK(corner.HasValue() && *corner == First);
        }
    }

    Optional<uint16> diagonal[TerrainMissingHeights::CornerCount];
    diagonal[0] = First;
    diagonal[3] = Second;
    CHECK(TerrainMissingHeights::SpreadCorners(diagonal));
    CHECK(diagonal[1].HasValue() && *diagonal[1] == First);
    CHECK(diagonal[2].HasValue() && *diagonal[2] == First);
    CHECK(*diagonal[3] == Second);

    Optional<uint16> none[TerrainMissingHeights::CornerCount];
    CHECK(!TerrainMissingHeights::SpreadCorners(none));
    CHECK(!none[0].HasValue());
}

// 거부: 이웃 없음, 허용 밖 크기, 틀린 줄 길이와 출력 길이. 출력은 그대로다.
TEST(TerrainMissingHeights_Refusals) {
    constexpr uint16 Untouched = 7;
    const MissingRing ring(MissingSmallQuads);
    const usize verts = ring.last + 1;
    SystemAllocator allocator;
    Array<uint16> out(allocator);
    REQUIRE(out.TryResize(verts * verts));
    for (uint16& value : out) {
        value = Untouched;
    }

    const auto refused = [&](const TerrainMissingHeights& missing, int32 quads,
                             Span<uint16> target) noexcept {
        auto filled = missing.Fill(quads, target);
        return !filled && filled.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refused(TerrainMissingHeights{}, MissingSmallQuads, out.View()));
    const TerrainMissingHeights valid = ring.Select(MissingAllNeighbors);
    CHECK(refused(valid, MissingSmallQuads + 1, out.View()));
    CHECK(refused(valid, MissingSmallQuads, out.View().Mid(1)));
    TerrainMissingHeights shortLine = valid;
    shortLine.top = ring.top.View().Mid(1);
    CHECK(refused(shortLine, MissingSmallQuads, out.View()));
    for (const uint16 value : out) {
        CHECK(value == Untouched);
    }
}

} // namespace rocks::test::terrain_missing_heights_tests_file
