// 줄기 메시와 머티리얼의 시험이다(Docs/Design/Foliage 17.7절, 17.10절).
#include "../Private/Body/PlantBodyWork.h"
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Platform/Atomics.h>

namespace rocks::test::plant_trunk_mesh_file {

namespace {

using namespace plant_body;

Result<void> Build(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
                   PlantBody& body) noexcept {
    return BuildPlantBody(settings, skeleton, nullptr, body);
}

// 고리의 정점 수가 늘 count인 설정이다.
PlantMeshBuilderSettings RoundSettings(int32 count) noexcept {
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.minDivisions = count;
    settings.details.maxDivisions = count;
    return settings;
}

Result<void> SetLayers(PlantMeshBuilderSettings& settings, usize count) noexcept {
    settings.materials.layers.Clear();
    for (usize at = 0; at < count; ++at) {
        PlantMaterialLayer layer(TestAllocator());
        layer.material.asset = AssetId{Guid{1, at + 1}};
        if (auto added = settings.materials.layers.TryPushBack(Move(layer)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

TEST(PlantTrunkMesh_PoleIsATubeWithACap) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    KeepSectionsWhole(skeleton);
    PlantBody body(TestAllocator());
    PlantMeshBuilderSettings settings = RoundSettings(4);
    settings.details.addEndCaps = false;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.vertices.Size() == 10);
    CHECK(body.mesh.indices.Size() == 8 * 3);
    CHECK(HasGoodTriangles(body.mesh));
    settings.details.addEndCaps = true;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.vertices.Size() == 25);
    CHECK(body.mesh.indices.Size() == (8 + 8 + 8 + 4) * 3);
    CHECK(HasGoodTriangles(body.mesh));
    // 막는 끝은 마지막 점에서 0.65625 × 굵기만큼 위다.
    CHECK(math::IsNearlyEqual(body.mesh.vertices[24].position.z, 100.0f + 1.3125f, 1.0e-4f));
    CHECK(body.mesh.vertices[24].normal == Vec3(0.0f, 0.0f, 1.0f));
}

TEST(PlantTrunkMesh_FacesAndNormalsLookOut) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBody body(TestAllocator());
    REQUIRE(Build(PlainSettings(), skeleton, body));
    REQUIRE(HasGoodTriangles(body.mesh));
    for (const PlantTrunkVertex& vertex : body.mesh.vertices) {
        CHECK(math::IsNearlyEqual(vertex.normal.Length(), 1.0f, 1.0e-4f));
    }

    const PlantTrunkPart& trunk = body.mesh.parts[0];
    for (usize at = trunk.firstIndex; at < trunk.firstIndex + trunk.indexCount; at += 3) {
        const Vec3& a = body.mesh.vertices[body.mesh.indices[at]].position;
        const Vec3& b = body.mesh.vertices[body.mesh.indices[at + 1]].position;
        const Vec3& c = body.mesh.vertices[body.mesh.indices[at + 2]].position;
        // 엔진의 앞면이다. 줄기의 축에서 바깥을 본다.
        const Vec3 front = Cross(c - a, b - a);
        CHECK(Dot(front, (a + b + c) / 3.0f - Vec3(0.0f, 0.0f, a.z - 1.0f)) > 0.0f);
    }
}

TEST(PlantTrunkMesh_SeamVerticesMatch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = RoundSettings(5);
    settings.details.addEndCaps = false;
    settings.materials.layers[0].uOffset = 0.3f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    REQUIRE(body.mesh.vertices.Size() == 12);
    const PlantTrunkVertex& first = body.mesh.vertices[0];
    const PlantTrunkVertex& last = body.mesh.vertices[5];
    CHECK(first.position == last.position);
    CHECK(first.normal == last.normal);
    CHECK(first.uvs[0].x == 1.0f);
    CHECK(last.uvs[0].x == 0.0f);

    PlantBody straight(TestAllocator());
    settings.materials.layers[0].uOffset = 0.0f;
    REQUIRE(Build(settings, skeleton, straight));
    // 이음매가 −0.3바퀴 돈다.
    const float cosine = Dot(first.position, straight.mesh.vertices[0].position) / 4.0f;
    CHECK(math::IsNearlyEqual(cosine, math::Cos(0.3f * math::TwoPi<float>), 1.0e-4f));
}

TEST(PlantTrunkMesh_RingsOfDifferentCountsJoin) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    skeleton.points[1].radius = 1.0f;
    skeleton.points[2].radius = 0.0f;
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.minDivisions = 3;
    settings.details.maxDivisions = 8;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 고리는 8, 5.5를 반올림한 6, 3이고 끝의 굵기가 0이라 막지 않는다.
    CHECK(body.mesh.vertices.Size() == 9 + 7 + 4);
    CHECK(body.mesh.indices.Size() == (8 + 6 + 6) * 3);
    CHECK(HasGoodTriangles(body.mesh));
}

TEST(PlantTrunkMesh_EmptyBranchesHaveNoVertices) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3, 0.0f);
    const uint32 single[] = {1};
    AddBranch(skeleton, 2, 1, 1, 2, single);
    PlantBody body(TestAllocator());
    REQUIRE(Build(PlainSettings(), skeleton, body));
    CHECK(body.mesh.vertices.IsEmpty());
    CHECK(body.mesh.parts.Size() == 2);

    PlantSkeleton empty(TestAllocator());
    REQUIRE(Build(PlainSettings(), empty, body));
    CHECK(body.mesh.parts.IsEmpty());
    CHECK(body.materials.Size() == 1);
}

TEST(PlantTrunkMesh_FoldedAndRepeatedPointsStayFinite) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 6);
    // 꼭 뒤로 접히고, 같은 자리에 점이 둘이고, 같은 자리에서 굵기만 다르다.
    skeleton.points[2].position = Vec3();
    skeleton.points[3].position = Vec3();
    skeleton.points[4].position = Vec3();
    skeleton.points[4].radius = 1.0f;
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = RoundSettings(6);
    settings.details.addEndCaps = false;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 점 3의 고리는 점 2와 같아 만들지 않는다.
    CHECK(body.mesh.vertices.Size() == 5 * 7);
    for (const PlantTrunkVertex& vertex : body.mesh.vertices) {
        CHECK(vertex.position.IsFinite());
        CHECK(math::IsNearlyEqual(vertex.normal.Length(), 1.0f, 1.0e-3f));
    }
}

TEST(PlantTrunkMesh_TexturesFollowTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    PlantMeshBuilderSettings settings = RoundSettings(4);
    settings.details.addEndCaps = false;
    PlantMaterialLayer& layer = settings.materials.layers[0];
    layer.uRange = Interval<float>(0.25f, 0.75f);
    layer.vScale = 2.0f;
    layer.vOffset = 1.0f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 마디 하나는 100 ÷ (2π × 2)이고, 배율 2와 폭 0.5를 곱한다.
    const float section = 100.0f / (math::TwoPi<float> * 2.0f);
    const PlantTrunkVertex& middle = FirstVertexOfPoint(body, 0, 1);
    CHECK(math::IsNearlyEqual(middle.uvs[0].x, 0.75f, 1.0e-6f));
    CHECK(math::IsNearlyEqual(middle.uvs[0].y, 1.0f - section, 1.0e-4f));
    CHECK(math::IsNearlyEqual(middle.uvs[1].y, 1.0f - section, 1.0e-4f));
    CHECK(math::IsNearlyEqual(middle.uvs[2].x, 1.0f, 1.0e-6f));
    CHECK(middle.uvs[2].y == 1.0f);

    layer.vMode = PlantMaterialTiling::Fit;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(math::IsNearlyEqual(FirstVertexOfPoint(body, 0, 1).uvs[0].y, -0.5f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(FirstVertexOfPoint(body, 0, 2).uvs[0].y, -1.0f, 1.0e-5f));
}

TEST(PlantTrunkMesh_GenerationMovesTheCell) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBody body(TestAllocator());
    REQUIRE(Build(PlainSettings(), skeleton, body));
    CHECK(body.mesh.vertices[body.mesh.parts[0].firstVertex].uvs[0].x == 1.0f);
    CHECK(body.mesh.vertices[body.mesh.parts[1].firstVertex].uvs[0].x == 2.0f);
    CHECK(body.mesh.vertices[body.mesh.parts[3].firstVertex].uvs[0].x == 3.0f);
    // 끝눈의 세대가 먼저다: 갈라진 줄기는 1세대다.
    AddGrowth(skeleton);
    skeleton.growth[5].development.generation = 1;
    REQUIRE(Build(PlainSettings(), skeleton, body));
    CHECK(body.mesh.vertices[body.mesh.parts[1].firstVertex].uvs[0].x == 1.0f);
}

TEST(PlantTrunkMesh_LayersFollowTheGeneration) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    PlantBody body(TestAllocator());
    REQUIRE(SetLayers(settings, 2));
    REQUIRE(Build(settings, skeleton, body));
    REQUIRE(body.materials.Size() == 2);
    CHECK(body.mesh.parts[0].slot == 0);
    CHECK(body.mesh.parts[1].slot == 1);
    CHECK(body.mesh.parts[3].slot == 1);

    // 항목이 다섯이면 세 세대가 1, 3, 5번째를 쓴다. 쓰이지 않은 슬롯도 남는다.
    REQUIRE(SetLayers(settings, 5));
    settings.materials.spread = PlantMaterialSpread::Fit;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.materials.Size() == 5);
    CHECK(body.mesh.parts[1].slot == 2);
    CHECK(body.mesh.parts[3].slot == 4);

    settings.materials.spread = PlantMaterialSpread::Clamp;
    settings.materials.generationOffset = 3;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.parts[0].slot == 3);
    CHECK(body.mesh.parts[3].slot == 4);
}

TEST(PlantTrunkMesh_SingleGenerationFitsTheFirstLayer) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    PlantMeshBuilderSettings settings = PlainSettings();
    REQUIRE(SetLayers(settings, 3));
    settings.materials.spread = PlantMaterialSpread::Fit;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.parts[0].slot == 0);
}

TEST(PlantTrunkMesh_SameMaterialSharesASlot) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    REQUIRE(SetLayers(settings, 3));
    settings.materials.layers[2].material.asset = settings.materials.layers[0].material.asset;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.materials.Size() == 2);
    CHECK(body.mesh.parts[3].slot == 0);
    settings.materials.layers.Clear();
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.materials.Size() == 1);
}

TEST(PlantTrunkMesh_AgeAndRadiusPickLayers) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    REQUIRE(SetLayers(settings, 3));
    settings.materials.mode = PlantMaterialMode::Radius;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    // 굵은 줄기가 첫 항목이고 가장 가는 가지가 마지막이다.
    CHECK(body.mesh.parts[0].slot == 0);
    CHECK(body.mesh.parts[3].slot == 2);

    settings.materials.mode = PlantMaterialMode::Age;
    const auto built = Build(settings, skeleton, body);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::NotReady);
    AddGrowth(skeleton);
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.parts[0].slot == 0);
    CHECK(body.mesh.parts[1].slot == 1);
    CHECK(body.mesh.parts[3].slot == 2);
}

TEST(PlantTrunkMesh_RandomOffsetsFollowTheKey) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    for (PlantBranch& branch : skeleton.branches) {
        branch.key = branch.number * 77;
    }

    PlantMeshBuilderSettings settings = PlainSettings();
    settings.materials.layers[0].vOffsetRandom = 1.0f;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    const float low = body.mesh.vertices[body.mesh.parts[1].firstVertex].uvs[0].y;
    const float high = body.mesh.vertices[body.mesh.parts[2].firstVertex].uvs[0].y;
    CHECK(low != high);
    skeleton.branches[2].key = 1234567;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.vertices[body.mesh.parts[1].firstVertex].uvs[0].y == low);
    CHECK(body.mesh.vertices[body.mesh.parts[2].firstVertex].uvs[0].y != high);

    // 앞의 가지가 빠져도 뒤의 가지는 그대로다.
    const float twig = body.mesh.vertices[body.mesh.parts[3].firstVertex].uvs[0].y;
    PlantSkeleton fewer(TestAllocator());
    BuildPole(fewer, 4);
    const uint32 lowPoints[] = {1, AddPoint(fewer, Vec3(50.0f, 0.0f, 100.0f), 2.0f, 150.0f),
                                AddPoint(fewer, Vec3(100.0f, 0.0f, 100.0f), 1.0f, 200.0f)};
    const uint32 twigPoints[] = {4, AddPoint(fewer, Vec3(50.0f, 50.0f, 100.0f), 1.0f, 200.0f)};
    AddBranch(fewer, 2, 1, 1, 2, lowPoints);
    AddBranch(fewer, 4, 2, 1, 3, twigPoints);
    for (PlantBranch& branch : fewer.branches) {
        branch.key = branch.number * 77;
    }

    REQUIRE(Build(settings, fewer, body));
    CHECK(body.mesh.vertices[body.mesh.parts[2].firstVertex].uvs[0].y == twig);
}

// 줄이며 빠진 점의 굵기가 바뀌어도 고르는 항목은 그대로다.
TEST(PlantTrunkMesh_ReductionKeepsTheLayers) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3, 3.0f);
    skeleton.points[1].radius = 8.0f;
    const uint32 side[] = {2, AddPoint(skeleton, Vec3(50.0f, 0.0f, 200.0f), 3.0f, 250.0f)};
    AddBranch(skeleton, 2, 1, 1, 2, side);
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    REQUIRE(SetLayers(settings, 2));
    settings.materials.mode = PlantMaterialMode::Radius;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    const usize vertices = body.mesh.vertices.Size();
    CHECK(body.mesh.parts[0].slot == 1);
    settings.details.segmentReduction = 0.2f;
    REQUIRE(Build(settings, skeleton, body));
    CHECK(body.mesh.vertices.Size() < vertices);
    CHECK(body.mesh.parts[0].slot == 1);
}

// 밑의 둘레 말고는 모서리마다 삼각형이 꼭 둘이다.
TEST(PlantTrunkMesh_EveryEdgeJoinsTwoTriangles) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    skeleton.points[1].radius = 1.0f;
    skeleton.points[2].radius = 0.5f;
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.minDivisions = 3;
    settings.details.maxDivisions = 8;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));

    struct Edge {
        Vec3 from;
        Vec3 to;
    };

    Array<Edge> edges(TestAllocator());
    for (usize at = 0; at < body.mesh.indices.Size(); at += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 from = body.mesh.indices[at + corner];
            const uint32 to = body.mesh.indices[at + (corner + 1) % 3];
            REQUIRE(edges.TryPushBack(
                Edge{body.mesh.vertices[from].position, body.mesh.vertices[to].position}));
        }
    }

    usize open = 0;
    for (const Edge& edge : edges) {
        usize same = 0;
        usize opposite = 0;
        for (const Edge& other : edges) {
            same += edge.from == other.from && edge.to == other.to ? 1 : 0;
            opposite += edge.from == other.to && edge.to == other.from ? 1 : 0;
        }

        CHECK(same == 1 && opposite <= 1);
        if (opposite == 0) {
            ++open;
            CHECK(edge.from.z == 0.0f && edge.to.z == 0.0f);
        }
    }

    CHECK(open == 8);
}

TEST(PlantTrunkMesh_NarrowRangeKeepsV) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = RoundSettings(4);
    settings.details.addEndCaps = false;
    settings.materials.layers[0].uRange = Interval<float>(0.5f, 0.5f);
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    const PlantTrunkVertex& top = FirstVertexOfPoint(body, 0, 1);
    CHECK(top.uvs[0].x == 0.5f);
    CHECK(math::IsNearlyEqual(top.uvs[0].y, -100.0f / (math::TwoPi<float> * 2.0f), 1.0e-4f));
}

TEST(PlantTrunkMesh_LaterLayerMayFit) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.addEndCaps = false;
    REQUIRE(SetLayers(settings, 2));
    settings.materials.layers[1].vMode = PlantMaterialTiling::Fit;
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(math::IsNearlyEqual(FirstVertexOfPoint(body, 1, 5).uvs[0].y, -1.0f, 1.0e-5f));
    CHECK(!math::IsNearlyEqual(FirstVertexOfPoint(body, 0, 3).uvs[0].y, -1.0f, 1.0e-3f));
}

// 눈의 위쪽이 가지와 나란하면 다른 방향에서 돌기 시작한다.
TEST(PlantTrunkMesh_UpAlongTheBranchIsFine) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    AddGrowth(skeleton);
    for (PlantBudGrowth& growth : skeleton.growth) {
        growth.directions.up = Vec3::Up();
    }

    PlantBody body(TestAllocator());
    REQUIRE(Build(RoundSettings(4), skeleton, body));
    CHECK(HasGoodTriangles(body.mesh));
    const Vec3 first = body.mesh.vertices[0].position;
    CHECK(math::IsNearlyEqual(first.Length(), 2.0f, 1.0e-4f));
    CHECK(math::IsNearlyEqual(first.z, 0.0f, 1.0e-4f));
}

// 반으로 줄이면 0이 되는 굵기의 끝은 막지 않는다.
TEST(PlantTrunkMesh_VanishingTipHasNoCap) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    skeleton.points[1].radius = 1.4e-45f;
    KeepSectionsWhole(skeleton);
    PlantBody body(TestAllocator());
    REQUIRE(Build(RoundSettings(4), skeleton, body));
    CHECK(body.mesh.vertices.Size() == 10);
    CHECK(body.mesh.indices.Size() == 8 * 3);
}

TEST(PlantTrunkMesh_SettingsAtTheirLimitsStayFinite) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantMeshBuilderSettings settings(TestAllocator());
    settings.details.skeletonResolution = 100;
    settings.details.maxDivisions = 1024;
    settings.details.segmentReduction = 1.0f;
    settings.details.pointRemoval = 0.1f;
    settings.details.hullRetention = 1.0f;
    settings.details.trunkRetention = 1.0f;
    settings.details.groundRetention = 1.0f;
    settings.details.radiusRetention = 1.0f;
    settings.details.retentionImpact = 5.0f;
    REQUIRE(settings.radius.generationScales.TryPushBack(100.0f));
    PlantShapingEntry entry;
    entry.noiseStrength = 200.0f;
    entry.noiseFrequency = 1.0f;
    entry.noiseSeed = NumericLimits<int32>::Max();
    entry.smoothness = 1.0f;
    REQUIRE(settings.shaping.entries.TryPushBack(entry));
    PlantMaterialLayer& layer = settings.materials.layers[0];
    layer.vScale = 1000.0f;
    layer.vOffset = -1000.0f;
    layer.vOffsetRandom = 1000.0f;
    layer.uOffset = -1000.0f;
    layer.uOffsetRandom = 1000.0f;
    layer.uRange = Interval<float>(-1000.0f, 1000.0f);
    PlantBody body(TestAllocator());
    REQUIRE(Build(settings, skeleton, body));
    CHECK(IsValidSkeleton(body.skeleton));
    bool isFinite = !body.mesh.vertices.IsEmpty();
    for (const PlantTrunkVertex& vertex : body.mesh.vertices) {
        isFinite = isFinite && vertex.position.IsFinite() && vertex.normal.IsFinite() &&
                   math::IsFinite(vertex.uvs[0].x) && math::IsFinite(vertex.uvs[0].y) &&
                   math::IsFinite(vertex.uvs[1].y);
    }

    CHECK(isFinite);

    // 범위를 넘은 칸은 거부한다. 폭이 무한해진다.
    layer.uRange = Interval<float>(-3.0e38f, 3.0e38f);
    const auto refused = Build(settings, skeleton, body);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
}

// 일을 시작한 뒤에 취소해도 묶음 하나만 더 하고 멈춘다.
TEST(PlantBodyWork_StopsBetweenBatches) {
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    for (WorkerScheduler* const used : {static_cast<WorkerScheduler*>(nullptr), &scheduler}) {
        auto source = CancelSource::Create(TestAllocator());
        REQUIRE(source);
        const CancelToken token = source.Value().Token();
        const PlantBodyWork work{TestAllocator(), used, token};
        uint32 calls = 0;
        const auto stopped =
            work.ForEach(100000, 2, [&](usize begin, usize end) noexcept -> ErrorCode {
                CHECK(end - begin <= 2);
                platform::AtomicFetchAdd(&calls, 1);
                source.Value().Cancel();
                return ErrorCode::None;
            });
        REQUIRE(!stopped);
        CHECK(stopped.Error() == ErrorCode::Cancelled);
        // 부르는 스레드와 worker 셋이 이미 시작한 것뿐이다.
        CHECK(calls >= 1 && calls <= 4);
    }
}

TEST(PlantTrunkMesh_WorkersGiveTheSameMesh) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 40);
    for (uint32 at = 1; at < 39; ++at) {
        const float angle = static_cast<float>(at);
        const Vec3 tip(200.0f * math::Cos(angle), 200.0f * math::Sin(angle),
                       100.0f * static_cast<float>(at) + 80.0f);
        const uint32 points[] = {
            at, AddPoint(skeleton, tip, 1.0f, 100.0f * static_cast<float>(at) + 215.0f)};
        AddBranch(skeleton, at + 1, 1, 1, 2, points);
    }

    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.skeletonResolution = 4;
    settings.details.hullRetention = 0.5f;
    settings.details.trunkRetention = 0.5f;
    settings.details.segmentReduction = 0.3f;
    PlantBody alone(TestAllocator());
    REQUIRE(Build(settings, skeleton, alone));
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    PlantBody shared(TestAllocator());
    REQUIRE(BuildPlantBody(settings, skeleton, &scheduler, shared));
    CHECK(!alone.mesh.vertices.IsEmpty());
    CHECK(IsSameMesh(alone.mesh, shared.mesh));
    CHECK(alone.skeleton.points == shared.skeleton.points);
    CHECK(IsValidSkeleton(shared.skeleton));
}

TEST(PlantTrunkMesh_FailureKeepsTheBody) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    PlantBody body(TestAllocator());
    PlantMeshBuilderSettings settings = PlainSettings();
    REQUIRE(Build(settings, skeleton, body));
    const usize vertices = body.mesh.vertices.Size();

    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    const auto stopped = BuildPlantBody(settings, skeleton, nullptr, body, source.Value().Token());
    REQUIRE(!stopped);
    CHECK(stopped.Error() == ErrorCode::Cancelled);
    settings.details.minDivisions = 2;
    const auto refused = Build(settings, skeleton, body);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    skeleton.points[1].radius = -1.0f;
    CHECK(!Build(PlainSettings(), skeleton, body));
    CHECK(body.mesh.vertices.Size() == vertices);
}

TEST(PlantTrunkMesh_TooManyVerticesFail) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 5000);
    PlantBody body(TestAllocator());
    const auto built = Build(RoundSettings(1024), skeleton, body);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::CapacityExceeded);
}

} // namespace rocks::test::plant_trunk_mesh_file
