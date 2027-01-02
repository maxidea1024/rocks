// 메시의 점 줄이기 시험이다(Docs/Design/Foliage 17.6절, 17.10절).
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_reducing_file {

namespace {

using namespace plant_body;

bool Build(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
           PlantBody& body) noexcept {
    return static_cast<bool>(BuildPlantBody(settings, skeleton, nullptr, body));
}

// 가지의 고리들이 놓인 점의 수다. 막는 고리는 마지막 점의 것이다.
usize CountRings(const PlantBody& body, usize branch) noexcept {
    const PlantTrunkPart& part = body.mesh.parts[branch];
    usize count = 0;
    uint32 last = NumericLimits<uint32>::Max();
    for (usize at = part.firstVertex; at < part.firstVertex + part.vertexCount; ++at) {
        if (body.mesh.vertices[at].point != last) {
            last = body.mesh.vertices[at].point;
            ++count;
        }
    }

    return count;
}

// 안쪽의 점이 앞뒤로 조금씩 벗어난 줄기다.
void BuildCrookedPole(PlantSkeleton& skeleton, uint32 count) noexcept {
    BuildPole(skeleton, count);
    for (uint32 point = 1; point + 1 < count; ++point) {
        const float side = point % 2 == 0 ? 1.0f : -1.0f;
        skeleton.points[point].position.x = side * (1.0f + static_cast<float>(point));
    }
}

} // namespace

TEST(PlantReducing_StraightBranchKeepsItsEnds) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 9);
    PlantMeshBuilderSettings settings = PlainSettings();
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(CountRings(body, 0) == 9);
    settings.details.segmentReduction = 0.2f;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(CountRings(body, 0) == 2);
    // 뼈대의 점은 그대로 남는다.
    CHECK(body.skeleton.points.Size() == 9);
}

TEST(PlantReducing_LeaningBranchIsStraightToo) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 9);
    for (PlantPoint& point : skeleton.points) {
        point.position = Vec3(0.31f, 0.77f, 0.56f) * point.lengthFromRoot + Vec3(50.3f, 9.1f, 0.0f);
    }

    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 0.2f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(CountRings(body, 0) == 2);
}

TEST(PlantReducing_AttachedPointsStay) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 1.0f;
    settings.details.pointRemoval = 0.1f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 줄기에는 붙은 점 1과 2가 남고, 번호 2의 가지에는 점 4가 남는다.
    CHECK(CountRings(body, 0) == 4);
    CHECK(CountRings(body, 1) == 3);
    CHECK(CountRings(body, 2) == 2);
}

TEST(PlantReducing_RemovedPointsLieOnTheSegment) {
    PlantSkeleton skeleton(TestAllocator());
    BuildCrookedPole(skeleton, 9);
    for (uint32 point = 0; point < 9; ++point) {
        skeleton.points[point].radius = point % 2 == 0 ? 3.0f : 2.0f;
    }

    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 1.0f;
    settings.details.retentionImpact = 0.0f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    REQUIRE(CountRings(body, 0) < 9);
    Array<bool> isKept(TestAllocator());
    REQUIRE(isKept.TryResize(9));
    for (const PlantTrunkVertex& vertex : body.mesh.vertices) {
        isKept[vertex.point] = true;
    }

    usize start = 0;
    for (usize end = 1; end < 9; ++end) {
        if (!isKept[end]) {
            continue;
        }

        const PlantPoint& from = body.skeleton.points[start];
        const PlantPoint& to = body.skeleton.points[end];
        for (usize at = start + 1; at < end; ++at) {
            const PlantPoint& point = body.skeleton.points[at];
            const float along = static_cast<float>(at - start) / static_cast<float>(end - start);
            CHECK(Distance(point.position, Lerp(from.position, to.position, along)) < 1.0e-3f);
            CHECK(math::IsNearlyEqual(point.radius, math::Lerp(from.radius, to.radius, along),
                                      1.0e-4f));
        }

        start = end;
    }
}

TEST(PlantReducing_LongestAndShortestSegments) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 11);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 1.0f;
    settings.details.longestSegment = 350.0f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 0, 300, 600, 900, 1,000이다. 350을 넘지 않는다.
    CHECK(CountRings(body, 0) == 5);
    settings.details.segmentReduction = 0.0f;
    settings.details.shortestSegment = 250.0f;
    REQUIRE(Build(settings, skeleton, body));
    // 0, 300, 600, 900, 1,000이다. 끝은 가까워도 남는다.
    CHECK(CountRings(body, 0) == 5);
}

TEST(PlantReducing_EachRetentionChangesTheResult) {
    PlantSkeleton skeleton(TestAllocator());
    BuildCrookedPole(skeleton, 9);
    // 껍질에 부피가 생기도록 가지를 둔다.
    const uint32 side[] = {4, AddPoint(skeleton, Vec3(300.0f, 0.0f, 400.0f), 1.0f, 700.0f)};
    const uint32 other[] = {4, AddPoint(skeleton, Vec3(0.0f, 300.0f, 400.0f), 1.0f, 700.0f)};
    AddBranch(skeleton, 2, 1, 1, 2, side);
    AddBranch(skeleton, 3, 1, 1, 2, other);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.segmentReduction = 0.9f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    const usize plain = CountRings(body, 0);
    REQUIRE(plain < 9);
    float* const retentions[] = {&settings.details.hullRetention, &settings.details.trunkRetention,
                                 &settings.details.groundRetention,
                                 &settings.details.radiusRetention};
    for (float* retention : retentions) {
        *retention = 1.0f;
        REQUIRE(Build(settings, skeleton, body));
        CHECK(CountRings(body, 0) > plain);
        *retention = 0.0f;
    }
}

TEST(PlantReducing_FlatPlantHasNoHull) {
    PlantSkeleton skeleton(TestAllocator());
    BuildCrookedPole(skeleton, 9);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.hullRetention = 1.0f;
    settings.details.segmentReduction = 0.9f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 바깥의 값이 모두 1이라 아무 점도 빠지지 않는다.
    CHECK(CountRings(body, 0) == 9);
}

TEST(PlantReducing_ThickPointsSurvivePointRemoval) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 5, 10.0f);
    skeleton.points[1].radius = 10.0f;
    skeleton.points[2].radius = 4.0f;
    skeleton.points[3].radius = 2.0f;
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    // 기준은 0.05m다: 굵기 10은 0.1, 4는 0.04, 2는 0.02다.
    settings.details.pointRemoval = 0.05f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(CountRings(body, 0) == 3);
    settings.details.pointRemoval = 0.03f;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(CountRings(body, 0) == 4);
}

} // namespace rocks::test::plant_reducing_file
