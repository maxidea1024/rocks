// 줄기의 단면과 변위의 시험이다(Docs/Design/Foliage 20.9절).
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

namespace rocks::test::plant_trunk_surface_file {

namespace {

using namespace plant_body;

Array<float> Values(Span<const float> values) noexcept {
    Array<float> out(TestAllocator());
    (void)out.TryAppend(values);
    return out;
}

// 고리마다 정점이 sides개이고 끝을 막지 않는 설정이다.
PlantMeshBuilderSettings SurfaceSettings(int32 sides) noexcept {
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.minDivisions = sides;
    settings.details.maxDivisions = sides;
    settings.details.addEndCaps = false;
    return settings;
}

void SetCurve(TangentCurve& curve, float start, float end) noexcept {
    curve = TangentCurve(TestAllocator());
    (void)curve.TryAddKey(0.0f, start);
    (void)curve.TryAddKey(1.0f, end);
}

// 축이 Z인 줄기의 정점이 축에서 떨어진 길이다.
float ReachOf(const PlantTrunkVertex& vertex) noexcept {
    return Vec3(vertex.position.x, vertex.position.y, 0.0f).Length();
}

Result<void> BuildSurface(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
                          PlantBody& body, const PlantBodySurface& surface) noexcept {
    return BuildPlantBody(settings, skeleton, nullptr, body, {}, surface);
}

} // namespace

TEST(PlantProfileShape_ClosedCurveGoesThroughItsValues) {
    PlantProfileShape shape(TestAllocator());
    CHECK(shape.At(0.3) == 1.0f);
    const float radii[] = {1.0f, 2.0f, 1.0f, 0.5f};
    REQUIRE(shape.Fill(Values(radii)));
    for (usize at = 0; at < 4; ++at) {
        const double turn = static_cast<double>(at) * 0.25;
        CHECK(shape.At(turn) == radii[at]);
        CHECK(shape.At(turn + 3.0) == radii[at]);
        CHECK(shape.At(turn - 5.0) == radii[at]);
    }

    // 처음과 끝이 이어진다.
    CHECK(math::IsNearlyEqual(shape.At(1.0 - 1.0e-6), shape.At(1.0e-6), 1.0e-4f));
    // 1과 2의 가운데: 접선이 0.75와 0이다.
    CHECK(math::IsNearlyEqual(shape.At(0.125), 1.5f + 0.75f / 8.0f, 1.0e-5f));
}

TEST(PlantProfileShape_NeverGoesBelowZero) {
    PlantProfileShape shape(TestAllocator());
    const float radii[] = {10.0f, 0.0f, 0.0f, 10.0f};
    REQUIRE(shape.Fill(Values(radii)));
    for (uint32 at = 0; at < 100; ++at) {
        CHECK(shape.At(at * 0.01) >= 0.0f);
    }

    const float two[] = {1.0f, 1.0f};
    CHECK(shape.Fill(Values(two)).Error() == ErrorCode::InvalidArgument);
    const float bad[] = {1.0f, platform::PlatformMath::QuietNaN<float>(), 1.0f};
    CHECK(shape.Fill(Values(bad)).Error() == ErrorCode::InvalidArgument);
    CHECK(shape.At(0.0) == 10.0f);
}

TEST(PlantProfileShape_SparseVerticesReadTheAverage) {
    PlantProfileShape shape(TestAllocator());
    Array<float> radii(TestAllocator());
    REQUIRE(radii.TryResize(64));
    for (usize at = 0; at < 64; ++at) {
        radii[at] = at % 2 == 0 ? 0.5f : 1.5f;
    }

    REQUIRE(shape.Fill(Move(radii)));
    for (uint32 at = 0; at < 8; ++at) {
        // 한 점만 읽으면 늘 0.5다.
        CHECK(shape.At(at * 0.125) == 0.5f);
        CHECK(math::IsNearlyEqual(shape.Around(at * 0.125, 0.125), 1.0f, 0.1f));
        CHECK(shape.Around(at * 0.125, 1.0 / 64.0) == 0.5f);
    }
}

TEST(PlantHeightMap_ReadsBetweenTexelsAndWraps) {
    PlantHeightMap map(TestAllocator());
    CHECK(map.IsEmpty() && map.Sample(Vec2(0.5f, 0.5f), 0) == 0.0f);
    const float texels[] = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
    REQUIRE(map.Fill(4, 2, Values(texels)));
    CHECK(map.Sample(Vec2(0.125f, 0.25f), 0) == 0.0f);
    CHECK(map.Sample(Vec2(0.25f, 0.25f), 0) == 0.5f);
    CHECK(map.Sample(Vec2(0.125f, 0.5f), 0) == 2.0f);
    // 왼쪽 가장자리는 오른쪽 끝과 섞인다.
    CHECK(map.Sample(Vec2(0.0f, 0.25f), 0) == 1.5f);
    CHECK(map.Sample(Vec2(3.25f, -1.75f), 0) == 0.5f);
    CHECK(map.Sample(Vec2(-0.875f, 0.25f), 0) == 0.0f);
    CHECK(map.Sample(Vec2(platform::PlatformMath::QuietNaN<float>(), 0.0f), 0) == 0.0f);

    // 4칸을 한 칸에 하나, 둘, 넷씩 건너뛸 때다.
    CHECK(map.LevelFor(0.25f) == 0);
    CHECK(map.LevelFor(0.5f) == 1);
    CHECK(map.LevelFor(-0.5f) == 1);
    CHECK(map.LevelFor(1.0f) == 2);
    CHECK(map.LevelFor(100.0f) == 2);
    CHECK(map.Sample(Vec2(0.25f, 0.5f), 1) == 2.5f);
    CHECK(map.Sample(Vec2(0.9f, 0.1f), 2) == 3.5f);
}

TEST(PlantHeightMap_KeepsTheAverageOfOddAndLargeImages) {
    PlantHeightMap map(TestAllocator());
    const float three[] = {3.0f, 6.0f, 9.0f};
    REQUIRE(map.Fill(3, 1, Values(three)));
    CHECK(map.Sample(Vec2(), map.LevelFor(1.0f)) == 6.0f);

    const ContentHash small = map.Hash();
    Array<float> wide(TestAllocator());
    REQUIRE(wide.TryResize(usize{PlantHeightMap::MaxSide} * 2));
    for (usize at = 0; at < wide.Size(); ++at) {
        wide[at] = at % 2 == 0 ? 0.0f : 1.0f;
    }

    REQUIRE(map.Fill(PlantHeightMap::MaxSide * 2, 1, Move(wide)));
    CHECK(map.Sample(Vec2(0.3f, 0.0f), 0) == 0.5f);
    CHECK(!(map.Hash() == small));
    CHECK(map.Fill(0, 1, Values({})).Error() == ErrorCode::InvalidArgument);
    CHECK(map.Fill(2, 2, Values(three)).Error() == ErrorCode::InvalidArgument);
}

TEST(PlantTrunkSurface_ProfileFadesAlongTheTrunk) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    KeepSectionsWhole(skeleton);
    PlantProfileShape shape(TestAllocator());
    const float radii[] = {1.5f, 1.0f, 0.5f, 1.0f};
    REQUIRE(shape.Fill(Values(radii)));
    PlantMeshBuilderSettings settings = SurfaceSettings(4);
    settings.profile.scale = 2.0f;
    PlantBody body(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, body, {.shape = &shape}));
    REQUIRE(body.mesh.vertices.Size() == 15 && HasGoodTriangles(body.mesh));
    for (usize at = 0; at < 5; ++at) {
        const float shaped = radii[at % 4] * 2.0f;
        CHECK(math::IsNearlyEqual(ReachOf(body.mesh.vertices[at]), 2.0f * shaped, 1.0e-5f));
        // 가운데는 반만 걸린다.
        CHECK(math::IsNearlyEqual(ReachOf(body.mesh.vertices[5 + at]), 1.0f + shaped, 1.0e-5f));
        CHECK(math::IsNearlyEqual(ReachOf(body.mesh.vertices[10 + at]), 2.0f, 1.0e-5f));
    }
}

TEST(PlantTrunkSurface_TurningTheTextureKeepsTheShape) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    KeepSectionsWhole(skeleton);
    PlantProfileShape shape(TestAllocator());
    const float radii[] = {2.0f, 1.0f, 0.5f, 1.0f};
    REQUIRE(shape.Fill(Values(radii)));
    PlantMeshBuilderSettings settings = SurfaceSettings(4);
    PlantBody straight(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, straight, {.shape = &shape}));
    settings.materials.layers[0].uOffset = 0.25f;
    PlantBody turned(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, turned, {.shape = &shape}));
    // 이음매가 −4분의 1바퀴 돈다. 같은 자리의 정점은 그대로다.
    for (usize at = 0; at < 4; ++at) {
        const Vec3& before = straight.mesh.vertices[at].position;
        const Vec3& after = turned.mesh.vertices[(at + 1) % 4].position;
        CHECK((before - after).Length() < 1.0e-4f);
    }
}

TEST(PlantTrunkSurface_ProfileSkipsBranchesUnlessAsked) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    const uint32 points[] = {1, AddPoint(skeleton, Vec3(100.0f, 0.0f, 100.0f), 1.0f, 200.0f)};
    AddBranch(skeleton, 2, 1, 1, 2, points);
    KeepSectionsWhole(skeleton);
    PlantProfileShape shape(TestAllocator());
    const float radii[] = {2.0f, 2.0f, 2.0f};
    REQUIRE(shape.Fill(Values(radii)));
    PlantMeshBuilderSettings settings = SurfaceSettings(6);
    SetCurve(settings.profile.falloff, 1.0f, 1.0f);
    PlantBody plain(TestAllocator());
    PlantBody trunk(TestAllocator());
    PlantBody all(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, plain, {}));
    REQUIRE(BuildSurface(settings, skeleton, trunk, {.shape = &shape}));
    settings.profile.isOnBranches = true;
    REQUIRE(BuildSurface(settings, skeleton, all, {.shape = &shape}));
    const usize first = plain.mesh.parts[1].firstVertex;
    CHECK(!(trunk.mesh.vertices[0] == plain.mesh.vertices[0]));
    CHECK(trunk.mesh.vertices[first] == plain.mesh.vertices[first]);
    CHECK(!(all.mesh.vertices[first] == plain.mesh.vertices[first]));
}

TEST(PlantTrunkSurface_FlatProfileDoesNotFoldTheTrunk) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    PlantProfileShape shape(TestAllocator());
    const float radii[] = {0.0f, 0.0f, 0.0f, 0.0f};
    REQUIRE(shape.Fill(Values(radii)));
    PlantMeshBuilderSettings settings = SurfaceSettings(8);
    settings.details.addEndCaps = true;
    SetCurve(settings.profile.falloff, 1.0f, 1.0f);
    PlantBody body(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, body, {.shape = &shape}));
    CHECK(HasGoodTriangles(body.mesh));
    CHECK(math::IsNearlyEqual(ReachOf(body.mesh.vertices[0]), 0.1f, 1.0e-5f));
}

TEST(PlantTrunkSurface_HeightsFollowTheTexture) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    skeleton.points[1].radius = 1.0f;
    KeepSectionsWhole(skeleton);
    PlantHeightMap heights(TestAllocator());
    const float texels[] = {0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    REQUIRE(heights.Fill(4, 2, Values(texels)));
    PlantMeshBuilderSettings settings = SurfaceSettings(4);
    settings.displacement.strength = 3.0f;
    settings.displacement.midpoint = 0.25f;
    settings.displacement.uvScale = Vec2(2.0f, 0.5f);
    settings.materials.layers[0].uRange = Interval<float>(0.125f, 0.625f);
    settings.materials.layers[0].vOffset = 0.3f;
    PlantBody body(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, body, {.heights = &heights}));
    REQUIRE(body.mesh.vertices.Size() == 15 && HasGoodTriangles(body.mesh));
    const uint32 level = heights.LevelFor(0.25f);
    for (usize at = 0; at < 15; ++at) {
        const PlantTrunkVertex& vertex = body.mesh.vertices[at];
        const float radius = at / 5 == 1 ? 1.0f : 2.0f;
        // 이음매의 둘째 정점은 첫 정점과 같은 자리다.
        const Vec2& uv = body.mesh.vertices[at % 5 == 4 ? at - 4 : at].uvs[0];
        const float height = heights.Sample(Vec2(uv.x * 2.0f, uv.y * 0.5f), level);
        const float expected = radius + 3.0f * (height - 0.25f) * radius * 0.5f;
        CHECK(math::IsNearlyEqual(ReachOf(vertex), expected, 1.0e-4f));
    }
}

TEST(PlantTrunkSurface_HeightsStopAfterTheLastGeneration) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    const uint32 points[] = {1, AddPoint(skeleton, Vec3(100.0f, 0.0f, 100.0f), 1.0f, 200.0f)};
    AddBranch(skeleton, 2, 1, 1, 2, points);
    KeepSectionsWhole(skeleton);
    PlantHeightMap heights(TestAllocator());
    const float texels[] = {1.0f};
    REQUIRE(heights.Fill(1, 1, Values(texels)));
    PlantMeshBuilderSettings settings = SurfaceSettings(6);
    PlantBody plain(TestAllocator());
    PlantBody trunk(TestAllocator());
    PlantBody all(TestAllocator());
    REQUIRE(BuildSurface(settings, skeleton, plain, {}));
    REQUIRE(BuildSurface(settings, skeleton, trunk, {.heights = &heights}));
    settings.displacement.lastGeneration = 2;
    settings.displacement.strength = -1.0f;
    REQUIRE(BuildSurface(settings, skeleton, all, {.heights = &heights}));
    const usize first = plain.mesh.parts[1].firstVertex;
    CHECK(math::IsNearlyEqual(ReachOf(trunk.mesh.vertices[0]), 2.5f, 1.0e-5f));
    CHECK(trunk.mesh.vertices[first] == plain.mesh.vertices[first]);
    CHECK(math::IsNearlyEqual(ReachOf(all.mesh.vertices[0]), 1.0f, 1.0e-5f));
    CHECK(!(all.mesh.vertices[first] == plain.mesh.vertices[first]));
}

} // namespace rocks::test::plant_trunk_surface_file
