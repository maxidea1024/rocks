// 볼륨 라이트맵 벽돌 나무 시험(Docs/Design/Ignis 14.18.4·14.18.10절): 세분 규칙(기하, 성긴
// 라이트맵, 밀도 볼륨, 중요도 볼륨, 광원), 벽돌의 주인, 전수 판정과 같은지, 셀을 키우는지, 묻힌
// 벽돌과 메모리 상한을 본다.
#include "BakeBruteForceBackend.h"
#include "BakeSerialSplitter.h"
#include "BakeThreadSplitter.h"
#include "BakeTraceTestScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/BudgetAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_volume_tree_tests_file {

namespace {

constexpr float CellSize = 50.0f;
// 단계 0 벽돌 한 변(cm)이다.
constexpr double BrickEdge = CellSize * BakeVolumeBrickSize;
constexpr uint32 SubLevel = 3;

// 원점을 감싼 작은 범위와 벽돌 상한이 넉넉한 장면이다.
struct TreeScene {
    explicit TreeScene(double halfRange = 1400.0) noexcept : scene(allocator) {
        BakeSceneSettings& settings = scene.Scene().settings;
        settings.volumeLightmapDetailCellSize = CellSize;
        settings.volumeLightmapMaximumBrickMemoryMiB = 1000.0f;
        AddImportance(Vec3d(), halfRange);
        material = scene.AddMaterial(BakeTestMaterial{});
    }

    void AddImportance(const Vec3d& center, double half) noexcept {
        auto shape = VolumeShape::TryBox(center, Quatd::Identity(), Vec3d(half, half, half));
        REQUIRE(shape);
        BakeImportanceVolume volume;
        volume.key.low = scene.Scene().importanceVolumes.Size() + 1;
        volume.shape = shape.Value();
        REQUIRE(scene.Scene().importanceVolumes.TryPushBack(volume));
    }

    void AddDensity(const Vec3d& center, double half, uint32 minimum, uint32 maximum) noexcept {
        auto shape = VolumeShape::TryBox(center, Quatd::Identity(), Vec3d(half, half, half));
        REQUIRE(shape);
        BakeDensityVolume volume;
        volume.key.low = scene.Scene().densityVolumes.Size() + 1;
        volume.shape = shape.Value();
        volume.allowedMipLevelMin = minimum;
        volume.allowedMipLevelMax = maximum;
        REQUIRE(scene.Scene().densityVolumes.TryPushBack(volume));
    }

    // 수평 사각형이다.
    BakeInstance& AddFloor(const Vec3& center, float half,
                           uint32 flags = BakeTraceTestScene::DefaultFlags) noexcept {
        const uint32 index =
            scene.AddQuad(center, Vec3::UnitX() * half, Vec3::UnitY() * half, material, flags);
        return scene.Scene().instances[index];
    }

    // 사각형 전체를 UV 0–1에 펼친 라이트맵이다.
    void SetLightmap(const BakeInstance& instance, uint32 resolution) noexcept {
        BakeMesh& mesh = scene.Scene().meshes[instance.mesh];
        REQUIRE(mesh.lightmapUvs.TryAppend(mesh.uv0.View()));
        scene.Scene().instances[instance.mesh].lightmapResolution = resolution;
    }

    BakeVolumeTree Build(bool isReversed = false) noexcept {
        CHECK(scene.IsReady());
        BakeSerialSplitter splitter(isReversed);
        return BuildWith(splitter);
    }

    BakeVolumeTree BuildWith(BakeWorkSplitter& splitter) noexcept {
        auto tree = BuildBakeVolumeTree(scene.Scene(), splitter, allocator);
        CHECK(tree);
        return tree ? Move(tree.Value()) : BakeVolumeTree(allocator);
    }

    void Trim(BakeVolumeTree& tree) noexcept {
        BakeBruteForceBackend backend(allocator);
        BakeSerialSplitter splitter;
        TrimWith(backend, splitter, tree);
    }

    void TrimWith(BakeBackend& backend, BakeWorkSplitter& splitter, BakeVolumeTree& tree) noexcept {
        REQUIRE(backend.Prepare(scene.Scene(), CancelToken{}));
        REQUIRE(TrimBakeVolumeTree(tree, scene.Scene(), backend, splitter, CancelToken{}));
    }

    SystemAllocator allocator;
    BakeTraceTestScene scene;
    uint32 material = 0;
};

// 벽돌을 꼭 bricks개까지 허락한다.
void LimitTo(BakeScene& scene, uint32 bricks) noexcept {
    scene.settings.volumeLightmapMaximumBrickMemoryMiB =
        static_cast<float>((bricks + 0.5) * BakeVolumeBrickBytes(scene) / (1024.0 * 1024.0));
    CHECK(BakeVolumeBrickLimit(scene) == bricks);
}

uint32 CountOf(const BakeVolumeTree& tree, uint32 step) noexcept {
    uint32 count = 0;
    for (const BakeVolumeBrick& brick : tree.bricks) {
        count += brick.step == step ? 1 : 0;
    }

    return count;
}

// 점을 품은 단계 step 벽돌이다. 없으면 nullptr이다.
const BakeVolumeBrick* BrickAt(const BakeVolumeTree& tree, const Vec3d& point,
                               uint32 step) noexcept {
    const Vec3d cell = (point - tree.grid.minimum) * (1.0 / (tree.grid.cellSize * 4.0));
    const int32 size = BakeVolumeBrickCells(step);
    for (const BakeVolumeBrick& brick : tree.bricks) {
        if (brick.step == step && cell.x >= brick.cell.x && cell.x < brick.cell.x + size &&
            cell.y >= brick.cell.y && cell.y < brick.cell.y + size && cell.z >= brick.cell.z &&
            cell.z < brick.cell.z + size) {
            return &brick;
        }
    }

    return nullptr;
}

// 순서와 부모를 본다. 가장 거친 벽돌은 모두 있고, 나머지는 한 단계 거친 벽돌 안에 있다.
void CheckShape(const BakeVolumeTree& tree) noexcept {
    const IntVec3& top = tree.grid.topBricks;
    CHECK(CountOf(tree, BakeVolumeCoarsestStep) == static_cast<uint32>(top.x * top.y * top.z));
    for (usize index = 0; index < tree.bricks.Size(); ++index) {
        const BakeVolumeBrick& brick = tree.bricks[index];
        CHECK((brick.step == 0 || brick.level == 0));
        if (brick.step < BakeVolumeCoarsestStep) {
            CHECK(BrickAt(tree, tree.grid.PointAt(brick.cell * 4 + IntVec3(1, 1, 1)),
                          brick.step + 1) != nullptr);
        }

        if (index == 0) {
            continue;
        }

        const BakeVolumeBrick& before = tree.bricks[index - 1];
        const bool isLater = brick.cell.z != before.cell.z   ? brick.cell.z > before.cell.z
                             : brick.cell.y != before.cell.y ? brick.cell.y > before.cell.y
                                                             : brick.cell.x > before.cell.x;
        CHECK((brick.step < before.step || (brick.step == before.step && isLater)));
    }
}

// 다각형을 상자의 여섯 평면으로 자른다. 남는 것이 있으면 겹친다. 분리축과 다른 길로 구한 답이다.
bool DoesTriangleReach(const Vec3d (&corners)[3], const Vec3d& low, const Vec3d& high) noexcept {
    constexpr usize MaximumCorners = 16;
    Vec3d polygon[MaximumCorners] = {corners[0], corners[1], corners[2]};
    usize count = 3;
    for (uint32 plane = 0; plane < 6 && count > 0; ++plane) {
        const uint32 axis = plane / 2;
        const auto inside = [&](const Vec3d& point) noexcept {
            const double value = axis == 0 ? point.x : axis == 1 ? point.y : point.z;
            const double bound = plane % 2 == 0 ? (axis == 0   ? low.x
                                                   : axis == 1 ? low.y
                                                               : low.z)
                                                : (axis == 0   ? high.x
                                                   : axis == 1 ? high.y
                                                               : high.z);
            return plane % 2 == 0 ? value - bound : bound - value;
        };

        Vec3d clipped[MaximumCorners];
        usize kept = 0;
        for (usize index = 0; index < count; ++index) {
            const Vec3d& from = polygon[index];
            const Vec3d& to = polygon[(index + 1) % count];
            const double fromInside = inside(from);
            const double toInside = inside(to);
            if (fromInside >= 0.0) {
                clipped[kept] = from;
                ++kept;
            }

            if ((fromInside >= 0.0) != (toInside >= 0.0)) {
                clipped[kept] = from + (to - from) * (fromInside / (fromInside - toInside));
                ++kept;
            }
        }

        for (usize index = 0; index < kept; ++index) {
            polygon[index] = clipped[index];
        }

        count = kept;
    }

    return count > 0;
}

// 기하만 있는 장면의 칸 하나를 모든 삼각형으로 판정한다. 닿은 가장 작은 Level이고, 없으면 −1이다.
int64 OwnerOfCell(const BakeScene& scene, const Vec3d& low, double edge) noexcept {
    int64 owner = -1;
    for (const BakeInstance& instance : scene.instances) {
        const BakeMesh& mesh = scene.meshes[instance.mesh];
        for (usize first = 0; first < mesh.indices.Size(); first += 3) {
            Vec3d corners[3];
            for (usize corner = 0; corner < 3; ++corner) {
                corners[corner] = Vec3d(TransformBakePoint(
                    instance.localToWorld, mesh.positions[mesh.indices[first + corner]]));
            }

            const bool isMapped = instance.lightmapResolution > 0;
            if (isMapped) {
                // 사각형이 UV를 가득 채우므로 삼각형 하나의 texel은 해상도² / 2다.
                const double area =
                    Cross(corners[1] - corners[0], corners[2] - corners[0]).Length() * 0.5;
                const double texels =
                    double{1.0} * instance.lightmapResolution * instance.lightmapResolution;
                const double spacing = edge / 4.0;
                if (texels / area < 1.0 / (spacing * spacing)) {
                    continue;
                }
            }

            const double margin = edge * (isMapped ? 0.1 : 0.25);
            const Vec3d spread(margin, margin, margin);
            if (DoesTriangleReach(corners, low - spread, low + Vec3d(edge, edge, edge) + spread) &&
                (owner < 0 || instance.level < owner)) {
                owner = instance.level;
            }
        }
    }

    return owner;
}

// 메시를 나눠도 값이 같아야 하는 시험의 인스턴스다.
struct SharedInstance {
    BakeTransform localToWorld;
    uint32 level = 0;
    uint32 lightmapResolution = 0;
};

// corners의 삼각형을 모두 담은 메시에 section을 둘 만들고 인스턴스 하나를 놓는다.
void AddTriangles(TreeScene& test, Span<const Vec3> corners,
                  const SharedInstance& placed) noexcept {
    BakeScene& scene = test.scene.Scene();
    auto added = scene.meshes.TryEmplaceBack(test.allocator);
    REQUIRE(added);
    BakeMesh& mesh = *added.Value();
    constexpr Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f)};
    const uint32 triangles = static_cast<uint32>(corners.Size() / 3);
    for (uint32 corner = 0; corner < triangles * 3; ++corner) {
        REQUIRE(mesh.positions.TryPushBack(corners[corner]));
        REQUIRE(mesh.normals.TryPushBack(Vec3::UnitZ()));
        REQUIRE(mesh.tangents.TryPushBack(Vec4(1.0f, 0.0f, 0.0f, 1.0f)));
        REQUIRE(mesh.uv0.TryPushBack(uvs[corner % 3]));
        REQUIRE(mesh.lightmapUvs.TryPushBack(uvs[corner % 3]));
        REQUIRE(mesh.indices.TryPushBack(corner));
    }

    const uint32 first = triangles / 3;
    REQUIRE(mesh.sections.TryPushBack(BakeMeshSection{0, first}));
    REQUIRE(mesh.sections.TryPushBack(BakeMeshSection{first * 3, triangles - first}));
    mesh.asset.value.low = scene.meshes.Size();

    BakeInstance instance;
    instance.key.low = scene.instances.Size() + 1;
    instance.mesh = static_cast<uint32>(scene.meshes.Size() - 1);
    instance.firstMaterial = static_cast<uint32>(scene.instanceMaterials.Size());
    instance.flags = BakeTraceTestScene::DefaultFlags;
    instance.localToWorld = placed.localToWorld;
    instance.level = placed.level;
    instance.lightmapResolution = placed.lightmapResolution;
    REQUIRE(scene.instances.TryPushBack(instance));
    REQUIRE(scene.instanceMaterials.TryPushBack(test.material));
    REQUIRE(scene.instanceMaterials.TryPushBack(test.material));
}

} // namespace

TEST(BakeVolumeTree_IsEmptyWithoutOccluders) {
    TreeScene test;
    (void)test.AddFloor(Vec3(), 100.0f, 0);
    CHECK(test.Build().bricks.IsEmpty());
}

TEST(BakeVolumeTree_RefinesAroundGeometry) {
    TreeScene test;
    (void)test.AddFloor(Vec3(), 90.0f);
    const BakeVolumeTree tree = test.Build();
    CheckShape(tree);
    CHECK(tree.growth == BakeVolumeGrowth::None);
    CHECK(BrickAt(tree, Vec3d(), 0) != nullptr);
    // 단계 0 칸은 0.25배만큼 넓혀 본다.
    CHECK(BrickAt(tree, Vec3d(0.0, 0.0, BrickEdge * 2.0), 0) == nullptr);
    CHECK(BrickAt(tree, Vec3d(1300.0, 1300.0, 1300.0), 0) == nullptr);
    CHECK(BrickAt(tree, Vec3d(1300.0, 1300.0, 1300.0), BakeVolumeCoarsestStep) != nullptr);
}

TEST(BakeVolumeTree_ExpandsCellsByTheSurfaceKind) {
    // 판을 단계 0 칸 바로 위에 둔다. 0.1배와 0.25배 사이면 라이트맵이 없는 판만 닿는다.
    const auto isRefined = [](double gap, uint32 resolution) noexcept {
        TreeScene probe;
        (void)probe.AddFloor(Vec3(), 90.0f);
        const BakeVolumeGrid grid = probe.Build().grid;
        // 가운데 가까운 칸 경계다.
        const double boundary =
            grid.minimum.z +
            math::Floor((0.0 - grid.minimum.z) / (BrickEdge * 4.0)) * BrickEdge * 4.0;
        TreeScene test;
        const float height = static_cast<float>(boundary + gap * BrickEdge);
        BakeInstance& floor = test.AddFloor(Vec3(0.0f, 0.0f, height), 90.0f);
        if (resolution > 0) {
            test.SetLightmap(floor, resolution);
        }

        const BakeVolumeTree tree = test.Build();
        CHECK(BrickAt(tree, Vec3d(0.0, 0.0, height), 0) != nullptr);
        return BrickAt(tree, Vec3d(0.0, 0.0, boundary - BrickEdge * 0.5), 0) != nullptr;
    };

    CHECK((isRefined(0.05, 0) && isRefined(0.05, 256)));
    CHECK((isRefined(0.2, 0) && !isRefined(0.2, 256)));
    CHECK((!isRefined(0.3, 0) && !isRefined(0.3, 256)));
}

TEST(BakeVolumeTree_IgnoresSparseLightmaps) {
    // 1000 cm 사각형이다. 표본 간격의 정사각형(50²)에 texel이 반 개 들면 경계이고, 그때 해상도가
    // √200 = 14.1이다. 그보다 성기면 세지 않는다.
    const auto fineCount = [](uint32 resolution) noexcept {
        TreeScene test;
        test.SetLightmap(test.AddFloor(Vec3(), 500.0f), resolution);
        return CountOf(test.Build(), 0);
    };

    CHECK(fineCount(15) > 0);
    CHECK(fineCount(14) == 0);

    // 단계 1은 간격이 네 배라 성긴 라이트맵도 센다.
    TreeScene coarse;
    coarse.SetLightmap(coarse.AddFloor(Vec3(), 500.0f), 8);
    const BakeVolumeTree tree = coarse.Build();
    CHECK((CountOf(tree, 1) > 0 && CountOf(tree, 0) == 0));
}

TEST(BakeVolumeTree_IgnoresSurfacesThatDoNotOcclude) {
    const auto stepOneCount = [](const auto& change) noexcept {
        TreeScene test;
        // 나무가 비지 않게 볼륨 밖에 물체를 하나 둔다.
        (void)test.AddFloor(Vec3(0.0f, 0.0f, 90000.0f), 10.0f);
        change(test);
        return CountOf(test.Build(), 1);
    };

    CHECK(stepOneCount([](TreeScene& test) noexcept { (void)test.AddFloor(Vec3(), 90.0f); }) > 0);
    CHECK(stepOneCount([](TreeScene& test) noexcept { (void)test.AddFloor(Vec3(), 90.0f, 0); }) ==
          0);
    CHECK(stepOneCount([](TreeScene& test) noexcept { test.AddFloor(Vec3(), 90.0f).lod = 1; }) ==
          0);
    CHECK(stepOneCount([](TreeScene& test) noexcept { (void)test.AddFloor(Vec3(), 0.0f); }) == 0);
    CHECK(stepOneCount([](TreeScene& test) noexcept {
              BakeTestMaterial glass;
              glass.blendMode = BakeBlendMode::Translucent;
              test.material = test.scene.AddMaterial(glass);
              (void)test.AddFloor(Vec3(), 90.0f);
          }) == 0);
}

TEST(BakeVolumeTree_StaysInsideImportanceVolumes) {
    TreeScene test(300.0);
    test.AddImportance(Vec3d(5000.0, 0.0, 0.0), 300.0);
    (void)test.AddFloor(Vec3(2500.0f, 0.0f, 0.0f), 4000.0f);
    const BakeVolumeTree tree = test.Build();
    CheckShape(tree);
    CHECK(BrickAt(tree, Vec3d(), 0) != nullptr);
    CHECK(BrickAt(tree, Vec3d(5000.0, 0.0, 0.0), 0) != nullptr);
    CHECK(BrickAt(tree, Vec3d(2500.0, 0.0, 0.0), 0) == nullptr);
    CHECK(BrickAt(tree, Vec3d(2500.0, 0.0, 0.0), 1) == nullptr);
}

TEST(BakeVolumeTree_FollowsDensityVolumes) {
    const Vec3d empty(0.0, 0.0, 1000.0);
    // 최소가 1이면 기하가 있어도 단계 0을 만들지 않는다.
    TreeScene coarse;
    BakeInstance& floor = coarse.AddFloor(Vec3(), 90.0f);
    floor.level = SubLevel;
    coarse.AddDensity(Vec3d(), 500.0, 1, 3);
    const BakeVolumeTree coarseTree = coarse.Build();
    CHECK((BrickAt(coarseTree, Vec3d(), 1) != nullptr && CountOf(coarseTree, 0) == 0));

    // 최대가 0이면 기하가 없어도 만들고 주인은 주 Level이다.
    TreeScene fine;
    fine.AddFloor(Vec3(), 90.0f).level = SubLevel;
    fine.AddDensity(empty, 200.0, 0, 0);
    const BakeVolumeTree fineTree = fine.Build();
    CheckShape(fineTree);
    REQUIRE(BrickAt(fineTree, empty, 0) != nullptr);
    CHECK(BrickAt(fineTree, empty, 0)->level == 0);
    REQUIRE(BrickAt(fineTree, Vec3d(), 0) != nullptr);
    CHECK(BrickAt(fineTree, Vec3d(), 0)->level == SubLevel);

    // 겹친 볼륨은 최솟값들을 쓴다: 최소 min(1, 0), 최대 min(3, 0).
    TreeScene both;
    (void)both.AddFloor(Vec3(), 90.0f);
    both.AddDensity(empty, 200.0, 1, 3);
    both.AddDensity(empty, 200.0, 0, 0);
    CHECK(BrickAt(both.Build(), empty, 0) != nullptr);
}

TEST(BakeVolumeTree_RefinesAroundStaticLights) {
    const Vec3 position(0.0f, 0.0f, 1000.0f);
    const auto fineBrick = [&](BakeLightMobility mobility, float radius, float brightness,
                               uint32& level) noexcept {
        TreeScene test;
        test.AddFloor(Vec3(0.0f, 0.0f, -1000.0f), 90.0f).level = SubLevel;
        BakeLight& light = test.scene.AddLight(BakeLightType::Point);
        light.mobility = mobility;
        light.position = position;
        light.attenuationRadius = radius;
        light.brightness = brightness;
        const BakeVolumeTree tree = test.Build();
        const BakeVolumeBrick* brick = BrickAt(tree, Vec3d(position), 0);
        level = brick != nullptr ? brick->level : SubLevel;
        return brick != nullptr;
    };

    uint32 level = 0;
    // 칸보다 작은 광원은 밝기와 관계없다.
    CHECK(fineBrick(BakeLightMobility::Static, 60.0f, 0.001f, level));
    CHECK(level == 0);
    CHECK(!fineBrick(BakeLightMobility::Stationary, 60.0f, 0.001f, level));
    // 큰 광원은 곁이 밝을 때만이다(거리 100 cm에서 밝기 / 10000).
    CHECK(fineBrick(BakeLightMobility::Static, 3000.0f, 1.0e5f, level));
    CHECK(!fineBrick(BakeLightMobility::Static, 3000.0f, 1.0f, level));
}

TEST(BakeVolumeTree_MatchesTheExhaustiveAnswer) {
    constexpr uint32 SceneCount = 6;
    constexpr uint32 QuadCount = 12;
    RandomStream random(77);
    const auto randomPoint = [&](float half) noexcept {
        Vec3 point;
        point.x = random.NextFloatInRange(-half, half);
        point.y = random.NextFloatInRange(-half, half);
        point.z = random.NextFloatInRange(-half, half);
        return point;
    };

    for (uint32 sceneIndex = 0; sceneIndex < SceneCount; ++sceneIndex) {
        TreeScene test;
        for (uint32 quad = 0; quad < QuadCount; ++quad) {
            const Vec3 center = randomPoint(1300.0f);
            const Vec3 halfU = randomPoint(quad % 3 == 0 ? 900.0f : 80.0f);
            const Vec3 halfV = randomPoint(60.0f);
            const uint32 index = test.scene.AddQuad(center, halfU, halfV, test.material);
            BakeInstance& instance = test.scene.Scene().instances[index];
            instance.level = (quad * 7 + sceneIndex) % 4;
            if (quad % 2 == 0) {
                test.SetLightmap(instance, 4u << (quad / 2));
            }
        }

        const BakeVolumeTree tree = test.Build();
        CheckShape(tree);
        CHECK(test.Build(true).bricks == tree.bricks);

        const IntVec3 cells = tree.grid.IndexCells();
        uint32 expected[BakeVolumeStepCount] = {};
        bool isSame = true;
        for (uint32 step = 0; step < BakeVolumeCoarsestStep; ++step) {
            const int32 size = BakeVolumeBrickCells(step);
            const double edge = BrickEdge * size;
            for (int32 z = 0; z < cells.z; z += size) {
                for (int32 y = 0; y < cells.y; y += size) {
                    for (int32 x = 0; x < cells.x; x += size) {
                        const Vec3d low = tree.grid.PointAt(IntVec3(x, y, z) * 4);
                        const Vec3d center = low + Vec3d(edge, edge, edge) * 0.5;
                        const BakeVolumeBrick* brick = BrickAt(tree, center, step);
                        int64 owner = OwnerOfCell(test.scene.Scene(), low, edge);
                        // 부모가 세분되지 않았거나 중요도 볼륨 밖이면 벽돌이 없다.
                        const bool isInside = low.x <= 1400.0 && low.y <= 1400.0 && low.z <= 1400.0;
                        owner = isInside && BrickAt(tree, center, step + 1) != nullptr ? owner : -1;
                        expected[step] += owner >= 0 ? 1 : 0;
                        isSame = isSame && (brick != nullptr) == (owner >= 0) &&
                                 (brick == nullptr || step > 0 || brick->level == owner);
                    }
                }
            }

            CHECK(CountOf(tree, step) == expected[step]);
        }

        CHECK(isSame);
        CHECK((expected[0] > 0 && expected[1] > 0));
    }
}

TEST(BakeVolumeTree_GrowsCellsForTheMemoryLimit) {
    // 가장 거친 벽돌이 3³개다. 상한 20개에는 들지 않으므로 셀이 커진다.
    TreeScene test(4500.0);
    (void)test.AddFloor(Vec3(), 50.0f);
    const BakeVolumeTree full = test.Build();
    REQUIRE(full.grid.topBricks == IntVec3(3, 3, 3));

    LimitTo(test.scene.Scene(), 20);
    const BakeVolumeTree grown = test.Build();
    CheckShape(grown);
    CHECK((grown.growth == BakeVolumeGrowth::Memory && grown.grid.cellSize == CellSize * 2.0));
    CHECK(CountOf(grown, 2) + CountOf(grown, 1) <= 20);

    // 상한이 0이어도 가장 거친 벽돌이 하나면 멈춘다.
    LimitTo(test.scene.Scene(), 0);
    const BakeVolumeTree single = test.Build();
    CHECK(CountOf(single, BakeVolumeCoarsestStep) == 1);
}

TEST(BakeVolumeTree_CountsTheSkyLayer) {
    TreeScene test;
    BakeScene& scene = test.scene.Scene();
    CHECK(BakeVolumeBrickBytes(scene) == 125u * 29u);
    BakeSky& sky = test.scene.SetUniformSky(LinearColor::White(), BakeLightMobility::Stationary);
    sky.castShadow = true;
    CHECK(BakeVolumeBrickBytes(scene) == 125u * 33u);
    sky.castShadow = false;
    CHECK(BakeVolumeBrickBytes(scene) == 125u * 29u);
    sky.castShadow = true;
    sky.mobility = BakeLightMobility::Static;
    CHECK(BakeVolumeBrickBytes(scene) == 125u * 29u);
}

TEST(BakeVolumeTree_TrimRemovesBuriedBricks) {
    // 한 변 2000 cm인 꽉 찬 상자다. 밀도 볼륨이 속에 벽돌을 만들게 한다. 반변이 음수면 바깥이
    // 앞면이다.
    TreeScene test;
    test.scene.AddRoom(Vec3(), -1000.0f, test.material);
    test.AddDensity(Vec3d(), 700.0, 0, 0);
    BakeVolumeTree tree = test.Build();
    REQUIRE(BrickAt(tree, Vec3d(), 0) != nullptr);
    const usize before = tree.bricks.Size();
    test.Trim(tree);
    CheckShape(tree);
    CHECK(BrickAt(tree, Vec3d(), 0) == nullptr);
    CHECK(BrickAt(tree, Vec3d(0.0, 0.0, 1050.0), 0) != nullptr);
    CHECK(tree.buriedBricks > 0);
    CHECK((tree.droppedBricks == 0 && tree.bricks.Size() + tree.buriedBricks == before));

    // 표본점이 하나라도 밖에 있는 벽돌은 남는다.
    for (const BakeVolumeBrick& brick : test.Build().bricks) {
        bool isOpen = false;
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            isOpen = isOpen || tree.grid.PointAt(brick.SampleAt(point)).MaxAbsComponent() > 1000.0;
        }

        const Vec3d inside = tree.grid.PointAt(brick.cell * 4 + IntVec3(1, 1, 1));
        if (brick.step == 0) {
            CHECK((BrickAt(tree, inside, 0) != nullptr) == isOpen);
        }
    }
}

TEST(BakeVolumeTree_TrimDropsTheFarthestBricks) {
    TreeScene test;
    (void)test.AddFloor(Vec3(0.0f, 0.0f, -37.0f), 1300.0f);
    // 기하에서 먼 곳에 밀도 볼륨이 요청한 벽돌이다. 마지막에 거둔다.
    // 단계 1 칸의 시험 점 하나를 감싸고, 거기서 만나는 단계 0 칸 여덟 가운데 시험 점이 있는 넷에
    // 닿는다.
    constexpr double DensityHalfSize = 60.0;
    constexpr uint32 RequestedCount = 4;
    const Vec3d corner = test.Build().grid.PointAt(IntVec3(20, 20, 52));
    const Vec3d requested = corner + Vec3d(1.0, 1.0, 1.0);
    test.AddDensity(corner, DensityHalfSize, 0, 0);
    // 광원만으로 생긴 벽돌이다. 담긴 삼각형이 없어 가장 먼저 거둔다.
    BakeLight& light = test.scene.AddLight(BakeLightType::Point);
    light.position = Vec3(0.0f, 0.0f, -1000.0f);
    light.attenuationRadius = 60.0f;

    const BakeVolumeTree full = test.Build();
    const uint32 coarse = CountOf(full, 1) + CountOf(full, 2);
    const uint32 fine = CountOf(full, 0);
    REQUIRE(BrickAt(full, Vec3d(light.position), 0) != nullptr);
    REQUIRE(BrickAt(full, requested, 0) != nullptr);

    const auto trimTo = [&](uint32 bricks) noexcept {
        LimitTo(test.scene.Scene(), bricks);
        BakeVolumeTree tree = test.Build();
        CHECK(tree.growth == BakeVolumeGrowth::None);
        test.Trim(tree);
        CheckShape(tree);
        CHECK((tree.bricks.Size() == bricks && tree.droppedBricks == coarse + fine - bricks));
        CHECK((CountOf(tree, 1) + CountOf(tree, 2) == coarse && tree.buriedBricks == 0));
        return tree;
    };

    const BakeVolumeTree half = trimTo(coarse + fine / 2);
    CHECK(BrickAt(half, Vec3d(light.position), 0) == nullptr);
    CHECK(BrickAt(half, requested, 0) != nullptr);
    // 바닥의 가장자리에서 떨어진 벽돌은 바닥과의 높이 차가 곧 먼 정도다. 남은 것이 거둔 것보다 멀지
    // 않다.
    double farthestKept = 0.0;
    double nearestDropped = BrickEdge * 100.0;
    uint32 droppedCount = 0;
    for (const BakeVolumeBrick& brick : full.bricks) {
        const Vec3d center =
            full.grid.PointAt(brick.cell * 4) + Vec3d(BrickEdge, BrickEdge, BrickEdge) * 0.5;
        const double height = math::Abs(center.z + 37.0);
        if (brick.step != 0 || math::Abs(center.x) > 900.0 || math::Abs(center.y) > 900.0 ||
            height > BrickEdge * 2.0) {
            continue;
        }

        if (BrickAt(half, center, 0) != nullptr) {
            farthestKept = math::Max(farthestKept, height);
        } else {
            nearestDropped = math::Min(nearestDropped, height);
            ++droppedCount;
        }
    }

    CHECK((droppedCount > 0 && farthestKept > 0.0));
    CHECK(farthestKept <= nearestDropped + 1.0e-3);
    // 거리가 같은 벽돌이 많다. 한쪽으로 쏠리지 않고 고르게 남는다.
    uint32 right = 0;
    uint32 left = 0;
    for (const BakeVolumeBrick& brick : half.bricks) {
        const double x = half.grid.PointAt(brick.SampleAt(0)).x + BrickEdge * 0.5;
        right += brick.step == 0 && x > 0.0 ? 1 : 0;
        left += brick.step == 0 && x <= 0.0 ? 1 : 0;
    }

    CHECK((left > fine / 8 && right > fine / 8));
    CHECK(BrickAt(trimTo(coarse + RequestedCount), requested, 0) != nullptr);
}

TEST(BakeVolumeTree_TrimRemovesBuriedBricksBeforeTheLimit) {
    TreeScene test;
    test.scene.AddRoom(Vec3(), -500.0f, test.material);
    test.AddDensity(Vec3d(), 300.0, 0, 0);
    BakeVolumeTree open = test.Build();
    test.Trim(open);
    REQUIRE(open.buriedBricks > 0);

    // 묻힌 벽돌을 빼고 남는 수가 상한이면 더 거둘 것이 없다.
    const uint32 left = static_cast<uint32>(open.bricks.Size());
    LimitTo(test.scene.Scene(), left);
    BakeVolumeTree exact = test.Build();
    test.Trim(exact);
    CHECK((exact.bricks == open.bricks && exact.droppedBricks == 0));
    CHECK(exact.buriedBricks == open.buriedBricks);

    LimitTo(test.scene.Scene(), left - 5);
    BakeVolumeTree fewer = test.Build();
    test.Trim(fewer);
    CHECK((fewer.droppedBricks == 5 && fewer.buriedBricks == open.buriedBricks));
}

TEST(BakeVolumeTree_DoesNotDependOnTheMeshSplit) {
    // 삼각형이 여러 묶음으로 나뉘는 메시와, 삼각형마다 메시가 하나인 장면이 같은 나무를 낸다.
    constexpr uint32 TriangleCount = 900;
    constexpr double HalfRange = 500.0;
    RandomStream random(41);
    const auto randomPoint = [&](float half) noexcept {
        Vec3 point;
        point.x = random.NextFloatInRange(-half, half);
        point.y = random.NextFloatInRange(-half, half);
        point.z = random.NextFloatInRange(-half, half);
        return point;
    };

    SystemAllocator allocator;
    Array<Vec3> corners(allocator);
    for (uint32 triangle = 0; triangle < TriangleCount; ++triangle) {
        // 벽돌이 범위를 다 채우지 않게 얇은 층에 모은다.
        Vec3 center = randomPoint(400.0f);
        center.z *= 0.05f;
        for (uint32 corner = 0; corner < 3; ++corner) {
            REQUIRE(corners.TryPushBack(center + randomPoint(triangle % 50 == 0 ? 120.0f : 8.0f)));
        }
    }

    // 회전과 축마다 다른 크기, 거울이 섞인 변환이다.
    SharedInstance placed[3];
    placed[0].level = 2;
    placed[1].localToWorld.axisX = Vec3(0.0f, 0.6f, 0.8f);
    placed[1].localToWorld.axisY = Vec3(-0.5f, 0.0f, 0.0f);
    placed[1].localToWorld.axisZ = Vec3(0.0f, -1.6f, 1.2f);
    placed[1].localToWorld.translation = Vec3(150.0f, -40.0f, 60.0f);
    placed[1].level = 1;
    placed[2].localToWorld.axisZ = Vec3(0.0f, 0.0f, -1.0f);
    placed[2].localToWorld.translation = Vec3(0.0f, 0.0f, 260.0f);
    placed[2].level = 3;
    placed[2].lightmapResolution = 4;

    TreeScene whole(HalfRange);
    TreeScene split(HalfRange);
    for (const SharedInstance& instance : placed) {
        AddTriangles(whole, corners.View(), instance);
        for (uint32 triangle = 0; triangle < TriangleCount; ++triangle) {
            AddTriangles(split, corners.View().Slice(triangle * 3, 3), instance);
        }
    }

    BakeVolumeTree expected = split.Build();
    BakeVolumeTree actual = whole.Build();
    const uint32 fine = CountOf(expected, 0);
    REQUIRE(fine > 20);
    CHECK((actual.grid == expected.grid && actual.bricks == expected.bricks));

    // 거두는 순서는 벽돌에서 잰 거리가 정한다.
    const uint32 limit = static_cast<uint32>(expected.bricks.Size()) - fine / 2;
    LimitTo(whole.scene.Scene(), limit);
    LimitTo(split.scene.Scene(), limit);
    whole.Trim(actual);
    split.Trim(expected);
    CHECK(expected.droppedBricks > 0);
    CHECK((actual.bricks == expected.bricks && actual.buriedBricks == expected.buriedBricks));
}

TEST(BakeVolumeTree_MemoryDoesNotFollowTheTriangles) {
    // 삼각형 4,096개짜리 메시 하나를 32번 놓는다. 삼각형마다 적으면 목록 하나가 1 MiB다.
    constexpr uint32 Side = 64;
    constexpr uint32 Triangles = Side * Side;
    constexpr uint32 InstanceCount = 32;
    TreeScene test;
    SystemAllocator system;
    Array<Vec3> corners(system);
    for (uint32 index = 0; index < Triangles; ++index) {
        const Vec3 low(static_cast<float>(index % Side) * 3.0f,
                       static_cast<float>(index / Side) * 3.0f, 0.0f);
        REQUIRE(corners.TryPushBack(low));
        REQUIRE(corners.TryPushBack(low + Vec3(3.0f, 0.0f, 0.0f)));
        REQUIRE(corners.TryPushBack(low + Vec3(0.0f, 3.0f, 0.0f)));
    }

    BakeScene& scene = test.scene.Scene();
    AddTriangles(test, corners.View(), SharedInstance{});
    for (uint32 index = 1; index < InstanceCount; ++index) {
        BakeInstance instance = scene.instances[0];
        instance.key.low = index + 1;
        instance.localToWorld.translation = Vec3(static_cast<float>(index % 6) * 210.0f,
                                                 static_cast<float>(index / 6) * 210.0f, 0.0f);
        REQUIRE(scene.instances.TryPushBack(instance));
    }

    BudgetAllocator budget(system, uint64{1} << 30);
    BakeSerialSplitter splitter;
    auto tree = BuildBakeVolumeTree(scene, splitter, budget);
    REQUIRE(tree);
    CHECK(CountOf(tree.Value(), 0) > 0);
    CHECK(budget.PeakBytes() < uint64{Triangles} * InstanceCount * sizeof(uint32) * 2);
}

TEST(BakeVolumeTree_ThreadsDoNotChangeTheTree) {
    constexpr uint32 QuadCount = 40;
    TreeScene test(2600.0);
    RandomStream random(5);
    for (uint32 quad = 0; quad < QuadCount; ++quad) {
        Vec3 center;
        center.x = random.NextFloatInRange(-2400.0f, 2400.0f);
        center.y = random.NextFloatInRange(-2400.0f, 2400.0f);
        center.z = random.NextFloatInRange(-2400.0f, 2400.0f);
        test.AddFloor(center, random.NextFloatInRange(20.0f, 120.0f)).level = quad % 5;
    }

    test.scene.AddRoom(Vec3(1500.0f, 1500.0f, 1500.0f), -600.0f, test.material);
    test.AddDensity(Vec3d(1500.0, 1500.0, 1500.0), 300.0, 0, 0);
    BakeVolumeTree expected = test.Build();
    REQUIRE(expected.grid.topBricks.x > 1);
    // 묻힌 벽돌을 뺀 뒤에도 상한을 넘게 한다.
    LimitTo(test.scene.Scene(), CountOf(expected, 1) + CountOf(expected, 2) + 60);
    test.Trim(expected);
    REQUIRE((expected.buriedBricks > 0 && expected.droppedBricks > 0));

    BakeThreadSplitter threads;
    BakeVolumeTree actual = test.BuildWith(threads);
    BakeBruteForceBackend backend(test.allocator);
    test.TrimWith(backend, threads, actual);
    CHECK((actual.bricks == expected.bricks && actual.grid == expected.grid));
    CHECK((actual.buriedBricks == expected.buriedBricks &&
           actual.droppedBricks == expected.droppedBricks));
}

TEST(BakeVolumeTree_RejectsUnusableRanges) {
    TreeScene test;
    (void)test.AddFloor(Vec3(), 90.0f);
    test.scene.Scene().importanceVolumes.Clear();
    test.scene.Scene().meshes[0].positions[0].x = 1.0e30f;
    BakeSerialSplitter splitter;
    auto tree = BuildBakeVolumeTree(test.scene.Scene(), splitter, test.allocator);
    // 자동 범위는 장면의 가운데를 자른 상자라 유한하지만 터무니없이 멀다.
    REQUIRE(!tree);
    CHECK(tree.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ignis::test::bake_volume_tree_tests_file
