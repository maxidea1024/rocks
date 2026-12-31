// 묻힌 표본점 거르기 시험(Docs/Design/Ignis 14.10.9·14.10.13절, 결정 IGD82): 덮개 밑의 점만
// 빠지는지, 양면·양면 덮개·모두 묻힌 texel의 규칙을 본다.
#include "BakeBruteForceQuery.h"
#include "BakeTraceTestScene.h"

#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_open_points_tests_file {

namespace {

constexpr uint32 SeedCount = 64;
constexpr float LidOffset = 300.0f;

BakeTexelPoint UpPoint(float x) noexcept {
    BakeTexelPoint point;
    point.position = Vec3(x, 0.0f, 0.0f);
    point.geometricNormal = Vec3::UnitZ();
    point.shadingNormal = Vec3::UnitZ();
    return point;
}

// 원점 가까이는 열려 있고 x = LidOffset 둘레는 높이 5의 판이 덮은 장면이다. 판의 앞면은 위다.
uint32 AddLid(BakeTraceTestScene& scene, bool isTwoSided) noexcept {
    constexpr float LidHeight = 5.0f;
    constexpr float LidHalfSize = 100.0f;
    BakeTestMaterial material;
    material.twoSided = isTwoSided;
    return scene.AddQuad(Vec3(LidOffset, 0.0f, LidHeight), Vec3::UnitX() * LidHalfSize,
                         Vec3::UnitY() * LidHalfSize, scene.AddMaterial(material));
}

} // namespace

TEST(BakeOpenPoints_DropsOnlyBuriedPoints) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddLid(scene, false);
    REQUIRE(scene.IsReady());
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);
    const BakeBruteForceQuery query(trace.Value());
    const BakeTexelPoint points[] = {UpPoint(LidOffset), UpPoint(0.0f), UpPoint(LidOffset + 10.0f),
                                     UpPoint(1.0f)};
    for (uint32 seed = 0; seed < SeedCount; ++seed) {
        const BakeOpenPoints open =
            FindOpenTexelPoints(trace.Value(), query, Span<const BakeTexelPoint>(points, 4),
                                BakeNoComponent, 0, false, seed);
        REQUIRE(open.count == 2);
        CHECK((open.IndexOf(0) == 1 && open.IndexOf(1) == 3 && open.IndexOf(2) == 1));

        // 뒷면 반구에는 덮개가 없다.
        CHECK(FindOpenTexelPoints(trace.Value(), query, Span<const BakeTexelPoint>(points, 4),
                                  BakeNoComponent, 0, true, seed)
                  .count == 4);
    }
}

TEST(BakeOpenPoints_KeepsAllWhenNothingIsOpen) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddLid(scene, false);
    REQUIRE(scene.IsReady());
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);
    const BakeBruteForceQuery query(trace.Value());
    const BakeTexelPoint points[] = {UpPoint(LidOffset), UpPoint(LidOffset + 5.0f)};
    for (uint32 count = 1; count <= 2; ++count) {
        const BakeOpenPoints open =
            FindOpenTexelPoints(trace.Value(), query, Span<const BakeTexelPoint>(points, count),
                                BakeNoComponent, 0, false, 7);
        REQUIRE(open.count == count);
        CHECK(open.IndexOf(count - 1) == count - 1);
    }
}

TEST(BakeOpenPoints_PackingKeepsThePoints) {
    // 고른 점의 모든 조합이다.
    for (uint32 bits = 1; bits < 1u << BakeMaxTexelPoints; ++bits) {
        const BakeOpenPoints open = UnpackBakeOpenPoints(static_cast<uint8>(bits));
        CHECK(PackBakeOpenPoints(open) == bits);
        for (uint32 index = 0; index < open.count; ++index) {
            CHECK((bits & (1u << open.indices[index])) != 0);
            CHECK((index == 0 || open.indices[index - 1] < open.indices[index]));
        }
    }

    CHECK(PackBakeOpenPoints(BakeOpenPoints{}) == 0);
}

TEST(BakeOpenPoints_TwoSidedCoverIsNotBurial) {
    // 양면 판 밑은 그늘일 뿐 물체 안이 아니다.
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddLid(scene, true);
    REQUIRE(scene.IsReady());
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    REQUIRE(trace);
    const BakeBruteForceQuery query(trace.Value());
    const BakeTexelPoint points[] = {UpPoint(LidOffset), UpPoint(0.0f)};
    CHECK(FindOpenTexelPoints(trace.Value(), query, Span<const BakeTexelPoint>(points, 2),
                              BakeNoComponent, 0, false, 7)
              .count == 2);
}

} // namespace rocks::ignis::test::bake_open_points_tests_file
