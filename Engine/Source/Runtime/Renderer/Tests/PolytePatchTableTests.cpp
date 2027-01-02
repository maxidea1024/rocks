#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/PolytePatchTable.h>
#include <Shared/PolytePatchTableLayout.h>
#include <Shared/PolyteTessellationLayout.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::polyte_tessellation;

namespace polyte_patch_table_tests {
namespace {

using namespace polyte_layout;

constexpr int64 WholeArea = int64{PolytePatchUnit} * PolytePatchUnit;

// 변 하나의 factor토막 가운데 step번째 점이다.
PatchPoint EdgePlace(uint32 side, uint32 step, uint32 factor) noexcept {
    const uint32 place = (step * PolytePatchUnit * 2 + factor) / (factor * 2);
    const uint32 rest = PolytePatchUnit - place;
    switch (side) {
    case 0:
        return PatchPoint{rest, place};
    case 1:
        return PatchPoint{0, rest};
    default:
        return PatchPoint{place, 0};
    }
}

bool IsOnSide(const PatchPoint& point, uint32 side) noexcept {
    return side == 0 ? point.Z() == 0 : side == 1 ? point.x == 0 : point.y == 0;
}

struct TableCheck {
    int64 area = 0;
    uint32 flipped = 0;
    uint32 empty = 0;
    // 변 위에 있지만 그 변의 토막 점이 아닌 꼭짓점이다.
    uint32 strayPoints = 0;
    // 어느 삼각형의 변도 아닌 토막이다. 변을 따라 이어지지 않으면 이웃과 틈이 난다.
    uint32 missingPieces = 0;
};

TableCheck CheckPattern(Span<const uint32> words, const PolytePatchPattern& pattern,
                        const PatchFactors& factors) noexcept {
    TableCheck check;
    const uint32 edges[] = {factors.edge01, factors.edge12, factors.edge20};
    bool pieces[3][PolytePatchTableFactor] = {};
    for (uint32 index = 0; index < pattern.triangleCount; ++index) {
        const PatchTriangle triangle = PolytePatternTriangle(words, pattern, index);
        const int64 area = triangle.Area();
        check.area += area;
        check.flipped += area < 0 ? 1 : 0;
        check.empty += area == 0 ? 1 : 0;
        for (uint32 corner = 0; corner < 3 && area > 0; ++corner) {
            const PatchPoint& from = triangle.corners[corner];
            const PatchPoint& to = triangle.corners[(corner + 1) % 3];
            for (uint32 side = 0; side < 3; ++side) {
                if (!IsOnSide(from, side)) {
                    continue;
                }

                bool isPlace = false;
                for (uint32 step = 0; step <= edges[side]; ++step) {
                    isPlace = isPlace || EdgePlace(side, step, edges[side]) == from;
                    if (step < edges[side] && EdgePlace(side, step, edges[side]) == from &&
                        EdgePlace(side, step + 1, edges[side]) == to) {
                        pieces[side][step] = true;
                    }
                }

                check.strayPoints += isPlace ? 0 : 1;
            }
        }
    }

    for (uint32 side = 0; side < 3; ++side) {
        for (uint32 step = 0; step < edges[side]; ++step) {
            check.missingPieces += pieces[side][step] ? 0 : 1;
        }
    }

    return check;
}

} // namespace

// factor 셋의 모든 차례에서 patch를 빈틈없이 덮고, 이웃과 맞닿는 변에는 정한 점만 있다.
TEST(PolytePatchTable_CoversThePatch) {
    SystemAllocator allocator;
    Array<uint32> words(allocator);
    REQUIRE(BuildPolytePatchTable(words));
    uint32 mostVertices = 0;
    uint32 mostTriangles = 0;
    for (uint32 a = 1; a <= PolytePatchTableFactor; ++a) {
        for (uint32 b = 1; b <= PolytePatchTableFactor; ++b) {
            for (uint32 c = 1; c <= PolytePatchTableFactor; ++c) {
                const PatchFactors factors{a, b, c};
                const PolytePatchPattern pattern =
                    FindPolytePatchPattern(words.View(), factors, PolytePatchTableKind::Patch);
                const TableCheck check = CheckPattern(words.View(), pattern, factors);
                REQUIRE(check.area == WholeArea && check.flipped == 0 && check.empty == 0);
                REQUIRE(check.strayPoints == 0 && check.missingPieces == 0);
                CHECK(pattern.triangleCount <= factors.Largest() * factors.Largest());
                mostVertices = math::Max(mostVertices, pattern.vertexCount);
                mostTriangles = math::Max(mostTriangles, pattern.triangleCount);
            }
        }
    }

    CHECK(mostVertices == PolytePatchTableMaxVertices);
    CHECK(mostTriangles == PolytePatchTableMaxTriangles);
}

// 바로 그리는 표는 같은 것을 덮고, 항목마다 제 꼭짓점을 내며 나머지 둘은 앞의 창 안에 있다.
TEST(PolytePatchTable_ImmediateKeepsTheWindow) {
    SystemAllocator allocator;
    Array<uint32> words(allocator);
    REQUIRE(BuildPolytePatchTable(words));
    uint32 most = 0;
    for (uint32 a = 1; a <= PolyteImmediatePatchFactor; ++a) {
        for (uint32 b = 1; b <= PolyteImmediatePatchFactor; ++b) {
            for (uint32 c = 1; c <= PolyteImmediatePatchFactor; ++c) {
                const PatchFactors factors{a, b, c};
                const PolytePatchPattern pattern =
                    FindPolytePatchPattern(words.View(), factors, PolytePatchTableKind::Immediate);
                const TableCheck check = CheckPattern(words.View(), pattern, factors);
                REQUIRE(check.area == WholeArea && check.flipped == 0 && check.empty == 2);
                REQUIRE(check.strayPoints == 0 && check.missingPieces == 0);
                REQUIRE(pattern.vertexCount == pattern.triangleCount);
                for (uint32 n = 0; n < pattern.triangleCount; ++n) {
                    const uint32 word = words[pattern.start + pattern.vertexCount + n];
                    const uint32 second = word >> PolytePatternIndexBits & PolytePatternIndexMask;
                    const uint32 third = word >> (PolytePatternIndexBits * 2);
                    REQUIRE((word & PolytePatternIndexMask) == n);
                    REQUIRE(second <= n && n - second <= PolyteImmediatePatchWindow);
                    REQUIRE(third <= n && n - third <= PolyteImmediatePatchWindow);
                }

                most = math::Max(most, pattern.triangleCount);
            }
        }
    }

    CHECK(most == PolyteImmediatePatchMaxTriangles);
}

// 길쭉한 patch는 고른 격자보다 훨씬 적게 나눈다. 세 factor가 같으면 고른 격자다.
TEST(PolytePatchTable_ThinPatchesStaySmall) {
    SystemAllocator allocator;
    Array<uint32> words(allocator);
    REQUIRE(BuildPolytePatchTable(words));
    const auto trianglesOf = [&words](const PatchFactors& factors) noexcept {
        return FindPolytePatchPattern(words.View(), factors, PolytePatchTableKind::Patch)
            .triangleCount;
    };
    CHECK(trianglesOf({8, 8, 8}) == 64 && trianglesOf({14, 14, 14}) == 196);
    CHECK(trianglesOf({1, 1, 1}) == 1 && trianglesOf({2, 1, 1}) == 2);
    CHECK(trianglesOf({8, 5, 3}) < 20 && trianglesOf({3, 8, 5}) == trianglesOf({8, 5, 3}));
    CHECK(trianglesOf({14, 1, 14}) < 40);
}

} // namespace polyte_patch_table_tests
