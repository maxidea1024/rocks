#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/GpuScene.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainFrame.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainVoxels.h>
#include <Renderer/TerrainVoxelTracker.h>
#include <Renderer/VoxelConeTracing.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// TNR1d3b 시험이다(Docs/Design/Renderer 45.2.12절): voxel LOD 고르기(그룹마다 하나), 상자가 모든
// LOD의 표면을 담음, 점유 페이지 수, 단계마다의 바뀜 추적(그림자 설정·내용 번호·머티리얼·준비),
// Renderer의 voxel LOD 블록과 자료 상한.
using namespace rocks;

namespace terrain_voxels_tests_file {

using render::GpuScene;
using render::GpuSceneDesc;
using render::RenderMaterialId;
using render::RenderTerrainAdd;
using render::RenderTerrainId;
using render::RenderTerrainTable;
using render::RenderTerrainUpdate;
using render::SceneChangeList;
using render::TerrainRenderDesc;
using render::TerrainVoxelChange;
using render::TerrainVoxelTracker;
using render::VoxelBounds;
using render::VoxelConeTracingSettings;

namespace {

constexpr render::RenderSceneId Scene{12, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr int32 SubsectionQuads = 63;
constexpr int32 SubsectionTexels = SubsectionQuads + 1;
constexpr int32 Subsections = 2;
constexpr int32 ComponentQuads = SubsectionQuads * Subsections;
constexpr int32 MaxLod = 5;
// 칸 한 변(cm)과 component 한 변(cm)이다.
constexpr double QuadSize = 100.0;
constexpr double ComponentSize = ComponentQuads * QuadSize;
constexpr double HeightExtent = 2000.0;

constexpr RenderMaterialId TexturedMaterialId{SlotHandle{1, 1}};
constexpr RenderMaterialId TranslucentMaterialId{SlotHandle{2, 1}};
constexpr RenderMaterialId WaterMaterialId{SlotHandle{3, 1}};

const RenderMaterialId DrawMaterials[1] = {renderer_test::DrawMaterialId};
const uint8 AllLodsFirst[MaxLod + 1] = {0, 0, 0, 0, 0, 0};

RenderTerrainId TerrainId(uint32 index) noexcept {
    return RenderTerrainId{SlotHandle{index, 1}};
}

// 격자 칸 (gridX, 0)에 놓인 component 값이다(칸 한 변 QuadSize).
TerrainRenderDesc TerrainAt(int32 gridX) noexcept {
    TerrainRenderDesc desc;
    const double x = gridX * ComponentSize;
    desc.componentSizeQuads = ComponentQuads;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    Mat4d transform = Mat4d::Translation(Vec3d(x, 0.0, 0.0));
    transform.m[0] = QuadSize;
    transform.m[5] = QuadSize;
    transform.m[10] = QuadSize;
    desc.localToWorld = transform;
    const double halfQuads = ComponentQuads / 2.0;
    desc.localBounds.center = Vec3d(halfQuads, halfQuads, 0.0);
    desc.localBounds.extent = Vec3d(halfQuads, halfQuads, HeightExtent / QuadSize);
    desc.localBounds.sphereRadius = 100.0;
    desc.bounds.origin = Vec3d(x + ComponentSize / 2.0, ComponentSize / 2.0, 0.0);
    desc.bounds.boxExtent = Vec3d(ComponentSize / 2.0, ComponentSize / 2.0, HeightExtent);
    desc.bounds.sphereRadius = ComponentSize;
    desc.heightmap = render::RenderTextureRef{SlotHandle{3, 1}};
    desc.heightmapSize = IntVec2(256, 128);
    desc.gridCoord = IntVec2(gridX, 0);
    desc.sectionBase = IntVec2(gridX * ComponentQuads, 0);
    desc.materials = DrawMaterials;
    desc.lodToMaterial = AllLodsFirst;
    desc.lastLodIndex = MaxLod;
    return desc;
}

// 정점 높이로 묶음마다의 최소·최대를 만든다(가장자리 정점은 양쪽 묶음이 센다).
bool MakeHeightBlocks(Span<const float> heights, Array<Vec2>& blocks) noexcept {
    constexpr int32 Vertices = ComponentQuads + 1;
    constexpr int32 BlockQuads = static_cast<int32>(render::TerrainHeightBlockQuads);
    const int32 side = static_cast<int32>(render::TerrainHeightBlocksPerSide(ComponentQuads));
    if (!blocks.TryResize(render::TerrainHeightBlockCount(ComponentQuads))) {
        return false;
    }

    for (int32 blockY = 0; blockY < side; ++blockY) {
        for (int32 blockX = 0; blockX < side; ++blockX) {
            Vec2 range(1.0e9f, -1.0e9f);
            for (int32 y = blockY * BlockQuads;
                 y <= math::Min((blockY + 1) * BlockQuads, ComponentQuads); ++y) {
                for (int32 x = blockX * BlockQuads;
                     x <= math::Min((blockX + 1) * BlockQuads, ComponentQuads); ++x) {
                    const float height = heights[static_cast<usize>(y * Vertices + x)];
                    range.x = math::Min(range.x, height);
                    range.y = math::Max(range.y, height);
                }
            }

            blocks[static_cast<usize>(blockY * side + blockX)] = range;
        }
    }

    return true;
}

// 지형·머티리얼 테이블과 GPU Scene 묶음이다.
struct VoxelBench {
    VoxelBench() noexcept
        : textured(allocator, TexturedOptions()), translucent(allocator, TranslucentOptions()),
          water(allocator, WaterOptions()), meshes(allocator), materials(allocator),
          scene(allocator, Scene), table(allocator), gpu(allocator, GpuSceneDesc{16, FrameSlots}),
          tracker(allocator), lods(allocator) {
        // 단계 넷(voxel 50·100·200·400 cm → LOD 0·0·1·2), 창 한 변 32페이지다.
        settings.levels = 4;
        settings.pagesPerAxis = 32;
        ready = materials.ready && textured.ready && translucent.ready && water.ready &&
                materials.table.Add(TexturedMaterialId, textured.Desc()).IsOk() &&
                materials.table.Add(TranslucentMaterialId, translucent.Desc()).IsOk() &&
                materials.table.Add(WaterMaterialId, water.Desc()).IsOk();
    }

    ~VoxelBench() {
        table.Clear(materials);
    }

    static renderer_test::TestMaterialOptions TexturedOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.usesTexture = true;
        return options;
    }

    static renderer_test::TestMaterialOptions TranslucentOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        return options;
    }

    static renderer_test::TestMaterialOptions WaterOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
        return options;
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes, materials, gpu);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Add(Span<const RenderTerrainAdd> adds) noexcept {
        SceneChangeList changes;
        changes.terrainAdds = adds;
        return Apply(changes);
    }

    bool Replace(uint32 row, const TerrainRenderDesc& desc) noexcept {
        const RenderTerrainUpdate updates[] = {{TerrainId(row), desc}};
        SceneChangeList changes;
        changes.terrainUpdates = updates;
        return Apply(changes);
    }

    // LOD 블록을 만들고 추적을 한 프레임 돌린다.
    bool Track(Span<const uint8> readyRows) noexcept {
        return render::FillTerrainVoxelLods(table, settings, allocator, lods).IsOk() &&
               tracker.Update(table, materials.table, settings, lods.View(), readyRows, camera)
                   .IsOk();
    }

    SystemAllocator allocator;
    renderer_test::TestMaterial textured;
    renderer_test::TestMaterial translucent;
    renderer_test::TestMaterial water;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    RenderTerrainTable table;
    GpuScene gpu;
    TerrainVoxelTracker tracker;
    Array<float> lods;
    VoxelConeTracingSettings settings;
    Vec3d camera{ComponentSize / 2.0, ComponentSize / 2.0, 0.0};
    uint64 frame = 0;
    bool ready = false;
};

usize CountPages(Span<const uint8> pages) noexcept {
    usize count = 0;
    for (const uint8 page : pages) {
        count += page != 0 ? 1u : 0u;
    }

    return count;
}

// 이번 프레임에 바뀐 단계의 합이다.
void CollectChanges(const TerrainVoxelTracker& tracker, uint32& dirty, uint32& stale) noexcept {
    dirty = 0;
    stale = 0;
    for (const TerrainVoxelChange& change : tracker.Changes()) {
        dirty |= change.dirtyLevels;
        stale |= change.staleLevels;
    }
}

constexpr uint8 BothReady[2] = {1, 1};
constexpr uint32 AllFourLevels = 0xFu;

} // namespace

// voxel 한 변에 맞는 LOD: 칸 × 2^LOD ≤ voxel인 가장 큰 LOD이고 마지막 LOD로 자른다. 블록은 그룹마다
// 한 값이다(칸 한 변은 그룹 첫 행, 마지막 LOD는 그룹 최솟값). 강제 LOD는 보지 않는다.
TEST(TerrainVoxels_LodPerGroup) {
    CHECK(render::TerrainVoxelLod(50.0, 100.0, 5) == 0);
    CHECK(render::TerrainVoxelLod(100.0, 100.0, 5) == 0);
    CHECK(render::TerrainVoxelLod(199.0, 100.0, 5) == 0);
    CHECK(render::TerrainVoxelLod(200.0, 100.0, 5) == 1);
    CHECK(render::TerrainVoxelLod(400.0, 100.0, 5) == 2);
    CHECK(render::TerrainVoxelLod(1.0e9, 100.0, 5) == 5);
    CHECK(render::TerrainVoxelLod(400.0, 100.0, 0) == 0);
    CHECK(render::TerrainVoxelLod(400.0, 0.0, 3) == 3);
    // 회전 변환의 반올림은 LOD를 바꾸지 않고, 실제로 큰 칸은 바꾼다.
    CHECK(render::TerrainVoxelLod(200.0, 100.00000000000001, 5) == 1);
    CHECK(render::TerrainVoxelLod(200.0, 100.001, 5) == 0);

    VoxelBench bench;
    REQUIRE(bench.ready);
    // 그룹 1: 행 0(마지막 LOD 5)과 행 1(마지막 LOD 1, 칸이 두 배지만 첫 행이 아니다, 강제 LOD 1).
    // 그룹 2: 행 2(칸 25 cm).
    TerrainRenderDesc first = TerrainAt(0);
    first.lodGroupKey = 1;
    TerrainRenderDesc second = TerrainAt(2);
    second.lodGroupKey = 1;
    second.lastLodIndex = 1;
    second.forcedLod = 1;
    second.lodToMaterial = Span<const uint8>(AllLodsFirst, 2);
    second.localToWorld.m[0] = QuadSize * 2.0;
    second.localToWorld.m[5] = QuadSize * 2.0;
    TerrainRenderDesc third = TerrainAt(0);
    third.lodGroupKey = 2;
    // x·y scale 가운데 작은 값을 쓴다.
    third.localToWorld.m[0] = QuadSize / 4.0;
    const RenderTerrainAdd adds[] = {
        {TerrainId(0), first}, {TerrainId(1), second}, {TerrainId(2), third}};
    REQUIRE(bench.Add(adds));
    REQUIRE(render::FillTerrainVoxelLods(bench.table, bench.settings, bench.allocator, bench.lods));
    const usize cells = bench.table.LodCellCount();
    // 그룹 1은 칸 셋(가운데는 빈 칸), 그룹 2는 하나다.
    REQUIRE(cells == 4 && bench.lods.Size() == cells * bench.settings.levels);
    const float groupOne[] = {0.0f, 0.0f, 1.0f, 1.0f};
    const float groupTwo[] = {1.0f, 2.0f, 3.0f, 4.0f};
    for (uint32 level = 0; level < bench.settings.levels; ++level) {
        const Span<const float> block = bench.lods.View().Slice(level * cells, cells);
        CHECK(block[bench.table.LodCell(0)] == groupOne[level]);
        CHECK(block[bench.table.LodCell(1)] == groupOne[level]);
        CHECK(block[bench.table.LodCell(2)] == groupTwo[level]);
        CHECK(block[bench.table.LodCell(0) + 1] == render::TerrainMissingLod);
    }
}

// 모든 LOD에서 그려지는 표면이 상자 안에 있다: 묶음마다 높이가 크게 다른 계단 지형으로 heightmap
// mip을 만들고(UE 경계 규칙 — 가장자리 texel은 가장자리 표본만 평균한다), LOD 칸마다 두 대각선의
// 표면을 반 칸 간격으로 재서 그 자리를 담는 상자와 견준다. 이웃 묶음을 보지 않으면 LOD ≥ 1에서
// 벗어나는 점이 있다(시험이 헐겁지 않음).
TEST(TerrainVoxels_BoundsContainEveryLod) {
    SystemAllocator allocator;
    constexpr int32 Vertices = ComponentQuads + 1;
    Array<float> heights(allocator);
    REQUIRE(heights.TryResize(static_cast<usize>(Vertices) * Vertices));
    uint32 random = 12345u;
    constexpr int32 StepsPerSide = Vertices / 8 + 1;
    float steps[StepsPerSide * StepsPerSide] = {};
    for (float& step : steps) {
        random = random * 1664525u + 1013904223u;
        step = static_cast<float>(random >> 16) / 128.0f - 256.0f;
    }

    // 계단 위에 texel마다 다른 잔물결을 얹는다.
    for (int32 y = 0; y < Vertices; ++y) {
        for (int32 x = 0; x < Vertices; ++x) {
            random = random * 1664525u + 1013904223u;
            heights[static_cast<usize>(y * Vertices + x)] =
                steps[(y / 8) * StepsPerSide + x / 8] + static_cast<float>(random >> 28);
        }
    }

    Array<Vec2> blocks(allocator);
    REQUIRE(MakeHeightBlocks(heights.View(), blocks));
    TerrainRenderDesc desc = TerrainAt(0);
    desc.localToWorld = Mat4d::Identity();
    desc.heightBlocks = blocks.View();

    // mip 0 texel은 subsection마다 가장자리 정점을 갖는다.
    int32 side = SubsectionTexels * Subsections;
    Array<float> mip(allocator);
    REQUIRE(mip.TryResize(static_cast<usize>(side) * side));
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const int32 vertexX = x - x / SubsectionTexels;
            const int32 vertexY = y - y / SubsectionTexels;
            mip[static_cast<usize>(y * side + x)] =
                heights[static_cast<usize>(vertexY * Vertices + vertexX)];
        }
    }

    Array<VoxelBounds> boxes(allocator);
    for (int32 lod = 0; lod <= MaxLod; ++lod) {
        const int32 lodTexels = SubsectionTexels >> lod;
        if (lod > 0) {
            const int32 nextSide = side / 2;
            Array<float> next(allocator);
            REQUIRE(next.TryResize(static_cast<usize>(nextSide) * nextSide));
            for (int32 y = 0; y < nextSide; ++y) {
                for (int32 x = 0; x < nextSide; ++x) {
                    float sum = 0.0f;
                    int32 count = 0;
                    for (int32 sampleY = 0; sampleY < 2; ++sampleY) {
                        for (int32 sampleX = 0; sampleX < 2; ++sampleX) {
                            const int32 localX = x % lodTexels;
                            const int32 localY = y % lodTexels;
                            if ((localX == 0 && sampleX == 1) ||
                                (localX == lodTexels - 1 && sampleX == 0) ||
                                (localY == 0 && sampleY == 1) ||
                                (localY == lodTexels - 1 && sampleY == 0)) {
                                continue;
                            }

                            sum +=
                                mip[static_cast<usize>((y * 2 + sampleY) * side + x * 2 + sampleX)];
                            ++count;
                        }
                    }

                    next[static_cast<usize>(y * nextSide + x)] = sum / static_cast<float>(count);
                }
            }

            mip = Move(next);
            side = nextSide;
        }

        boxes.Clear();
        REQUIRE(render::AppendTerrainVoxelBounds(desc, static_cast<uint32>(lod), boxes));
        const int32 blocksPerSide =
            static_cast<int32>(render::TerrainHeightBlocksPerSide(ComponentQuads));
        const int32 merged = math::Max(1, (1 << lod) / 8);
        const int32 boxesPerSide = (blocksPerSide + merged - 1) / merged;
        REQUIRE(boxes.Size() == static_cast<usize>(boxesPerSide) * boxesPerSide);

        // 표면 점 하나를 그 xy를 담는 상자 모두와 견준다. ownOutside는 상자 크기의 자기 묶음 범위만
        // 봤다면 벗어났을 점의 수다.
        uint32 outside = 0;
        uint32 ownOutside = 0;
        uint32 points = 0;
        const int32 lodQuads = lodTexels - 1;
        for (int32 subsectionY = 0; subsectionY < Subsections; ++subsectionY) {
            for (int32 subsectionX = 0; subsectionX < Subsections; ++subsectionX) {
                for (int32 quadY = 0; quadY < lodQuads; ++quadY) {
                    for (int32 quadX = 0; quadX < lodQuads; ++quadX) {
                        const auto texel = [&](int32 x, int32 y) noexcept {
                            return static_cast<double>(
                                mip[static_cast<usize>((subsectionY * lodTexels + y) * side +
                                                       subsectionX * lodTexels + x)]);
                        };
                        const double corner[4] = {texel(quadX, quadY), texel(quadX + 1, quadY),
                                                  texel(quadX, quadY + 1),
                                                  texel(quadX + 1, quadY + 1)};
                        const int32 samples = 2 << lod;
                        const double quadSize = static_cast<double>(SubsectionQuads) / lodQuads;
                        for (int32 stepY = 0; stepY <= samples; ++stepY) {
                            for (int32 stepX = 0; stepX <= samples; ++stepX) {
                                const double u = static_cast<double>(stepX) / samples;
                                const double v = static_cast<double>(stepY) / samples;
                                // 대각선 (0, 0)–(1, 1)과 (1, 0)–(0, 1)의 두 표면이다.
                                const double forward =
                                    u >= v ? corner[0] + (corner[1] - corner[0]) * u +
                                                 (corner[3] - corner[1]) * v
                                           : corner[0] + (corner[2] - corner[0]) * v +
                                                 (corner[3] - corner[2]) * u;
                                const double backward =
                                    u + v <= 1.0 ? corner[0] + (corner[1] - corner[0]) * u +
                                                       (corner[2] - corner[0]) * v
                                                 : corner[3] + (corner[2] - corner[3]) * (1.0 - u) +
                                                       (corner[1] - corner[3]) * (1.0 - v);
                                const double x =
                                    subsectionX * SubsectionQuads + (quadX + u) * quadSize;
                                const double y =
                                    subsectionY * SubsectionQuads + (quadY + v) * quadSize;
                                const double boxQuads = 8.0 * merged;
                                const int32 boxX =
                                    math::Min(static_cast<int32>(x / boxQuads), boxesPerSide - 1);
                                const int32 boxY =
                                    math::Min(static_cast<int32>(y / boxQuads), boxesPerSide - 1);
                                const VoxelBounds& box =
                                    boxes[static_cast<usize>(boxY * boxesPerSide + boxX)];
                                const double low = math::Min(forward, backward);
                                const double high = math::Max(forward, backward);
                                // 표면 보간의 double 반올림만 허용한다.
                                constexpr double Rounding = 1.0e-4;
                                ++points;
                                outside += x < box.min.x || x > box.max.x || y < box.min.y ||
                                                   y > box.max.y || low < box.min.z - Rounding ||
                                                   high > box.max.z + Rounding
                                               ? 1u
                                               : 0u;
                                Vec2 own(1.0e9f, -1.0e9f);
                                for (int32 blockY = boxY * merged;
                                     blockY < math::Min((boxY + 1) * merged, blocksPerSide);
                                     ++blockY) {
                                    for (int32 blockX = boxX * merged;
                                         blockX < math::Min((boxX + 1) * merged, blocksPerSide);
                                         ++blockX) {
                                        const Vec2& block = blocks[static_cast<usize>(
                                            blockY * blocksPerSide + blockX)];
                                        own.x = math::Min(own.x, block.x);
                                        own.y = math::Max(own.y, block.y);
                                    }
                                }

                                ownOutside +=
                                    low < own.x - Rounding || high > own.y + Rounding ? 1u : 0u;
                            }
                        }
                    }
                }
            }
        }

        CHECK(points > 0 && outside == 0);
        CHECK((ownOutside != 0) == (lod != 0));
    }

    // 이웃을 보는 거리: LOD 2는 7칸이라 옆 묶음 하나까지, LOD 0은 자기 묶음만이다.
    for (Vec2& block : blocks) {
        block = Vec2(0.0f, 0.0f);
    }

    blocks[0] = Vec2(0.0f, 100.0f);
    boxes.Clear();
    REQUIRE(render::AppendTerrainVoxelBounds(desc, 2, boxes));
    CHECK(boxes[0].max.z == 100.0 && boxes[1].max.z == 100.0 && boxes[2].max.z == 0.0);
    boxes.Clear();
    REQUIRE(render::AppendTerrainVoxelBounds(desc, 0, boxes));
    CHECK(boxes[0].max.z == 100.0 && boxes[1].max.z == 0.0);
}

// 변환과 자료 없음: 상자는 world 축 정렬이고(z축 90° 회전·이동·scale), 묶음이 없으면 world bounds
// 하나다. 창에서 아주 먼 상자는 페이지를 건드리지 않는다.
TEST(TerrainVoxels_BoundsFollowTransform) {
    SystemAllocator allocator;
    Array<Vec2> blocks(allocator);
    REQUIRE(blocks.TryResize(render::TerrainHeightBlockCount(ComponentQuads)));
    for (Vec2& block : blocks) {
        block = Vec2(-1.0f, 3.0f);
    }

    TerrainRenderDesc desc = TerrainAt(0);
    // local x → world +y, local y → world −x다.
    Mat4d transform = Mat4d::Translation(Vec3d(1000.0, 2000.0, 300.0));
    transform.m[0] = 0.0;
    transform.m[1] = 10.0;
    transform.m[4] = -10.0;
    transform.m[5] = 0.0;
    transform.m[10] = 100.0;
    desc.localToWorld = transform;
    desc.heightBlocks = blocks.View();
    Array<VoxelBounds> boxes(allocator);
    REQUIRE(render::AppendTerrainVoxelBounds(desc, 0, boxes));
    REQUIRE(boxes.Size() == blocks.Size());
    // 묶음 (1, 0)은 local x 8–16, y 0–8이다.
    CHECK(boxes[1].min == Vec3d(920.0, 2080.0, 200.0) &&
          boxes[1].max == Vec3d(1000.0, 2160.0, 600.0));

    desc.heightBlocks = {};
    boxes.Clear();
    REQUIRE(render::AppendTerrainVoxelBounds(desc, 3, boxes));
    REQUIRE(boxes.Size() == 1);
    CHECK(boxes[0].min == desc.bounds.origin - desc.bounds.boxExtent &&
          boxes[0].max == desc.bounds.origin + desc.bounds.boxExtent);

    VoxelConeTracingSettings settings;
    settings.pagesPerAxis = 4;
    uint8 pages[4 * 4 * 4] = {};
    const VoxelBounds farAway[] = {
        VoxelBounds{Vec3d(1.0e15, 0.0, 0.0), Vec3d(2.0e15, 10.0, 10.0)},
        VoxelBounds{Vec3d(-2.0e15, 0.0, 0.0), Vec3d(-1.0e15, 10.0, 10.0)}};
    render::MarkTerrainVoxelPages(settings, 0, IntVec3(-2, -2, -2), farAway, pages);
    CHECK(CountPages(pages) == 0);
    // 페이지 800 cm: x −1..1, y·z 0이다.
    const VoxelBounds nearby[] = {VoxelBounds{Vec3d(-10.0, 0.0, 0.0), Vec3d(810.0, 10.0, 10.0)}};
    render::MarkTerrainVoxelPages(settings, 0, IntVec3(-2, -2, -2), nearby, pages);
    CHECK(CountPages(pages) == 3);
    CHECK(pages[(2 * 4 + 2) * 4 + 1] == 1 && pages[(2 * 4 + 2) * 4 + 3] == 1);
}

// 가파른 산(평균 기울기 33°)이 점유하는 페이지는 표면이 지나는 페이지를 모두 담고 그 수의 2배를
// 넘지 않는다. component 상자로 점유하면 단계 0에서 2배를 넘는다.
TEST(TerrainVoxels_OccupancyFollowsSurface) {
    VoxelBench bench;
    REQUIRE(bench.ready);
    constexpr int32 Vertices = ComponentQuads + 1;
    // 진폭 700 cm, 파장 63칸의 두 방향 물결이다(local 높이 단위는 scale 100으로 나눈 값).
    constexpr double Amplitude = 700.0 / QuadSize;
    Array<float> heights(bench.allocator);
    REQUIRE(heights.TryResize(static_cast<usize>(Vertices) * Vertices));
    for (int32 y = 0; y < Vertices; ++y) {
        for (int32 x = 0; x < Vertices; ++x) {
            const double wave = 2.0 * math::Pi<double> / SubsectionQuads;
            heights[static_cast<usize>(y * Vertices + x)] =
                static_cast<float>(Amplitude * (math::Sin(wave * x) + math::Cos(wave * y)));
        }
    }

    Array<Vec2> blocks(bench.allocator);
    REQUIRE(MakeHeightBlocks(heights.View(), blocks));
    TerrainRenderDesc desc = TerrainAt(0);
    desc.heightBlocks = blocks.View();
    const RenderTerrainAdd adds[] = {{TerrainId(0), desc}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.Track(BothReady));

    const int32 side = static_cast<int32>(bench.settings.pagesPerAxis);
    const usize levelPages = static_cast<usize>(side) * side * side;
    REQUIRE(bench.tracker.Pages().Size() == levelPages * bench.settings.levels);
    Array<uint8> surface(bench.allocator);
    REQUIRE(surface.TryResize(levelPages));
    usize levelZeroPages = 0;
    for (uint32 level = 0; level < bench.settings.levels; ++level) {
        for (uint8& page : surface) {
            page = 0;
        }

        // LOD 0 칸마다의 상자를 표면이 지나는 자리로 본다.
        const IntVec3 window = render::VoxelWindowOriginAt(bench.settings, level, bench.camera);
        for (int32 y = 0; y < ComponentQuads; ++y) {
            for (int32 x = 0; x < ComponentQuads; ++x) {
                const usize at = static_cast<usize>(y * Vertices + x);
                const float a = heights[at];
                const float b = heights[at + 1];
                const float c = heights[at + Vertices];
                const float d = heights[at + Vertices + 1];
                const double low = math::Min(math::Min(a, b), math::Min(c, d)) * QuadSize;
                const double high = math::Max(math::Max(a, b), math::Max(c, d)) * QuadSize;
                const VoxelBounds quad[] = {
                    VoxelBounds{Vec3d(x * QuadSize, y * QuadSize, low),
                                Vec3d((x + 1) * QuadSize, (y + 1) * QuadSize, high)}};
                render::MarkTerrainVoxelPages(bench.settings, level, window, quad, surface.View());
            }
        }

        const Span<const uint8> pages = bench.tracker.Pages().Slice(level * levelPages, levelPages);
        const usize surfaceCount = CountPages(surface.View());
        const usize occupied = CountPages(pages);
        levelZeroPages = level == 0 ? occupied : levelZeroPages;
        CHECK(surfaceCount > 0 && occupied >= surfaceCount && occupied <= surfaceCount * 2);
        for (usize page = 0; page < levelPages; ++page) {
            CHECK(surface[page] == 0 || pages[page] != 0);
        }
    }

    // 묶음이 없으면 component 상자 전체다.
    TerrainRenderDesc boxed = TerrainAt(0);
    REQUIRE(bench.Replace(0, boxed));
    bench.tracker.Clear();
    REQUIRE(bench.Track(BothReady));
    const usize boxPages = CountPages(bench.tracker.Pages().Slice(0, levelPages));
    CHECK(boxPages > levelZeroPages * 2);
}

// 바뀜 추적: 처음은 두 행 모두 dirty, 그대로면 아무것도 없고, 그림자 설정만 바뀌면 없다. 내용
// 번호는 그 행의 상자만, 머티리얼은 그 머티리얼을 쓰는 단계만 dirty다. 머티리얼 값만 바뀌면
// stale이다.
TEST(TerrainVoxels_TracksOnlyWhatChanges) {
    VoxelBench bench;
    REQUIRE(bench.ready);
    // LOD 0은 텍스처 머티리얼, LOD ≥ 1은 단색 머티리얼이다(단계 0·1이 LOD 0, 2·3이 LOD 1·2).
    const RenderMaterialId materials[] = {TexturedMaterialId, renderer_test::DrawMaterialId};
    const uint8 lodToMaterial[MaxLod + 1] = {0, 1, 1, 1, 1, 1};
    TerrainRenderDesc first = TerrainAt(0);
    first.materials = materials;
    first.lodToMaterial = lodToMaterial;
    TerrainRenderDesc second = TerrainAt(1);
    const RenderTerrainAdd adds[] = {{TerrainId(0), first}, {TerrainId(1), second}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.Track(BothReady));
    uint32 dirty = 0;
    uint32 stale = 0;
    CollectChanges(bench.tracker, dirty, stale);
    CHECK(bench.tracker.Changes().Size() == 2 && dirty == AllFourLevels && stale == 0);
    REQUIRE(bench.tracker.Rows().Size() == 2);
    CHECK(bench.tracker.Rows()[0].lods[1] == 0 && bench.tracker.Rows()[0].lods[2] == 1 &&
          bench.tracker.Rows()[0].lods[3] == 2);
    const usize pageCount = CountPages(bench.tracker.Pages());
    CHECK(pageCount > 0);

    REQUIRE(bench.Track(BothReady));
    CHECK(bench.tracker.Changes().IsEmpty() && CountPages(bench.tracker.Pages()) == pageCount);

    // 그림자 설정·decal 수신은 voxel 결과와 무관하다(행 revision은 오른다).
    const uint64 revision = bench.table.Revision(0);
    first.castShadow = false;
    first.receivesDecals = false;
    REQUIRE(bench.Replace(0, first));
    REQUIRE(bench.Track(BothReady));
    CHECK(bench.table.Revision(0) != revision && bench.tracker.Changes().IsEmpty());

    // 행 1의 높이나 구멍의 texel만 바뀌었다: 옛 상자와 새 상자(같은 자리)뿐이다.
    uint32 TerrainRenderDesc::* const contents[] = {&TerrainRenderDesc::heightmapRevision,
                                                    &TerrainRenderDesc::holeRevision};
    for (uint32 TerrainRenderDesc::* const content : contents) {
        second.*content = 7;
        REQUIRE(bench.Replace(1, second));
        REQUIRE(bench.Track(BothReady));
        REQUIRE(bench.tracker.Changes().Size() == 2);
        for (const TerrainVoxelChange& change : bench.tracker.Changes()) {
            CHECK(change.dirtyLevels == AllFourLevels && change.staleLevels == 0 &&
                  change.bounds.min.x == ComponentSize);
        }
    }

    // 텍스처 머티리얼의 값만 바뀌었다: LOD 0을 쓰는 단계 0·1만 stale이고 점유는 그대로다.
    const render::RenderTextureRef replacement[] = {render::RenderTextureRef{SlotHandle{9, 1}}};
    render::RenderMaterialUpdate update;
    update.id = TexturedMaterialId;
    update.textures = replacement;
    const render::RenderTextureExtent replacementExtents[] = {{64, 64, 1}};
    update.textureExtents = replacementExtents;
    REQUIRE(bench.materials.table.Update(update));
    REQUIRE(bench.Track(BothReady));
    CollectChanges(bench.tracker, dirty, stale);
    CHECK(bench.tracker.Changes().Size() == 1 && dirty == 0 && stale == 0x3u);

    // custom primitive data만 바뀌면 그 행의 모든 단계가 stale이다.
    const float values[] = {0.5f};
    const render::RenderTerrainCustomPrimitiveDataUpdate valueUpdates[] = {{TerrainId(0), values}};
    SceneChangeList valueChanges;
    valueChanges.terrainCustomPrimitiveDataUpdates = valueUpdates;
    REQUIRE(bench.Apply(valueChanges));
    REQUIRE(bench.Track(BothReady));
    CollectChanges(bench.tracker, dirty, stale);
    CHECK(bench.tracker.Changes().Size() == 1 && dirty == 0 && stale == AllFourLevels);
    first.customPrimitiveData = values;

    // 거친 LOD의 머티리얼을 바꾸면 단계 2·3만 dirty다.
    const RenderMaterialId swapped[] = {TexturedMaterialId, TexturedMaterialId};
    first.materials = swapped;
    REQUIRE(bench.Replace(0, first));
    REQUIRE(bench.Track(BothReady));
    CollectChanges(bench.tracker, dirty, stale);
    CHECK(dirty == 0xCu && stale == 0);

    // 자리를 옮기면 옛 상자와 새 상자가 모두 dirty다.
    TerrainRenderDesc moved = first;
    moved.localToWorld.m[14] = 500.0;
    moved.bounds.origin.z = 500.0;
    REQUIRE(bench.Replace(0, moved));
    REQUIRE(bench.Track(BothReady));
    REQUIRE(bench.tracker.Changes().Size() == 2);
    CHECK(bench.tracker.Changes()[0].bounds.max.z == HeightExtent &&
          bench.tracker.Changes()[1].bounds.max.z == HeightExtent + 500.0);
}

// 넣는 행: 준비되지 않은 행, 안 보이는 행, 투명·물 머티리얼, 기다리는 머티리얼은 점유하지 않고,
// 다시 들어오면 dirty다. LOD 블록이 없으면(상한 초과) 지형이 모두 빠진다. 창이 움직이면 점유만 다시
// 만든다.
TEST(TerrainVoxels_LeavesOutWhatIsNotDrawn) {
    VoxelBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = TerrainAt(0);
    const RenderTerrainAdd adds[] = {{TerrainId(0), desc}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.Track(BothReady));
    const usize pageCount = CountPages(bench.tracker.Pages());
    REQUIRE(pageCount > 0);

    const auto leaves = [&](Span<const uint8> readyRows) noexcept {
        uint32 dirty = 0;
        uint32 stale = 0;
        if (!bench.Track(readyRows)) {
            return false;
        }

        CollectChanges(bench.tracker, dirty, stale);
        return bench.tracker.Changes().Size() == 1 && dirty == AllFourLevels && stale == 0 &&
               CountPages(bench.tracker.Pages()) == 0;
    };
    const auto returns = [&]() noexcept {
        uint32 dirty = 0;
        uint32 stale = 0;
        if (!bench.Track(BothReady)) {
            return false;
        }

        CollectChanges(bench.tracker, dirty, stale);
        return bench.tracker.Changes().Size() == 1 && dirty == AllFourLevels && stale == 0 &&
               CountPages(bench.tracker.Pages()) == pageCount;
    };

    // heightmap이 준비되지 않음(readyRows 거짓·짧음)이다.
    const uint8 notReady[] = {0};
    CHECK(leaves(notReady) && returns());
    CHECK(leaves({}) && returns());

    TerrainRenderDesc hidden = desc;
    hidden.visibleInMainPass = false;
    REQUIRE(bench.Replace(0, hidden));
    CHECK(leaves(BothReady));
    REQUIRE(bench.Replace(0, desc));
    CHECK(returns());

    const RenderMaterialId unvoxelized[] = {TranslucentMaterialId, WaterMaterialId};
    for (const RenderMaterialId material : unvoxelized) {
        const RenderMaterialId single[] = {material};
        TerrainRenderDesc blended = desc;
        blended.materials = single;
        REQUIRE(bench.Replace(0, blended));
        CHECK(leaves(BothReady));
        REQUIRE(bench.Replace(0, desc));
        CHECK(returns());
    }

    // 투명 머티리얼이 한 LOD에만 있으면 그 LOD를 쓰는 단계만 빠진다.
    const RenderMaterialId mixed[] = {renderer_test::DrawMaterialId, TranslucentMaterialId};
    const uint8 lodToMaterial[MaxLod + 1] = {0, 1, 1, 1, 1, 1};
    TerrainRenderDesc partial = desc;
    partial.materials = mixed;
    partial.lodToMaterial = lodToMaterial;
    REQUIRE(bench.Replace(0, partial));
    REQUIRE(bench.Track(BothReady));
    CHECK(bench.tracker.Rows()[0].levels == 0x3u);
    REQUIRE(bench.Replace(0, desc));
    REQUIRE(bench.Track(BothReady));

    // LOD 블록이 없으면 지형이 없는 것으로 본다.
    REQUIRE(bench.tracker.Update(bench.table, bench.materials.table, bench.settings, {}, BothReady,
                                 bench.camera));
    CHECK(CountPages(bench.tracker.Pages()) == 0 && bench.tracker.Rows()[0].levels == 0);
    CHECK(returns());

    // 카메라가 멀어지면 창 밖이라 단계 0은 비고 바뀐 행은 없다.
    bench.camera = Vec3d(-1.0e5, 0.0, 0.0);
    REQUIRE(bench.Track(BothReady));
    const usize levelPages = bench.tracker.Pages().Size() / bench.settings.levels;
    CHECK(bench.tracker.Changes().IsEmpty());
    CHECK(CountPages(bench.tracker.Pages().Slice(0, levelPages)) == 0);

    // 행을 지우면 옛 상자가 dirty다.
    const RenderTerrainId removed[] = {TerrainId(0)};
    SceneChangeList changes;
    changes.terrainRemoves = removed;
    REQUIRE(bench.Apply(changes));
    CHECK(leaves(BothReady));
}

// Renderer: VoxelConeTracing을 요청한 view가 있을 때만 voxel 단계 블록을 만들고 view 블록 뒤에
// 싣는다. voxel 블록까지 넣으면 상한을 넘는 프레임은 블록만 빼고 화면 지형은 그대로 그린다.
TEST(TerrainVoxels_RendererLodBlocks) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    render::IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    renderer.SetIndirectLightingCaps(caps);
    VoxelConeTracingSettings settings;
    settings.levels = 3;
    renderer.SetVoxelConeTracingSettings(settings);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    const RenderTerrainAdd adds[] = {{TerrainId(0), TerrainAt(0)}, {TerrainId(1), TerrainAt(1)}};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.terrainAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const uint32 viewCount = static_cast<uint32>(renderer.Views().Size());
    const render::TerrainFrame& frame = renderer.Terrain();
    REQUIRE(frame.lodCellCount == 2 && renderer.TerrainVoxelLods().Size() == 2u * 3u);
    CHECK(renderer.TerrainVoxelLodBlock(0) == viewCount);
    // LOD 영역은 view 블록 + 단계 셋이고 단계 2(voxel 200 cm)는 LOD 1이다.
    CHECK(frame.lodElementCount == (2u * (viewCount + 3u) + 3u) / 4u);
    const uint32 lastBlock = renderer.TerrainVoxelLodBlock(2) * frame.lodCellCount;
    for (uint32 cell = 0; cell < 2; ++cell) {
        CHECK(renderer.TerrainVoxelLods()[2 * 2 + cell] == 1.0f);
        CHECK(frame.data[(lastBlock + cell) / 4][(lastBlock + cell) % 4] == 1.0f);
    }

    const usize draws = renderer.Views()[0].terrainDraws.Size();
    CHECK(draws > 0);

    // 상한을 voxel 블록이 들어가지 않는 만큼으로 줄인다.
    const uint32 withVoxels = static_cast<uint32>(frame.data.Size());
    render::RendererFramePacket next;
    next.scene = Scene;
    next.views = packet.views;
    renderer.SetMaxTerrainDataElements(withVoxels - 1);
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.TerrainVoxelLods().IsEmpty() && !renderer.Terrain().overLimit);
    CHECK(renderer.Views()[0].terrainDraws.Size() == draws &&
          renderer.Terrain().data.Size() < withVoxels);
    renderer.SetMaxTerrainDataElements(withVoxels);
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.TerrainVoxelLods().Size() == 2u * 3u);

    // 요청한 view가 없으면 만들지 않는다.
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::None;
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.TerrainVoxelLods().IsEmpty() && !renderer.Terrain().data.IsEmpty());
}

} // namespace terrain_voxels_tests_file
