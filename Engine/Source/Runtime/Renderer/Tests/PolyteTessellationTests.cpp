#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteDisplacement.h>
#include <Renderer/PolytePatchTable.h>
#include <Renderer/PolyteTessellateGpu.h>
#include <Renderer/PolyteTessellationReference.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteTessellationLayout.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::polyte_tessellation;

namespace polyte_tessellation_tests {
namespace {

using polyte_layout::PolytePatchMaxFactor;
using polyte_layout::PolytePatchUnit;

bool IsNear(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// 시험마다 같은 값을 주는 난수다.
class Random {
public:
    explicit Random(uint32 seed) noexcept : state_(seed) {
    }

    uint32 Next() noexcept {
        state_ += 0x9E3779B9u;
        uint32 value = state_;
        value = (value ^ (value >> 16)) * 0x21F0AAADu;
        value = (value ^ (value >> 15)) * 0x735A2D97u;
        return value ^ (value >> 15);
    }

    // [low, high)의 값이다.
    double Between(double low, double high) noexcept {
        return low + (high - low) * (Next() * 0x1p-32);
    }

    Vec3d Vector(double size) noexcept {
        const double x = Between(-size, size);
        const double y = Between(-size, size);
        const double z = Between(-size, size);
        return Vec3d(x, y, z);
    }

private:
    uint32 state_;
};

// 한 patch를 나눈 결과의 요약이다.
struct GridCheck {
    int64 area = 0;
    uint32 flipped = 0;
    // patch의 둘레가 아닌데 짝이 없는 변이다.
    uint32 strayEdges = 0;
    // 둘레에서 정확히 한 번 쓰이지 않은 토막이다.
    uint32 missingPieces = 0;
};

// from에서 to로 가는 변의 step번째 토막 점이다. 구현과 다른 길(실수)로 구한다. 표의 무게를 먼저
// 반올림하고, 그 무게로 섞은 좌표를 다시 반올림한다.
PatchPoint EdgePoint(const PatchPoint& from, const PatchPoint& to, uint32 step,
                     uint32 factor) noexcept {
    const double weight =
        platform::PlatformMath::Floor(static_cast<double>(PolytePatchUnit) * step / factor + 0.5);
    const auto along = [weight](uint32 a, uint32 b) noexcept {
        const double value = (a * (PolytePatchUnit - weight) + b * weight) / PolytePatchUnit;
        const double floor = platform::PlatformMath::Floor(value);
        const double rest = value - floor;
        const uint32 whole = static_cast<uint32>(floor);
        const bool roundsUp = rest > 0.5 || (rest == 0.5 && whole % 2 != 0);
        return whole + (roundsUp ? 1u : 0u);
    };
    return PatchPoint{along(from.x, to.x), along(from.y, to.y)};
}

// 세 변의 토막 점을 지나는 다각형의 넓이의 두 배다. 점을 정수로 반올림해 변이 조금 굽는다.
int64 OutlineArea(const PatchTriangle& patch, const PatchFactors& factors) noexcept {
    const uint32 edges[] = {factors.edge01, factors.edge12, factors.edge20};
    int64 area = 0;
    for (uint32 side = 0; side < 3; ++side) {
        const PatchPoint& from = patch.corners[side];
        const PatchPoint& to = patch.corners[(side + 1) % 3];
        for (uint32 step = 0; step < edges[side]; ++step) {
            const PatchPoint a = EdgePoint(from, to, step, edges[side]);
            const PatchPoint b = EdgePoint(from, to, step + 1, edges[side]);
            area += static_cast<int64>(a.x) * b.y - static_cast<int64>(a.y) * b.x;
        }
    }

    return area;
}

// 방향이 있는 변 from → to를 쓰는 삼각형의 수에서 반대 방향의 수를 뺀 값이다.
int32 CountEdge(Span<const PatchTriangle> pieces, const PatchPoint& from,
                const PatchPoint& to) noexcept {
    int32 count = 0;
    for (const PatchTriangle& piece : pieces) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            const PatchPoint& a = piece.corners[corner];
            const PatchPoint& b = piece.corners[(corner + 1) % 3];
            count += a == from && b == to ? 1 : 0;
            count -= a == to && b == from ? 1 : 0;
        }
    }

    return count;
}

GridCheck CheckGrid(Span<const uint32> table, const PatchTriangle& patch,
                    const PatchFactors& factors) noexcept {
    GridCheck check;
    PatchTriangle storage[polyte_layout::PolytePatchMaxTriangles];
    const uint32 triangles = MicroTriangleCount(table, factors);
    for (uint32 index = 0; index < triangles; ++index) {
        storage[index] = MicroTriangle(table, patch, factors, index);
        const int64 area = storage[index].Area();
        check.area += area;
        check.flipped += area < 0 ? 1 : 0;
    }

    // 짝이 없는 변은 patch의 둘레뿐이고, 둘레는 변마다 그 변의 토막을 차례로 지난다.
    const Span<const PatchTriangle> pieces(storage, triangles);
    uint32 outline = 0;
    for (const PatchTriangle& piece : pieces) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            outline += CountEdge(pieces, piece.corners[corner], piece.corners[(corner + 1) % 3]) > 0
                           ? 1
                           : 0;
        }
    }

    const uint32 edges[] = {factors.edge01, factors.edge12, factors.edge20};
    for (uint32 side = 0; side < 3; ++side) {
        for (uint32 step = 0; step < edges[side]; ++step) {
            const PatchPoint& from = patch.corners[side];
            const PatchPoint& to = patch.corners[(side + 1) % 3];
            const int32 count = CountEdge(pieces, EdgePoint(from, to, step, edges[side]),
                                          EdgePoint(from, to, step + 1, edges[side]));
            check.missingPieces += count == 1 ? 0 : 1;
        }
    }

    check.strayEdges = outline - math::Min(outline, edges[0] + edges[1] + edges[2]);
    return check;
}

// 바탕 삼각형 하나 위의 점을 네 꼭짓점의 무게로 적은 key다. 변을 나눠 갖는 두 삼각형이 그 변의 점에
// 같은 key를 준다.
struct BaseTriangle {
    uint32 corners[3];

    uint64 KeyOf(const PatchPoint& point) const noexcept {
        const uint64 weights[] = {point.x, point.y, point.Z()};
        uint64 key = 0;
        for (uint32 corner = 0; corner < 3; ++corner) {
            key |= weights[corner] << (corners[corner] * 16);
        }

        return key;
    }
};

struct FactorContext {
    BaseTriangle base;
    // 바탕 변 하나의 평균 토막 수와 무작위의 씨다.
    double pieces = 1.0;
    uint32 seed = 0;
};

// 두 점의 key만으로 정하는 factor다. 길이에 비례하고 변마다 최대 네 배까지 흔든다.
uint32 RandomFactor(const PatchPoint& from, const PatchPoint& to, const void* data) noexcept {
    const FactorContext& context = *static_cast<const FactorContext*>(data);
    const uint64 first = context.base.KeyOf(from);
    const uint64 second = context.base.KeyOf(to);
    const uint64 low = math::Min(first, second);
    const uint64 high = math::Max(first, second);
    double length = 0.0;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double a = static_cast<double>((low >> (corner * 16)) & 0xFFFFu);
        const double b = static_cast<double>((high >> (corner * 16)) & 0xFFFFu);
        length += math::Abs(a - b);
    }

    const uint64 mixed = low * 0x9E3779B97F4A7C15u ^ high * 0xC2B2AE3D27D4EB4Fu;
    Random random(static_cast<uint32>(mixed >> 32) ^ static_cast<uint32>(mixed) ^ context.seed);
    const double scale = random.Between(0.5, 2.0);
    const double factor = length / (2.0 * PolytePatchUnit) * context.pieces * scale;
    return static_cast<uint32>(math::Max(platform::PlatformMath::Ceil(factor), 1.0));
}

// 나눠 갖는 변(꼭짓점 1–2) 위의 토막만 한도를 넘는다.
uint32 SharedEdgeFactor(const PatchPoint& from, const PatchPoint& to, const void* data) noexcept {
    const uint64 both = static_cast<const FactorContext*>(data)->base.KeyOf(from) |
                        static_cast<const FactorContext*>(data)->base.KeyOf(to);
    const bool isShared = (both & 0xFFFF00000000FFFFu) == 0;
    return isShared ? polyte_layout::PolyteMaxEdgeFactor : 1;
}

// 방향을 부호로 바꾼 변이다.
struct SignedEdge {
    uint64 low;
    uint64 high;
    int32 sign;
};

struct MeshCheck {
    int64 area = 0;
    uint32 triangles = 0;
    uint32 flipped = 0;
    // 두 바탕 삼각형의 바깥 변이 아닌데 짝이 없는 변이다.
    uint32 openEdges = 0;
    // 나눠 갖는 변 위에 놓인 변(양쪽에서 한 번씩 센다)이다. 넓이가 0인 삼각형은 세지 않는다.
    uint32 sharedEdges = 0;
};

// 꼭짓점 0–3 가운데 corner의 무게가 0인가.
bool AvoidsCorner(uint64 key, uint32 corner) noexcept {
    return ((key >> (corner * 16)) & 0xFFFFu) == 0;
}

// 변 1–2를 나눠 갖는 두 삼각형 (0, 1, 2)와 (3, 2, 1)을 끝까지 나눠 맞물림을 본다.
Result<MeshCheck> CheckNeighbors(Span<const uint32> table, EdgeFactorFunction factorOf,
                                 double pieces, uint32 seed, Allocator& allocator) noexcept {
    using Out = Result<MeshCheck>;
    MeshCheck check;
    Array<SignedEdge> edges(allocator);
    const BaseTriangle bases[] = {BaseTriangle{{0, 1, 2}}, BaseTriangle{{3, 2, 1}}};
    for (const BaseTriangle& base : bases) {
        const FactorContext context{base, pieces, seed};
        Array<FinalPatch> patches(allocator);
        if (auto done = TessellateTriangle(table, factorOf, &context, patches); !done) {
            return Out::Failure(done.Error());
        }

        for (const FinalPatch& patch : patches) {
            const uint32 count = MicroTriangleCount(table, patch.factors);
            for (uint32 index = 0; index < count; ++index) {
                const PatchTriangle piece =
                    MicroTriangle(table, patch.triangle, patch.factors, index);
                const int64 area = piece.Area();
                check.area += area;
                check.flipped += area < 0 ? 1 : 0;
                ++check.triangles;
                for (uint32 corner = 0; corner < 3; ++corner) {
                    const uint64 from = base.KeyOf(piece.corners[corner]);
                    const uint64 to = base.KeyOf(piece.corners[(corner + 1) % 3]);
                    if (from == to) {
                        continue;
                    }

                    const bool isShared = ((from | to) & 0xFFFF00000000FFFFu) == 0;
                    check.sharedEdges += isShared && area != 0 ? 1 : 0;
                    const SignedEdge edge{math::Min(from, to), math::Max(from, to),
                                          from < to ? 1 : -1};
                    if (auto added = edges.TryPushBack(edge); !added) {
                        return Out::Failure(added.Error());
                    }
                }
            }
        }
    }

    algo::Sort(edges.View(), [](const SignedEdge& a, const SignedEdge& b) noexcept {
        return a.low != b.low ? a.low < b.low : a.high < b.high;
    });
    usize at = 0;
    while (at < edges.Size()) {
        const uint64 low = edges[at].low;
        const uint64 high = edges[at].high;
        int32 sum = 0;
        for (; at < edges.Size() && edges[at].low == low && edges[at].high == high; ++at) {
            sum += edges[at].sign;
        }

        // 바깥 변은 0–1, 2–0, 3–2, 1–3이다: 두 꼭짓점의 무게가 0이고 그 둘이 0과 3이 아니다.
        bool isOutline = false;
        constexpr uint32 OutsidePairs[4][2] = {{2, 3}, {1, 3}, {0, 1}, {0, 2}};
        for (const auto& [a, b] : OutsidePairs) {
            isOutline = isOutline || (AvoidsCorner(low, a) && AvoidsCorner(high, a) &&
                                      AvoidsCorner(low, b) && AvoidsCorner(high, b));
        }

        check.openEdges += sum != 0 && !isOutline ? 1 : 0;
    }

    return Out::Success(check);
}

DisplacedCorner RandomCorner(Random& random, const Vec3d& position, const Vec3d& up, double turn,
                             double scale) noexcept {
    DisplacedCorner corner;
    corner.position = position;
    corner.normal = (up + random.Vector(turn)).NormalizedOr(up) * scale;
    return corner;
}

} // namespace

// 바탕 삼각형은 factor의 모든 조합에서 빈틈없이 덮이고, 뒤집힌 삼각형이 없고, 둘레에는 그 변의 토막
// 점만 있다.
TEST(Renderer_PolyteTessellationGridCoversPatch) {
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(BuildPolytePatchTable(table));
    const PatchTriangle whole = PatchTriangle::Whole();
    uint32 failures = 0;
    for (uint32 a = 1; a <= PolytePatchMaxFactor; ++a) {
        for (uint32 b = 1; b <= PolytePatchMaxFactor; ++b) {
            for (uint32 c = 1; c <= PolytePatchMaxFactor; ++c) {
                const GridCheck check = CheckGrid(table.View(), whole, PatchFactors{a, b, c});
                const bool ok = check.area == whole.Area() && check.flipped == 0 &&
                                check.strayEdges == 0 && check.missingPieces == 0;
                failures += ok ? 0 : 1;
            }
        }
    }

    CHECK(failures == 0);
}

// 안쪽의 작은 patch도 같다. 반올림한 변은 조금 굽으므로 그 굽은 변의 다각형과 넓이를 견준다.
TEST(Renderer_PolyteTessellationGridCoversInnerPatches) {
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(BuildPolytePatchTable(table));
    Random random(7);
    uint32 failures = 0;
    for (uint32 round = 0; round < 4000; ++round) {
        const auto factor = [&random]() noexcept {
            return 1 + random.Next() % PolytePatchMaxFactor;
        };
        PatchTriangle patch = PatchTriangle::Whole();
        for (uint32 level = 0; level < 1 + round % 3; ++level) {
            const uint32 split = 2 + random.Next() % (PolytePatchMaxFactor - 1);
            patch = MicroTriangle(table.View(), patch, PatchFactors{split, split, split},
                                  random.Next() % (split * split));
        }

        const uint32 a = factor();
        const uint32 b = factor();
        const uint32 c = factor();
        const PatchFactors factors{a, b, c};
        const GridCheck check = CheckGrid(table.View(), patch, factors);
        const bool ok = check.area == OutlineArea(patch, factors) && check.flipped == 0 &&
                        check.strayEdges == 0 && check.missingPieces == 0;
        failures += ok ? 0 : 1;
    }

    CHECK(failures == 0);
}

// 이웃한 두 바탕 삼각형을 무작위 factor로 끝까지 나누면 안쪽의 모든 변이 짝을 이룬다. T 접점이
// 하나라도 있으면 짝이 없는 변이 남는다.
TEST(Renderer_PolyteTessellationNeighborsMeet) {
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(BuildPolytePatchTable(table));
    const int64 unit = PolytePatchUnit;
    uint32 open = 0;
    uint32 areas = 0;
    uint32 flipped = 0;
    uint64 triangles = 0;
    for (uint32 seed = 0; seed < 30; ++seed) {
        const double pieces[] = {1.0, 6.0, 14.0, 40.0, 70.0, 110.0};
        auto check = CheckNeighbors(table.View(), &RandomFactor, pieces[seed % 6], seed, allocator);
        REQUIRE(check);
        open += check.Value().openEdges;
        areas += check.Value().area == 2 * unit * unit ? 0 : 1;
        flipped += check.Value().flipped;
        triangles += check.Value().triangles;
    }

    CHECK(open == 0);
    CHECK(areas == 0);
    CHECK(flipped == 0);
    CHECK(triangles > 100000);
}

// 한도에 걸린 변도 두 삼각형이 같은 자리에서 자른다. 한 변은 여덟 토막씩 네 번까지 나뉜다.
TEST(Renderer_PolyteTessellationLimitKeepsEdgesClosed) {
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(BuildPolytePatchTable(table));
    auto check = CheckNeighbors(table.View(), &SharedEdgeFactor, 1.0, 0, allocator);
    REQUIRE(check);
    CHECK(check.Value().openEdges == 0);
    CHECK(check.Value().sharedEdges == 2 * polyte_layout::PolyteMaxEdgeFactor);
}

TEST(Renderer_PolyteTessellationSplitCount) {
    CHECK(SplitCount(1) == 1);
    CHECK(SplitCount(8) == 1);
    CHECK(SplitCount(9) == 2);
    CHECK(SplitCount(16) == 2);
    CHECK(SplitCount(17) == 3);
    CHECK(SplitCount(64) == 8);
    CHECK(SplitCount(4096) == 8);
}

// 모든 patch가 같은 조합이라고 놓으면, 조금만 넘쳐도 다시 나눈 수가 용량에 들어야 한다. 배율이 1에
// 가까우면 factor를 올린 값이 그대로라 줄지 않는다.
TEST(Renderer_PolyteTessellationRefitFits) {
    CHECK(RefitScale(1.0f) == 0.45f);
    CHECK(RefitScale(2.0f) == 0.225f);
    CHECK(RefitScale(100.0f) == 0.125f);
    SystemAllocator allocator;
    Array<uint32> table(allocator);
    REQUIRE(BuildPolytePatchTable(table));
    for (uint32 hundredth = 101; hundredth <= 360; ++hundredth) {
        const float use = static_cast<float>(hundredth) * 0.01f;
        const float scale = RefitScale(use);
        const auto refitted = [scale](uint32 factor) noexcept {
            const float pieces = platform::PlatformMath::Ceil(static_cast<float>(factor) * scale);
            return math::Max(static_cast<uint32>(pieces), 1u);
        };
        uint32 late = 0;
        for (uint32 number = 0; number < 512; ++number) {
            const PatchFactors before{(number & 7) + 1, (number >> 3 & 7) + 1, (number >> 6) + 1};
            const PatchFactors after{refitted(before.edge01), refitted(before.edge12),
                                     refitted(before.edge20)};
            const uint32 triangles = MicroTriangleCount(table.View(), after);
            // 한 번도 나누지 않은 patch는 더 줄일 수 없다.
            late +=
                triangles > 1 && static_cast<float>(triangles) * use >
                                     static_cast<float>(MicroTriangleCount(table.View(), before))
                    ? 1
                    : 0;
        }

        CHECK(late == 0);
    }
}

TEST(Renderer_PolyteTessellationEdgeFactor) {
    EdgeFactorView view;
    view.nearDepth = 10.0f;
    view.scale = 500.0f;
    const Vec3 from(0.0f, 0.0f, 0.0f);
    const Vec3 to(3.0f, 4.0f, 0.0f);
    // 5 cm ÷ 100 cm × 500 = 25.
    CHECK(EdgeFactor(view, from, to, 100.0f, 250.0f) == 25);
    CHECK(EdgeFactor(view, to, from, 250.0f, 100.0f) == 25);
    // 가까운 평면보다 앞이면 평면의 거리로 나눈다.
    CHECK(EdgeFactor(view, from, to, -30.0f, 250.0f) == 250);
    CHECK(EdgeFactor(view, from, from, 100.0f, 100.0f) == 1);
    CHECK(EdgeFactor(view, from, Vec3(0.0f, 0.0f, 1.0e9f), 100.0f, 100.0f) ==
          polyte_layout::PolyteMaxEdgeFactor);
    // 두 끝이 모두 변위가 사라진 거리에 있을 때만 나누지 않는다.
    view.fadeEnd = 200.0f;
    CHECK(EdgeFactor(view, from, to, 100.0f, 250.0f) == 25);
    CHECK(EdgeFactor(view, from, to, 201.0f, 250.0f) == 1);
}

TEST(Renderer_PolyteDisplacementRowFades) {
    RenderMaterialDisplacement displacement;
    displacement.magnitude = 8.0f;
    displacement.center = 0.25f;
    const PolyteDisplacementRange range = PolyteDisplacementRangeOf(displacement);
    CHECK(IsNear(range.low, -2.0f, 1.0e-6f));
    CHECK(IsNear(range.high, 6.0f, 1.0e-6f));
    CHECK(IsNear(range.Reach(), 6.0f, 1.0e-6f));

    const PolyteDisplacementRow still = MakePolyteDisplacementRow(displacement, 1000.0f);
    CHECK(DisplacementFade(still, 1.0) == 1.0);
    CHECK(DisplacementFade(still, 1.0e7) == 1.0);
    CHECK(IsNear(DisplacementLength(still, 1.0, 1.0, false), 6.0, 1.0e-6));
    CHECK(IsNear(DisplacementLength(still, -3.0, 1.0, false), -2.0, 1.0e-6));
    CHECK(IsNear(DisplacementLength(still, 0.25, 1.0, true), 0.0, 1.0e-6));

    // 6 cm가 4 픽셀인 거리는 1500 cm, 1 픽셀인 거리는 6000 cm다.
    displacement.fadeStartSizePixels = 4.0f;
    displacement.fadeEndSizePixels = 1.0f;
    const PolyteDisplacementRow fading = MakePolyteDisplacementRow(displacement, 1000.0f);
    CHECK(IsNear(fading.fadeStart, 1500.0f, 0.01f));
    CHECK(IsNear(fading.fadeEnd, 6000.0f, 0.01f));
    CHECK(DisplacementFade(fading, 1500.0) > 0.99999);
    CHECK(IsNear(DisplacementFade(fading, 3750.0), 0.5, 1.0e-6));
    CHECK(DisplacementFade(fading, 6001.0) == 0.0);
    // 카메라에서는 0으로, 그림자에서는 가장 안쪽으로 간다.
    CHECK(IsNear(DisplacementLength(fading, 1.0, 0.0, false), 0.0, 1.0e-6));
    CHECK(IsNear(DisplacementLength(fading, 1.0, 0.0, true), -2.0, 1.0e-6));
    CHECK(IsNear(DisplacementLength(fading, 1.0, 0.5, true), 2.0, 1.0e-6));

    // 시작 크기가 끝보다 작으면 끝에 붙인다.
    displacement.fadeStartSizePixels = 0.5f;
    const PolyteDisplacementRow sudden = MakePolyteDisplacementRow(displacement, 1000.0f);
    CHECK(sudden.fadeStart <= sudden.fadeEnd);
    CHECK(DisplacementFade(sudden, 5990.0) == 1.0);
    CHECK(DisplacementFade(sudden, 6010.0) == 0.0);

    // 높이가 늘 center보다 높아도 범위는 0을 담는다.
    displacement.center = -0.5f;
    CHECK(PolyteDisplacementRangeOf(displacement).low == 0.0f);
    CHECK(IsNear(PolyteDisplacementRangeOf(displacement).high, 12.0f, 1.0e-6f));
    displacement.magnitude = -8.0f;
    CHECK(IsNear(PolyteDisplacementRangeOf(displacement).low, -12.0f, 1.0e-6f));
    CHECK(IsNear(PolyteDisplacementRangeOf(displacement).Reach(), 12.0f, 1.0e-6f));
}

// 변위가 사라지는 깊이다(Docs/Design/Polyte 9.4.2절).
TEST(Renderer_PolyteFlatDepthFollowsTheFade) {
    RenderMaterialDisplacement displacement;
    displacement.magnitude = 8.0f;
    displacement.center = 0.0f;
    // 사라지지 않는 변위는 어디서도 평평하지 않다.
    CHECK(PolyteFlatDepthOf(displacement) == 0.0f);

    displacement.fadeStartSizePixels = 4.0f;
    displacement.fadeEndSizePixels = 2.0f;
    CHECK(IsNear(PolyteFlatDepthOf(displacement), 4.0f, 1.0e-6f));
    constexpr float ViewPixels[] = {37.5f, 1000.0f};
    for (const float pixels : ViewPixels) {
        const PolyteDisplacementRow row = MakePolyteDisplacementRow(displacement, pixels);
        CHECK(IsNear(PolyteFlatDepthOf(displacement) * pixels / row.fadeEnd, 1.0f, 1.0e-5f));
    }

    // 가장 안쪽이 바탕보다 깊으면 그림자는 평평해지지 않는다.
    displacement.center = 0.5f;
    CHECK(IsNear(PolyteFlatDepthOf(displacement), -2.0f, 1.0e-6f));
    const PolyteDisplacementRow shadowed = MakePolyteDisplacementRow(displacement, 1.0f);
    CHECK(DisplacementLength(shadowed, 1.0, 0.0, true) != 0.0);

    // 길이가 0인 변위는 섹션 표가 보통 섹션으로 적으므로 깊이가 없다.
    displacement.magnitude = 0.0f;
    CHECK(PolyteFlatDepthOf(displacement) == 0.0f);
}

// 여러 view가 줄 하나를 함께 쓸 때는 픽셀이 하나인 view의 값을 두고 셰이더가 두 깊이에 픽셀 수를
// 곱한다(PolyteDisplacementInView, Docs/Design/Polyte 9.4절). view마다 만든 줄과 같아야 한다.
TEST(Renderer_PolyteDisplacementRowScalesToView) {
    const float fadeSizes[][2] = {{4.0f, 1.0f}, {0.5f, 1.0f}, {2.0f, 2.0f}, {0.0f, 0.0f}};
    const float viewPixels[] = {0.02f, 1.0f, 37.5f, 1000.0f, 16384.0f};
    for (const auto& sizes : fadeSizes) {
        RenderMaterialDisplacement displacement;
        displacement.magnitude = 8.0f;
        displacement.center = 0.25f;
        displacement.fadeStartSizePixels = sizes[0];
        displacement.fadeEndSizePixels = sizes[1];
        const PolyteDisplacementRow shared = MakePolyteDisplacementRow(displacement, 1.0f);
        for (const float pixels : viewPixels) {
            const PolyteDisplacementRow expected = MakePolyteDisplacementRow(displacement, pixels);
            CHECK(shared.magnitude == expected.magnitude && shared.center == expected.center);
            if (sizes[1] > 0.0f) {
                CHECK(IsNear(shared.fadeStart * pixels / expected.fadeStart, 1.0, 1.0e-5));
                CHECK(IsNear(shared.fadeEnd * pixels / expected.fadeEnd, 1.0, 1.0e-5));
                continue;
            }

            // 약해지지 않는 변위는 픽셀 수를 곱해도 아주 멀고 유한하다.
            CHECK(shared.fadeStart * pixels > 1.0e20f && shared.fadeEnd * pixels > 1.0e20f);
            CHECK(math::IsFinite(shared.fadeStart * pixels));
            CHECK(math::IsFinite(shared.fadeEnd * pixels));
        }
    }
}

// 밀린 자리에서 무게와 길이가 되돌아온다.
TEST(Renderer_PolyteDisplacedPlaceInverts) {
    Random random(11);
    double worstWeight = 0.0;
    double worstOffset = 0.0;
    for (uint32 round = 0; round < 20000; ++round) {
        const Vec3d up = random.Vector(1.0).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        const Vec3d right = Cross(up, Vec3d(0.3, 0.5, 0.8)).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        const Vec3d ahead = Cross(up, right);
        // 한 변이 10 cm쯤인 삼각형과, 변의 절반까지 미는 변위다.
        const Vec3d at = random.Vector(500.0);
        const double scale = random.Between(0.5, 3.0);
        const double turn = round % 4 == 0 ? 0.0 : 0.25;
        DisplacedCorner corners[3];
        corners[0] = RandomCorner(random, at, up, turn, scale);
        corners[1] = RandomCorner(random, at + right * random.Between(5.0, 12.0), up, turn, scale);
        corners[2] = RandomCorner(
            random, at + ahead * random.Between(5.0, 12.0) + right * random.Between(-4.0, 6.0), up,
            turn, scale);
        DisplacedPlace place;
        const double first = random.Between(0.0, 1.0);
        const double second = random.Between(0.0, 1.0 - first);
        place.weights = Vec3d(1.0 - first - second, first, second);
        place.offset = random.Between(-4.0, 4.0) / scale;
        const DisplacedPlace found = FindDisplacedPlace(corners, Displace(corners, place));
        const Vec3d error = found.weights - place.weights;
        worstWeight = math::Max(worstWeight, error.Length());
        worstOffset = math::Max(worstOffset, math::Abs(found.offset - place.offset));
        CHECK(IsNear(found.weights.x + found.weights.y + found.weights.z, 1.0, 1.0e-12));
    }

    CHECK(worstWeight < 1.0e-3);
    CHECK(worstOffset < 1.0e-2);
}

// 나눈 결과의 버퍼는 머리, 줄 상태, cluster, 나눌 patch, 다 나눈 patch, 작은 삼각형의 차례이고
// 서로 겹치지 않는다. 장치의 상한을 넘으면 patch와 삼각형의 용량을 절반씩 줄인다.
TEST(PolyteTessellation_PlacesTheLists) {
    constexpr uint32 Rows = 5;
    constexpr uint32 Clusters = 32;
    constexpr uint32 PatchWords =
        polyte_layout::PolytePendingPatchWords + polyte_layout::PolytePatchWords;
    constexpr uint32 First =
        polyte_layout::PolyteTessellationHeaderWords + Rows * polyte_layout::PolyteBinStateWords;
    constexpr uint64 Whole = First + Clusters + 64ull * PatchWords + 1024;
    const auto whole = PlacePolyteTessellation(Rows, Clusters, 64, 1024, Whole);
    REQUIRE(whole);
    const PolyteTessellationPlaces& places = whole.Value();
    CHECK(places.clusters == First && places.pending == First + Clusters);
    CHECK(places.patches == places.pending + 64 * polyte_layout::PolytePendingPatchWords);
    CHECK(places.microTriangles == places.patches + 64 * polyte_layout::PolytePatchWords);
    CHECK(places.end == Whole && places.patchCapacity == 64 && places.microCapacity == 1024);

    const auto halved = PlacePolyteTessellation(Rows, Clusters, 64, 1024, Whole - 1);
    REQUIRE(halved);
    CHECK(halved.Value().patchCapacity == 32 && halved.Value().microCapacity == 512);
    CHECK(halved.Value().end == First + Clusters + 32 * PatchWords + 512);

    // 하나씩은 있어야 한다. 용량 0은 하나로 본다.
    constexpr uint64 Least = First + Clusters + PatchWords + 1;
    const auto least = PlacePolyteTessellation(Rows, Clusters, 0, 0, Least);
    REQUIRE(least);
    CHECK(least.Value().patchCapacity == 1 && least.Value().microCapacity == 1);
    const auto none = PlacePolyteTessellation(Rows, Clusters, 64, 1024, Least - 1);
    CHECK(!none && none.Error() == ErrorCode::CapacityExceeded);

    // 상한에서 구한 용량보다 크지 않은 용량은 줄이지 않는다. 따로 자라는 두 용량이 서로를 줄이지
    // 않게 하는 성질이다.
    const auto most = PlacePolyteTessellation(Rows, Clusters, 256, 4096, Whole);
    REQUIRE(most);
    const uint32 mostPatches = most.Value().patchCapacity;
    const uint32 mostTriangles = most.Value().microCapacity;
    const auto grown =
        PlacePolyteTessellation(Rows, Clusters, mostPatches, mostTriangles / 2, Whole);
    REQUIRE(grown);
    CHECK(grown.Value().patchCapacity == mostPatches);
    CHECK(grown.Value().microCapacity == mostTriangles / 2);
}

} // namespace polyte_tessellation_tests
