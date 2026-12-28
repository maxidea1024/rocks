// grass 배치 계산 시험(Docs/Design/Terrain 6.8.7절 1). 기댓값은 스펙의 식을 따로 계산한 값이다.
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Halton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <Terrain/Grass/TerrainGrassPlacement.h>
#include <Terrain/Grass/TerrainGrassVariety.h>
#include <TestSupport/Test.h>

#include "TerrainGrassMapTestSupport.h"

namespace rocks::test::terrain_grass_placement_tests_file {

namespace {

using terrain_grass_map::GrassKey;
using terrain_grass_map::GrassMapInput;

constexpr int32 PlaceQuads = 63;
constexpr double PlaceScale = 100.0;
constexpr double PlaceSize = PlaceQuads * PlaceScale;
constexpr int32 PlaceMaxInstances = 65536;
constexpr double PlaceTolerance = 1.0e-6;

// 높이 0, Meadow가 모든 곳에서 weight인 map 위에 구역 하나로 놓는 배치다.
bool StartPlacement(TerrainGrassPlacement& placement, GrassMapInput& input, uint8 weight = 255,
                    float density = 100.0f) noexcept {
    if (!input.ok || !input.Add("Meadow", weight)) {
        return false;
    }

    auto made = input.Make();
    if (!made) {
        return false;
    }

    placement.map = Move(made.Value());
    placement.grass = GrassKey("Meadow");
    placement.terrainScale = Vec3d(PlaceScale, PlaceScale, PlaceScale);
    placement.layout =
        TerrainGrassLayout::Make(Vec2d(PlaceSize, PlaceSize), density, PlaceMaxInstances);
    placement.seed = 1234;
    return true;
}

// 실패면 빈 묶음이다(시험마다 수를 본다).
InstancedStaticMeshInstances PlaceNow(const TerrainGrassPlacement& placement) noexcept {
    auto placed = placement.Place();
    return placed ? Move(placed.Value()) : InstancedStaticMeshInstances(TerrainAllocator());
}

bool SamePlacement(const InstancedStaticMeshInstances& left,
                   const InstancedStaticMeshInstances& right) noexcept {
    if (left.Count() != right.Count()) {
        return false;
    }

    for (usize index = 0; index < left.Instances().Size(); ++index) {
        const Transform& a = left.Instances()[index].transform;
        const Transform& b = right.Instances()[index].transform;
        if (!(a.rotation == b.rotation) || !(a.translation == b.translation) ||
            !(a.scale == b.scale)) {
            return false;
        }
    }

    return true;
}

Vec3d UpOf(const Transform& transform) noexcept {
    return transform.rotation.RotateVector(Vec3d(0.0, 0.0, 1.0));
}

// at이 placement.section의 네모 안인지다.
bool InsideSection(const Vec3d& at, const TerrainGrassPlacement& placement) noexcept {
    const double size = PlaceSize / placement.layout.sectionsPerSide;
    const double x = at.x / size - placement.section.x;
    const double y = at.y / size - placement.section.y;
    return x >= 0.0 && x <= 1.0 && y >= 0.0 && y <= 1.0;
}

bool NearVector(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

} // namespace

TEST(Terrain_GrassLayoutFollowsUe) {
    // √(6300 × 6300 × 400 ÷ 10⁶) = 126이다.
    const Vec2d size(PlaceSize, PlaceSize);
    TerrainGrassLayout layout = TerrainGrassLayout::Make(size, 400.0f, PlaceMaxInstances);
    CHECK(layout.sectionsPerSide == 1 && layout.candidatesPerSide == 126);
    CHECK(!layout.densityReduced && !layout.IsEmpty());

    // 구역당 최대 수의 한 변은 32다: ceil(126 ÷ 32) = 4, 126 ÷ 4 = 31.
    layout = TerrainGrassLayout::Make(size, 400.0f, 1);
    CHECK(layout.sectionsPerSide == 4 && layout.candidatesPerSide == 31);
    CHECK(layout.SectionCount() == 16 && layout.SectionCandidates() == 961);

    // 16구역으로도 모자라면 구역당 최대 수까지만 놓는다.
    layout = TerrainGrassLayout::Make(Vec2d(1.0e6, 1.0e6), 1000.0f, 1024);
    CHECK(layout.sectionsPerSide == TerrainGrassLayout::MaxSectionsPerSide);
    CHECK(layout.candidatesPerSide == 32 && layout.densityReduced);

    // 음수 scale은 크기만 본다.
    layout = TerrainGrassLayout::Make(Vec2d(-PlaceSize, PlaceSize), 400.0f, PlaceMaxInstances);
    CHECK(layout.candidatesPerSide == 126);

    CHECK(TerrainGrassLayout::Make(size, 0.0f, 1024).IsEmpty());
    CHECK(TerrainGrassLayout::Make(size, -1.0f, 1024).IsEmpty());
    CHECK(TerrainGrassLayout::Make(Vec2d(0.0, PlaceSize), 1.0f, 1024).IsEmpty());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(TerrainGrassLayout::Make(Vec2d(nan, 1.0), 1.0f, 1024).IsEmpty());
}

// 흔들지 않은 격자는 weight 1에서 칸 가운데마다 하나씩이다.
TEST(Terrain_GrassGridFillsCells) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.rules.placementJitter = 0.0f;
    const int32 side = placement.layout.candidatesPerSide;
    REQUIRE(side == 63);
    const auto placed = PlaceNow(placement);
    REQUIRE(placed.Count() == side * side);
    CHECK(placed.NumCustomDataFloats() == 0);

    Array<uint8> seen(TerrainAllocator());
    REQUIRE(seen.TryResize(static_cast<usize>(side * side)));
    const double cell = PlaceSize / side;
    for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
        const Vec3d& at = instance.transform.translation;
        const double column = at.x / cell - 0.5;
        const double row = at.y / cell - 0.5;
        REQUIRE(math::Abs(column - math::Round(column)) < PlaceTolerance);
        REQUIRE(math::Abs(row - math::Round(row)) < PlaceTolerance);
        const usize index = static_cast<usize>(math::Round(column)) * static_cast<usize>(side) +
                            static_cast<usize>(math::Round(row));
        REQUIRE(index < seen.Size());
        CHECK(seen[index] == 0);
        seen[index] = 1;
        CHECK(math::Abs(at.z) < PlaceTolerance);
        CHECK(instance.transform.scale == Vec3d::One());
    }
}

// 흔든 자리도 제 칸을 벗어나지 않는다. 가장 많이 흔들어도 가운데에서 칸 × 0.495 안이다.
TEST(Terrain_GrassJitterStaysInCell) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    const int32 side = placement.layout.candidatesPerSide;
    const auto placed = PlaceNow(placement);
    REQUIRE(placed.Count() == side * side);
    const double cell = PlaceSize / side;
    double widest = 0.0;
    for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
        const Vec3d& at = instance.transform.translation;
        const double x = at.x / cell - (math::Floor(at.x / cell) + 0.5);
        const double y = at.y / cell - (math::Floor(at.y / cell) + 0.5);
        widest = math::Max(widest, math::Max(math::Abs(x), math::Abs(y)));
    }

    CHECK(widest <= 0.495 + PlaceTolerance);
    CHECK(widest > 0.45);
}

// 구역을 나눠도 자리는 겹치지도 비지도 않는다: 모든 구역의 칸을 합치면 component 전체다.
TEST(Terrain_GrassSectionsTileComponent) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.layout = TerrainGrassLayout::Make(Vec2d(PlaceSize, PlaceSize), 400.0f, 1024);
    REQUIRE(placement.layout.sectionsPerSide == 4);
    placement.rules.placementJitter = 0.0f;
    const int32 side = placement.layout.candidatesPerSide;
    const int32 whole = side * placement.layout.sectionsPerSide;
    Array<uint8> seen(TerrainAllocator());
    REQUIRE(seen.TryResize(static_cast<usize>(whole * whole)));
    const double cell = PlaceSize / whole;
    for (int32 y = 0; y < placement.layout.sectionsPerSide; ++y) {
        for (int32 x = 0; x < placement.layout.sectionsPerSide; ++x) {
            placement.section = IntVec2(x, y);
            const auto placed = PlaceNow(placement);
            REQUIRE(placed.Count() == side * side);
            for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
                const Vec3d& at = instance.transform.translation;
                REQUIRE(InsideSection(at, placement));
                const usize index = static_cast<usize>(at.x / cell) * static_cast<usize>(whole) +
                                    static_cast<usize>(at.y / cell);
                REQUIRE(index < seen.Size());
                CHECK(seen[index] == 0);
                seen[index] = 1;
            }
        }
    }
}

// Halton 배치도 구역마다 제 자리에만 놓는다.
TEST(Terrain_GrassHaltonSections) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.layout = TerrainGrassLayout::Make(Vec2d(PlaceSize, PlaceSize), 400.0f, 1024);
    REQUIRE(placement.layout.sectionsPerSide == 4);
    placement.rules.useGrid = false;
    const IntVec2 sections[] = {IntVec2(0, 0), IntVec2(3, 1), IntVec2(1, 3), IntVec2(3, 3)};
    for (const IntVec2& section : sections) {
        placement.section = section;
        placement.haltonStart += placement.layout.SectionCandidates();
        const auto placed = PlaceNow(placement);
        REQUIRE(placed.Count() == static_cast<int32>(placement.layout.SectionCandidates()));
        for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
            REQUIRE(InsideSection(instance.transform.translation, placement));
        }
    }
}

// Halton 자리는 구역의 첫 번호부터 차례로 나아간다. 배치가 만든 순서와는 무관하다.
TEST(Terrain_GrassHaltonPoints) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.rules.useGrid = false;
    placement.haltonStart = 501;
    const auto placed = PlaceNow(placement);
    const uint32 count = placement.layout.SectionCandidates();
    REQUIRE(placed.Count() == static_cast<int32>(count));

    // x로 정렬해 견준다(같은 x는 없다: 밑 2의 값은 번호마다 다르다).
    Array<Vec2d> expected(TerrainAllocator());
    Array<Vec2d> actual(TerrainAllocator());
    for (uint32 index = 0; index < count; ++index) {
        REQUIRE(expected.TryPushBack(Vec2d(math::Halton(501 + index, 2) * PlaceSize,
                                           math::Halton(501 + index, 3) * PlaceSize)));
        const Vec3d& at = placed.Instances()[index].transform.translation;
        REQUIRE(actual.TryPushBack(Vec2d(at.x, at.y)));
    }

    const auto less = [](const Vec2d& left, const Vec2d& right) noexcept {
        return left.x < right.x;
    };
    algo::Sort(expected.View(), less);
    algo::Sort(actual.View(), less);
    for (uint32 index = 0; index < count; ++index) {
        REQUIRE(math::Abs(expected[index].x - actual[index].x) < PlaceTolerance);
        REQUIRE(math::Abs(expected[index].y - actual[index].y) < PlaceTolerance);
    }
}

// weight는 남는 비율이고, 범위의 최소는 넘어야 하고 최대는 같아도 된다.
TEST(Terrain_GrassWeightChoosesDensity) {
    constexpr uint8 Quarter = 64;
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input, Quarter, 1000.0f));
    const float weight = static_cast<float>(Quarter) / 255.0f;
    const double candidates = static_cast<double>(placement.layout.SectionCandidates());
    REQUIRE(candidates > 30000.0);
    const double fraction = static_cast<double>(PlaceNow(placement).Count()) / candidates;
    // 표준 편차는 √(0.25 × 0.75 ÷ 40000) ≈ 0.0022다.
    CHECK(math::Abs(fraction - static_cast<double>(weight)) < 0.015);

    const int32 all = PlaceNow(placement).Count();
    placement.rules.allowedDensityRange = Interval<float>(weight, 1.0f);
    CHECK(PlaceNow(placement).Count() == 0);
    placement.rules.allowedDensityRange = Interval<float>(0.0f, weight);
    CHECK(PlaceNow(placement).Count() == all);
    placement.rules.allowedDensityRange = Interval<float>(0.0f, weight - 0.01f);
    CHECK(PlaceNow(placement).Count() == 0);

    placement.rules.allowedDensityRange = Interval<float>(0.0f, 1.0f);
    placement.grass = GrassKey("Unknown");
    CHECK(PlaceNow(placement).Count() == 0);
}

// 한쪽 절반만 칠하면 그 절반에만 놓인다. 다른 곳의 weight는 남은 인스턴스의 모양을 바꾸지 않는다.
TEST(Terrain_GrassPaintingKeepsOthers) {
    constexpr int32 Half = 32;
    TerrainGrassPlacement full;
    GrassMapInput fullInput(PlaceQuads);
    REQUIRE(StartPlacement(full, fullInput));
    TerrainGrassPlacement half;
    GrassMapInput halfInput(PlaceQuads);
    REQUIRE(halfInput.ok && halfInput.Add("Meadow", 255));
    for (int32 y = 0; y <= PlaceQuads; ++y) {
        for (int32 x = Half; x <= PlaceQuads; ++x) {
            halfInput.planes[0].weights[halfInput.Vertex(x, y)] = 0;
        }
    }

    auto made = halfInput.Make();
    REQUIRE(made);
    REQUIRE(half.exclusionBoxes.IsEmpty());
    half.map = Move(made.Value());
    half.grass = full.grass;
    half.terrainScale = full.terrainScale;
    half.layout = full.layout;
    half.seed = full.seed;
    const auto all = PlaceNow(full);
    const auto some = PlaceNow(half);
    REQUIRE(some.Count() > 0 && some.Count() < all.Count());
    // 두 묶음 모두 같은 공간 순서이므로 some은 all의 부분열이다.
    usize next = 0;
    for (const InstancedStaticMeshInstanceData& instance : some.Instances()) {
        CHECK(instance.transform.translation.x < Half * PlaceScale);
        while (next < all.Instances().Size() &&
               !(all.Instances()[next].transform.translation == instance.transform.translation)) {
            ++next;
        }

        REQUIRE(next < all.Instances().Size());
        CHECK(all.Instances()[next].transform.rotation == instance.transform.rotation);
        CHECK(all.Instances()[next].transform.scale == instance.transform.scale);
    }
}

// 기울어진 면: 높이는 면 위에 있고 위쪽 축은 법선이다. 축마다 scale이 다르거나 음수여도 그렇다.
TEST(Terrain_GrassFollowsSlope) {
    // 로컬 높이 = 0.5x + 0.25y(정점 번호)다. 부호 간격 1/128로 정확히 나타난다.
    const Vec3d scales[] = {
        Vec3d(100.0, 100.0, 100.0),  Vec3d(100.0, 100.0, -100.0), Vec3d(200.0, 100.0, 50.0),
        Vec3d(-100.0, 100.0, 100.0), Vec3d(100.0, -200.0, 100.0),
    };
    for (const Vec3d& scale : scales) {
        TerrainGrassPlacement placement;
        GrassMapInput input(PlaceQuads);
        REQUIRE(input.ok);
        input.SetHeights([](int32 x, int32 y) noexcept {
            return 0.5f * static_cast<float>(x) + 0.25f * static_cast<float>(y);
        });
        REQUIRE(StartPlacement(placement, input));
        placement.terrainScale = scale;
        const double slopeX = 0.5 * scale.z / scale.x;
        const double slopeY = 0.25 * scale.z / scale.y;
        const Vec3d normal = Vec3d(-slopeX, -slopeY, 1.0).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        for (const bool triangleNormals : {true, false}) {
            placement.rules.alignToTriangleNormals = triangleNormals;
            const auto placed = PlaceNow(placement);
            REQUIRE(placed.Count() == static_cast<int32>(placement.layout.SectionCandidates()));
            for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
                const Vec3d& at = instance.transform.translation;
                CHECK(math::Abs(at.z - (slopeX * at.x + slopeY * at.y)) < 1.0e-3);
                CHECK(NearVector(UpOf(instance.transform), normal, 1.0e-5));
            }
        }

        placement.rules.alignToSurface = false;
        const auto upright = PlaceNow(placement);
        REQUIRE(upright.Count() > 0);
        CHECK(NearVector(UpOf(upright.Instances()[0].transform), Vec3d(0.0, 0.0, 1.0), 1.0e-9));
    }
}

// 굽은 면에서 매끈한 법선은 이웃 자리의 중심 차분이고, 가장자리에서는 한쪽 차분이다.
TEST(Terrain_GrassSmoothNormalsFollowNeighbors) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(input.ok);
    input.SetHeights([](int32 x, int32 y) noexcept {
        const float along = static_cast<float>(x - 20);
        return along * along * 0.03125f + static_cast<float>(x * y) * 0.0078125f;
    });
    REQUIRE(StartPlacement(placement, input));
    placement.rules.placementJitter = 0.0f;
    placement.rules.randomRotation = false;
    placement.rules.alignToTriangleNormals = false;
    const auto smooth = PlaceNow(placement);
    placement.rules.alignToTriangleNormals = true;
    const auto flat = PlaceNow(placement);
    const int32 side = placement.layout.candidatesPerSide;
    REQUIRE(side == PlaceQuads && smooth.Count() == side * side && flat.Count() == side * side);

    // 결과는 공간 순서이므로 자리(열, 행)로 되돌린다.
    const double cell = PlaceSize / side;
    Array<Vec3d> points(TerrainAllocator());
    REQUIRE(points.TryResize(static_cast<usize>(side * side)));
    const auto at = [&points, side](int32 column, int32 row) noexcept -> Vec3d& {
        return points[static_cast<usize>(column * side + row)];
    };
    for (const InstancedStaticMeshInstanceData& instance : smooth.Instances()) {
        const Vec3d& where = instance.transform.translation;
        at(static_cast<int32>(where.x / cell), static_cast<int32>(where.y / cell)) = where;
    }

    double widest = 0.0;
    for (usize index = 0; index < smooth.Instances().Size(); ++index) {
        const Transform& transform = smooth.Instances()[index].transform;
        const int32 column = static_cast<int32>(transform.translation.x / cell);
        const int32 row = static_cast<int32>(transform.translation.y / cell);
        const Vec3d& left = at(math::Max(column - 1, 0), row);
        const Vec3d& right = at(math::Min(column + 1, side - 1), row);
        const Vec3d& low = at(column, math::Max(row - 1, 0));
        const Vec3d& high = at(column, math::Min(row + 1, side - 1));
        const Vec3d expected = Vec3d(-(right.z - left.z) / (right.x - left.x),
                                     -(high.z - low.z) / (high.y - low.y), 1.0)
                                   .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        CHECK(NearVector(UpOf(transform), expected, 1.0e-5));
        const Vec3d triangle = UpOf(flat.Instances()[index].transform);
        widest = math::Max(widest, (triangle - expected).Length());
    }

    CHECK(widest > 0.01);
}

// 칸의 두 삼각형은 (0, 0)–(1, 1) 대각선으로 나뉜다: (1, 0) 정점만 높으면 아래 삼각형만 기운다.
TEST(Terrain_GrassUsesTerrainTriangles) {
    constexpr int32 Quads = 7;
    constexpr double Rise = 8.0;
    TerrainGrassPlacement placement;
    GrassMapInput input(Quads);
    REQUIRE(input.ok);
    input.SetHeights([](int32 x, int32 y) noexcept {
        return x == 4 && y == 3 ? static_cast<float>(Rise) : 0.0f;
    });
    REQUIRE(StartPlacement(placement, input, 255, 1000.0f));
    placement.terrainScale = Vec3d(400.0, 400.0, 100.0);
    placement.layout = TerrainGrassLayout::Make(Vec2d(2800.0, 2800.0), 1000.0f, PlaceMaxInstances);
    const auto placed = PlaceNow(placement);
    int32 lower = 0;
    int32 upper = 0;
    for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
        const Vec3d& at = instance.transform.translation;
        const double x = at.x / 400.0 - 3.0;
        const double y = at.y / 400.0 - 3.0;
        if (x < 0.0 || x >= 1.0 || y < 0.0 || y >= 1.0) {
            continue;
        }

        const double expected = x >= y ? (x - y) * Rise * 100.0 : 0.0;
        CHECK(math::Abs(at.z - expected) < 1.0e-6);
        (x >= y ? lower : upper) += 1;
        if (x < y) {
            CHECK(NearVector(UpOf(instance.transform), Vec3d(0.0, 0.0, 1.0), 1.0e-9));
        }
    }

    CHECK(lower > 10 && upper > 10);
}

// 구멍 칸에는 없고, 이웃 칸의 수는 구멍이 없을 때와 같다.
TEST(Terrain_GrassSkipsHoles) {
    TerrainGrassPlacement whole;
    GrassMapInput wholeInput(PlaceQuads);
    REQUIRE(StartPlacement(whole, wholeInput, 255, 1000.0f));
    TerrainGrassPlacement holed;
    GrassMapInput holedInput(PlaceQuads);
    REQUIRE(holedInput.ok && holedInput.Hole(20, 30));
    REQUIRE(StartPlacement(holed, holedInput, 255, 1000.0f));
    const auto inQuad = [](const InstancedStaticMeshInstances& placed, int32 x, int32 y) noexcept {
        int32 count = 0;
        for (const InstancedStaticMeshInstanceData& instance : placed.Instances()) {
            const Vec3d& at = instance.transform.translation;
            count += math::Floor(at.x / PlaceScale) == static_cast<double>(x) &&
                             math::Floor(at.y / PlaceScale) == static_cast<double>(y)
                         ? 1
                         : 0;
        }

        return count;
    };
    const auto before = PlaceNow(whole);
    const auto after = PlaceNow(holed);
    const int32 removed = inQuad(before, 20, 30);
    CHECK(removed > 0);
    CHECK(inQuad(after, 20, 30) == 0);
    CHECK(after.Count() == before.Count() - removed);
    CHECK(inQuad(after, 21, 30) == inQuad(before, 21, 30));
    CHECK(inQuad(after, 19, 29) == inQuad(before, 19, 29));
}

// 제외 상자는 world 축이다. 돌린 지형에서도 상자 안(높이 포함)만 비운다.
TEST(Terrain_GrassSkipsExclusionBoxes) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.componentToWorld =
        Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 6.0),
                  Vec3d(1000.0, -500.0, 200.0), Vec3d::One());
    const auto before = PlaceNow(placement);
    const Vec3d center =
        placement.componentToWorld.TransformPoint(Vec3d(PlaceSize * 0.5, PlaceSize * 0.5, 0.0));
    Box<double> box;
    box.min = center - Vec3d(900.0, 700.0, 50.0);
    box.max = center + Vec3d(900.0, 700.0, 50.0);
    REQUIRE(placement.exclusionBoxes.TryPushBack(box));
    int32 inside = 0;
    for (const InstancedStaticMeshInstanceData& instance : before.Instances()) {
        inside +=
            box.Contains(placement.componentToWorld.TransformPoint(instance.transform.translation))
                ? 1
                : 0;
    }

    CHECK(inside > 100);
    const auto after = PlaceNow(placement);
    CHECK(after.Count() == before.Count() - inside);
    for (const InstancedStaticMeshInstanceData& instance : after.Instances()) {
        CHECK(!box.Contains(
            placement.componentToWorld.TransformPoint(instance.transform.translation)));
    }

    // 지형보다 위에 뜬 상자는 아무것도 비우지 않는다.
    placement.exclusionBoxes[0].min.z += 1000.0;
    placement.exclusionBoxes[0].max.z += 1000.0;
    CHECK(PlaceNow(placement).Count() == before.Count());
}

// 배율: 축 묶음, 범위, weight가 낮은 곳에서 줄어드는 최댓값.
TEST(Terrain_GrassScales) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    constexpr uint8 Weight = 192;
    REQUIRE(StartPlacement(placement, input, Weight));
    placement.rules.scaleX = Interval<float>(1.0f, 2.0f);
    placement.rules.scaleY = Interval<float>(3.0f, 4.0f);
    placement.rules.scaleZ = Interval<float>(5.0f, 6.0f);
    const auto uniform = PlaceNow(placement);
    REQUIRE(uniform.Count() > 1000);
    double largest = 0.0;
    double smallest = 10.0;
    for (const InstancedStaticMeshInstanceData& instance : uniform.Instances()) {
        const Vec3d& scale = instance.transform.scale;
        CHECK(scale.x == scale.y && scale.x == scale.z);
        largest = math::Max(largest, scale.x);
        smallest = math::Min(smallest, scale.x);
    }

    CHECK(smallest >= 1.0 && smallest < 1.02 && largest < 2.0 && largest > 1.98);

    placement.rules.scaling = TerrainGrassScaling::LockXY;
    const auto locked = PlaceNow(placement);
    placement.rules.scaling = TerrainGrassScaling::Free;
    const auto free = PlaceNow(placement);
    REQUIRE(locked.Count() == uniform.Count() && free.Count() == uniform.Count());
    for (usize index = 0; index < free.Instances().Size(); ++index) {
        const Vec3d& lockedScale = locked.Instances()[index].transform.scale;
        const Vec3d& freeScale = free.Instances()[index].transform.scale;
        CHECK(lockedScale.x == lockedScale.y && lockedScale.z >= 5.0 && lockedScale.z < 6.0);
        CHECK(freeScale.y >= 3.0 && freeScale.y < 4.0 && freeScale.z == lockedScale.z);
    }

    // (192 ÷ 255 − 0.5) ÷ 0.5만큼만 자란다.
    placement.rules.scaling = TerrainGrassScaling::Uniform;
    placement.rules.weightAttenuatesMaxScale = true;
    const double limit = (static_cast<double>(Weight) / 255.0 - 0.5) / 0.5;
    largest = 0.0;
    const auto attenuated = PlaceNow(placement);
    for (const InstancedStaticMeshInstanceData& instance : attenuated.Instances()) {
        largest = math::Max(largest, instance.transform.scale.x);
    }

    CHECK(largest <= 1.0 + limit + 1.0e-5 && largest > 1.0 + limit * 0.97);
    placement.rules.maxScaleWeightAttenuation = 1.0f;
    CHECK(PlaceNow(placement).Instances()[0].transform.scale == Vec3d::One());
}

// 돌리지 않는 메시는 모두 같은 쪽을 본다. 면에 맞추면 UE처럼 위쪽 축 둘레로 180도 돈다.
TEST(Terrain_GrassRotation) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.rules.randomRotation = false;
    placement.rules.alignToSurface = false;
    const Vec3d forward(1.0, 0.0, 0.0);
    const auto straight = PlaceNow(placement);
    REQUIRE(straight.Count() > 0);
    CHECK(NearVector(straight.Instances()[0].transform.rotation.RotateVector(forward), forward,
                     1.0e-9));
    placement.rules.alignToSurface = true;
    const auto aligned = PlaceNow(placement);
    CHECK(NearVector(aligned.Instances()[0].transform.rotation.RotateVector(forward),
                     Vec3d(-1.0, 0.0, 0.0), 1.0e-9));

    placement.rules.randomRotation = true;
    const auto turned = PlaceNow(placement);
    int32 quadrants[4] = {};
    for (const InstancedStaticMeshInstanceData& instance : turned.Instances()) {
        const Vec3d facing = instance.transform.rotation.RotateVector(forward);
        quadrants[(facing.x < 0.0 ? 1 : 0) + (facing.y < 0.0 ? 2 : 0)] += 1;
    }

    for (const int32 count : quadrants) {
        CHECK(count > turned.Count() / 5);
    }
}

namespace {

struct PlaceTask {
    const TerrainGrassPlacement* placement = nullptr;
    InstancedStaticMeshInstances placed{TerrainAllocator()};
};

void RunPlaceTask(void* argument) noexcept {
    PlaceTask& task = *static_cast<PlaceTask*>(argument);
    task.placed = PlaceNow(*task.placement);
}

} // namespace

// 같은 입력은 어느 스레드에서 몇 번을 돌려도 같다. seed가 다르면 다르다.
TEST(Terrain_GrassPlacementIsDeterministic) {
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input, 180));
    placement.rules.scaleX = Interval<float>(0.5f, 1.5f);
    const auto first = PlaceNow(placement);
    REQUIRE(first.Count() > 0);
    CHECK(SamePlacement(first, PlaceNow(placement)));

    PlaceTask tasks[2];
    platform::Thread threads[2];
    for (usize index = 0; index < 2; ++index) {
        tasks[index].placement = &placement;
        REQUIRE(threads[index].Start(RunPlaceTask, &tasks[index]) ==
                platform::ThreadStatus::Success);
    }

    for (usize index = 0; index < 2; ++index) {
        CHECK(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(SamePlacement(first, tasks[index].placed));
    }

    placement.seed = 1235;
    CHECK(!SamePlacement(first, PlaceNow(placement)));
}

// 연속 64개의 상자는 구역보다 훨씬 작다(렌더러 chunk가 좁은 상자를 갖는다).
TEST(Terrain_GrassKeepsNeighborsTogether) {
    constexpr usize ChunkSize = 64;
    TerrainGrassPlacement placement;
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input, 255, 200.0f));
    for (const bool useGrid : {true, false}) {
        placement.rules.useGrid = useGrid;
        const auto placed = PlaceNow(placement);
        REQUIRE(placed.Count() >= 4096);
        const Span<const InstancedStaticMeshInstanceData> instances = placed.Instances();
        double longest = 0.0;
        usize chunks = 0;
        for (usize start = 0; start + ChunkSize <= instances.Size(); start += ChunkSize) {
            Vec3d low = instances[start].transform.translation;
            Vec3d high = low;
            for (usize index = start; index < start + ChunkSize; ++index) {
                const Vec3d& at = instances[index].transform.translation;
                low = Vec3d(math::Min(low.x, at.x), math::Min(low.y, at.y), 0.0);
                high = Vec3d(math::Max(high.x, at.x), math::Max(high.y, at.y), 0.0);
            }

            const double width = high.x - low.x;
            const double depth = high.y - low.y;
            CHECK(width * depth < PlaceSize * PlaceSize / 8.0);
            longest += math::Max(width, depth);
            ++chunks;
        }

        // 긴 변의 평균이다: Morton 순서의 몇 묶음은 큰 경계를 걸쳐 길다. 만든 순서 그대로면 격자는
        // 0.9, Halton은 0.99이고 정렬하면 둘 다 0.18이다.
        CHECK(longest / static_cast<double>(chunks) < PlaceSize * 0.3);
    }
}

TEST(Terrain_GrassPlacementRefusesBadInput) {
    TerrainGrassPlacement placement;
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    GrassMapInput input(PlaceQuads);
    REQUIRE(StartPlacement(placement, input));
    placement.section = IntVec2(1, 0);
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    placement.section = IntVec2(0, -1);
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    placement.section = IntVec2(0, 0);
    placement.terrainScale.z = platform::PlatformMath::QuietNaN<double>();
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    placement.terrainScale.z = 1.0e308;
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    placement.terrainScale.z = 0.0;
    CHECK(PlaceNow(placement).Count() > 0);
    placement.rules.placementJitter = platform::PlatformMath::QuietNaN<float>();
    CHECK(placement.Place().Error() == ErrorCode::InvalidArgument);
    placement.rules.placementJitter = 1.0f;
    placement.terrainScale.x = 0.0;
    auto flat = placement.Place();
    REQUIRE(flat);
    CHECK(flat.Value().Count() == 0);
}

TEST(Terrain_GrassSeedFollowsEveryPart) {
    const AssetId type{Guid{7, 9}};
    const AssetId otherType{Guid{7, 10}};
    const NameKey meadow = GrassKey("Meadow");
    const int32 seeds[] = {
        TerrainGrassSeed(meadow, type, IntVec2(1, 2), IntVec2(0, 1), 3),
        TerrainGrassSeed(GrassKey("Rocky"), type, IntVec2(1, 2), IntVec2(0, 1), 3),
        TerrainGrassSeed(meadow, otherType, IntVec2(1, 2), IntVec2(0, 1), 3),
        TerrainGrassSeed(meadow, type, IntVec2(2, 1), IntVec2(0, 1), 3),
        TerrainGrassSeed(meadow, type, IntVec2(1, 2), IntVec2(1, 0), 3),
        TerrainGrassSeed(meadow, type, IntVec2(1, 2), IntVec2(0, 1), 4),
    };
    for (usize left = 0; left < 6; ++left) {
        CHECK(seeds[left] != 0);
        for (usize right = left + 1; right < 6; ++right) {
            CHECK(seeds[left] != seeds[right]);
        }
    }

    CHECK(TerrainGrassSeed(GrassKey("MEADOW"), type, IntVec2(1, 2), IntVec2(0, 1), 3) == seeds[0]);
}

// 에셋의 값이 빠짐없이 옮겨진다.
TEST(Terrain_GrassRulesCopyVariety) {
    TerrainGrassVariety variety(TerrainAllocator());
    variety.useGrid = false;
    variety.placementJitter = 0.25f;
    variety.allowedDensityRange = Interval<float>(0.1f, 0.9f);
    variety.scaling = TerrainGrassScaling::Free;
    variety.scaleX = Interval<float>(1.5f, 2.0f);
    variety.scaleY = Interval<float>(2.5f, 3.0f);
    variety.scaleZ = Interval<float>(3.5f, 4.0f);
    variety.weightAttenuatesMaxScale = true;
    variety.maxScaleWeightAttenuation = 0.75f;
    variety.randomRotation = false;
    variety.alignToSurface = false;
    variety.alignToTriangleNormals = false;
    const TerrainGrassRules rules = TerrainGrassRules::From(variety);
    CHECK(!rules.useGrid && rules.placementJitter == 0.25f);
    CHECK(rules.allowedDensityRange.min == 0.1f && rules.allowedDensityRange.max == 0.9f);
    CHECK(rules.scaling == TerrainGrassScaling::Free);
    CHECK(rules.scaleX.min == 1.5f && rules.scaleX.max == 2.0f);
    CHECK(rules.scaleY.min == 2.5f && rules.scaleY.max == 3.0f);
    CHECK(rules.scaleZ.min == 3.5f && rules.scaleZ.max == 4.0f);
    CHECK(rules.weightAttenuatesMaxScale && rules.maxScaleWeightAttenuation == 0.75f);
    CHECK(!rules.randomRotation && !rules.alignToSurface && !rules.alignToTriangleNormals);
}

} // namespace rocks::test::terrain_grass_placement_tests_file
