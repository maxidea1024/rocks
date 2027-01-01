#include "TerrainDrawBench.h"
#include "VirtualShadowCandidates.h"
#include "VirtualShadowCasterBench.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Platform/Memory.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshReference.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 화면마다 그리기가 다른 지형과 입자를 가상 그림자에 모으는 시험이다(Docs/Design/VirtualShadows
// 5.5절). 기준은 그림자 atlas가 쓰는 AppendTerrainShadowDraws와 AppendInstanceBatches다.
using namespace rocks;
using namespace rocks::render;

namespace virtual_shadow_view_draws_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using terrain_draw_bench::Terrain;
using terrain_draw_bench::TerrainAt;
using test::NFailAllocator;
using virtual_shadow_test::CandidatesOf;
using virtual_shadow_test::CasterBench;

constexpr RenderMaterialId LimitedId{SlotHandle{11, 1}};
constexpr RenderMaterialId WideLimitedId{SlotHandle{12, 1}};
constexpr float LimitedOffset = 40.0f;
constexpr float WideOffset = 300.0f;
constexpr uint32 ViewCount = 2;

renderer_test::TestMaterialOptions LimitedOptions(float extent, uint8 shaderSet) noexcept {
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = extent;
    options.shaderSet = shaderSet;
    return options;
}

struct ViewDrawsBench : CasterBench {
    ViewDrawsBench()
        : limited(scene.allocator, LimitedOptions(LimitedOffset, 0x70)),
          wideLimited(scene.allocator, LimitedOptions(WideOffset, 0x71)),
          particles(scene.allocator), batches(scene.allocator), draws(scene.allocator),
          candidates(scene.allocator), screens(scene.allocator) {
        settings.radixSortThreshold = -1;
        ready = scene.ready && lights.ready && limited.ready && wideLimited.ready &&
                scene.materials.table.Add(LimitedId, limited.Desc()).IsOk() &&
                scene.materials.table.Add(WideLimitedId, wideLimited.Desc()).IsOk();
        for (uint32 index = 0; ready && index < ViewCount; ++index) {
            ViewDesc desc;
            desc.id = ViewId{SlotHandle{index, 1}};
            // 둘째 화면은 입자에서 더 멀다.
            desc.cameraLocation = Vec3d(-100.0 - 200.0 * index, 0.0, 0.0);
            desc.horizontalFov = math::HalfPi<double>;
            desc.nearPlane = 10.0;
            desc.renderSize = IntVec2(64, 64);
            desc.bufferSize = IntVec2(64, 64);
            auto view = MakeRenderView(desc);
            ready = view.IsOk() && screens.TryEmplaceBack(scene.allocator).IsOk();
            if (ready) {
                screens[index].view = view.Value();
            }
        }
    }

    ~ViewDrawsBench() {
        // 이 도우미의 머티리얼을 쓰는 행이 먼저 사라져야 한다.
        scene.scene.Clear(scene.meshes, scene.materials);
    }

    // 렌더러와 같은 차례다: 물체와 지형, 최대 변위, 입자, GPU Scene.
    bool Apply(const SceneChangeList& changes = {}) noexcept {
        ++scene.frame;
        if (!scene.scene.ApplyInstanceChanges(changes, scene.meshes, scene.materials,
                                              scene.frame) ||
            !scene.polyte.Update(scene.frame) ||
            !scene.polyte.UpdateSections(scene.scene, scene.meshes, scene.materials)) {
            return false;
        }

        scene.scene.ApplyTerrains(changes, scene.materials, scene.gpu);
        scene.scene.UpdateTerrainWorldOffsets(scene.materials, scene.gpu);
        particleFrame.values = Span<const float>(values);
        particleFrame.batches = batches.View();
        if (!particles.Build(particleFrame, settings, 1u << 16, scene.meshes, scene.materials,
                             scene.scene, scene.frame) ||
            !scene.gpu.Update(scene.scene, scene.meshes, scene.frame, scene.Sections())) {
            return false;
        }

        return true;
    }

    // GPU에 올릴 자료를 본 뒤에 부른다.
    bool FinishUpload() noexcept {
        scene.gpu.MarkUploaded();
        scene.gpu.SetBufferRows(scene.gpu.WantedRows());
        particles.SetGpuRows(scene.gpu);
        return SetLods();
    }

    // 화면마다 LOD가 다르다.
    bool SetLods() noexcept {
        for (uint32 index = 0; index < ViewCount; ++index) {
            Array<float>& lods = screens[index].terrainLods;
            if (!lods.TryResize(scene.scene.Terrains().LodCellCount())) {
                return false;
            }

            for (float& lod : lods) {
                lod = LodOf(index);
            }
        }

        return true;
    }

    static float LodOf(uint32 view) noexcept {
        return view == 0 ? 0.25f : 2.25f;
    }

    bool AddTerrains(Span<const RenderTerrainAdd> adds) noexcept {
        SceneChangeList changes;
        changes.terrainAdds = adds;
        return Apply(changes) && FinishUpload();
    }

    // 화면의 카메라에서 x로 110, 210, 310 cm 떨어진 입자 셋을 가진 물체다. 묶음은 거리로 뺀다.
    bool AddParticles(uint32 index, RenderMaterialId material, bool castShadow = true) noexcept {
        RenderInstanceAdd add;
        add.id = renderer_test::InstanceId(index);
        add.desc.kind = RenderInstanceKind::Particles;
        add.desc.flags = renderer_test::PlainInstanceFlags | RenderInstanceMovable;
        add.desc.localBounds.extent = Vec3d(200.0, 200.0, 200.0);
        add.desc.localBounds.sphereRadius = 347.0;
        RenderParticleBatch batch;
        batch.object = add.id;
        batch.material = material;
        batch.count = ParticleCount;
        batch.floatStride = ParticleCount;
        batch.castShadow = castShadow;
        batch.attributes.Bind(RenderSpriteAttribute::Position, 0);
        batch.cull.distanceCulling = true;
        batch.cull.minDistance = 0.0f;
        batch.cull.maxDistance = 450.0f;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return batches.TryPushBack(batch).IsOk() && Apply(changes) && FinishUpload();
    }

    VirtualShadowViewSources Sources() noexcept {
        VirtualShadowViewSources sources;
        sources.views = screens.View();
        sources.materials = &scene.materials.table;
        sources.particles = &particles;
        return sources;
    }

    bool Add(uint32 light, uint32 view, Span<const uint32> rows) noexcept {
        VirtualShadowCasterRules rules;
        rules.terrain = true;
        const Array<RenderViewResult> none(scene.allocator);
        return Collect(light, rows, rules) &&
               draws.AddLight(lights.maps, light, view, none.View(), *casters).IsOk();
    }

    // 물체의 그리기다. 없으면 null이다.
    const VirtualShadowViewRow* FindRow(uint32 view, bool terrain, uint32 row) const noexcept {
        for (const VirtualShadowViewRow& kept : draws.ViewRows()) {
            if (kept.view == view && kept.terrain == terrain && kept.row == row) {
                return &kept;
            }
        }

        return nullptr;
    }

    // light(Lights의 번호)의 후보 가운데 GPU 행이 gpuRow인 것이다. 없거나 여럿이면 null이다.
    // 다음에 부를 때까지 쓸 수 있다.
    const VirtualShadowMeshCandidate* FindCandidate(uint32 light, uint32 gpuRow) noexcept {
        candidates = CandidatesOf(draws, scene.allocator);
        const VirtualShadowMeshCandidate* found = nullptr;
        uint32 count = 0;
        for (const VirtualShadowMeshCandidate& candidate : candidates) {
            if (candidate.light == light &&
                (candidate.row & polyte_layout::PolyteRowMask) == gpuRow) {
                found = &candidate;
                ++count;
            }
        }

        return count == 1 ? found : nullptr;
    }

    // 화면 view의 지형 그리기가 atlas의 것과 같고, light의 후보가 그것을 가리키는가다.
    bool MatchesTerrain(uint32 light, uint32 view) noexcept {
        const RenderTerrainTable& table = scene.scene.Terrains();
        Array<TerrainDrawItem> items(scene.allocator);
        Array<ShadowStaticCaster> unused(scene.allocator);
        if (!AppendTerrainShadowDraws(table, scene.materials.table,
                                      terrain_draw_bench::Cascade(5000.0),
                                      screens[view].terrainLods.View(), false, items, unused) ||
            items.IsEmpty()) {
            return false;
        }

        for (const TerrainDrawItem& item : items) {
            const VirtualShadowViewRow* const row = FindRow(view, true, item.row);
            const VirtualShadowMeshCandidate* const candidate =
                FindCandidate(light, table.GpuRow(item.row));
            if (row == nullptr || row->draws.count != 1 || candidate == nullptr ||
                candidate->maps == 0 || candidate->firstDraw != row->draws.first ||
                candidate->drawCount != 1) {
                return false;
            }

            const InstanceBatch& batch = draws.Draws()[draws.DrawLists()[row->draws.first]];
            if (batch.pass != item.pass || batch.cull != item.cull ||
                !(batch.material == item.material) || batch.terrainRow != item.row ||
                batch.terrainLod != item.lod || batch.terrainLodBlock != view ||
                VirtualShadowItemInstances(batch) != 1) {
                return false;
            }
        }

        usize listed = 0;
        for (const VirtualShadowMeshCandidate& candidate : candidates) {
            listed += candidate.light == light ? 1u : 0u;
        }

        return listed == items.Size();
    }

    static constexpr uint32 ParticleCount = 3;

    renderer_test::TestMaterial limited;
    renderer_test::TestMaterial wideLimited;
    ParticleDrawTable particles;
    ParticleDrawSettings settings;
    RenderParticleFrame particleFrame;
    Array<RenderParticleBatch> batches;
    float values[ParticleCount * 3] = {10.0f, 110.0f, 210.0f};
    VirtualShadowMeshDraws draws;
    Array<VirtualShadowMeshCandidate> candidates;
    Array<RenderViewResult> screens;
    bool ready = false;
};

RenderTerrainAdd TerrainOf(uint32 index, const RenderMaterialId (&materials)[1]) noexcept {
    RenderTerrainAdd add{Terrain(index), TerrainAt(200.0 * (index % 3), 200.0 * (index / 3))};
    add.desc.materials = materials;
    return add;
}

// 최대 변위는 머티리얼 가운데 가장 큰 값이고, 하나라도 끝을 모르면 자르지 않는다. GPU 행에도 같은
// 값이 있다. 머티리얼이 바뀌면 다시 본다.
TEST(RenderTerrainTable_WorldOffsetsFollowTheMaterials) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId mixed[] = {DrawMaterialId, WideLimitedId, LimitedId};
    const RenderMaterialId unbounded[] = {LimitedId, PolyteSceneBench::WorldOffsetId};
    RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                               {Terrain(1), TerrainAt(200.0)},
                               {Terrain(2), TerrainAt(400.0)}};
    adds[0].desc.materials = plain;
    adds[1].desc.materials = mixed;
    adds[2].desc.materials = unbounded;
    SceneChangeList changes;
    changes.terrainAdds = adds;
    REQUIRE(bench.Apply(changes));
    const RenderTerrainTable& table = bench.scene.scene.Terrains();
    CHECK(!table.WorldOffsetActive(0) && table.WorldOffsetExtent(0) == 0.0f);
    CHECK(!table.HasUnboundedWorldOffset(0));
    CHECK(table.WorldOffsetActive(1) && table.WorldOffsetExtent(1) == WideOffset);
    CHECK(!table.HasUnboundedWorldOffset(1));
    CHECK(table.WorldOffsetActive(2) && table.WorldOffsetExtent(2) == 0.0f);
    CHECK(table.HasUnboundedWorldOffset(2));

    // 이번에 올릴 자료에서 행의 값을 본다.
    const auto uploaded = [&bench, &table](uint32 row, float expected) noexcept {
        const uint32 gpuRow = table.GpuRow(row);
        for (const GpuSceneUploadRange& range : bench.scene.gpu.UploadRanges()) {
            if (gpuRow < range.firstRow || gpuRow - range.firstRow >= range.rowCount) {
                continue;
            }

            const usize first =
                range.firstFloat4 + usize{gpuRow - range.firstRow} * GpuSceneInstanceFloat4Count;
            const Span<const shader::ShaderFloat4> data = bench.scene.gpu.UploadData();
            return data[first + GpuSceneWorldOffsetFloat4].x == expected &&
                   data[first + GpuSceneBoundsPadFloat4].x == expected;
        }

        return false;
    };
    CHECK(uploaded(0, 0.0f) && uploaded(1, WideOffset) && uploaded(2, 0.0f));
    REQUIRE(bench.FinishUpload() && bench.Apply() && bench.FinishUpload());

    // 바뀐 것이 없으면 행을 다시 올리지 않는다.
    REQUIRE(bench.Apply() && bench.scene.gpu.UploadRanges().IsEmpty() && bench.FinishUpload());

    // 머티리얼의 값이 달라지면 알린 뒤에 따라온다. 행 자체는 바뀌지 않았다.
    REQUIRE(bench.scene.materials.table.Replace(WideLimitedId, bench.limited.Desc()));
    REQUIRE(bench.Apply());
    CHECK(table.WorldOffsetExtent(1) == WideOffset);
    REQUIRE(bench.FinishUpload());
    bench.scene.scene.Terrains().MarkMaterialsChanged();
    REQUIRE(bench.Apply());
    CHECK(table.WorldOffsetExtent(1) == LimitedOffset && uploaded(1, LimitedOffset));
    REQUIRE(bench.FinishUpload());

    // 지형의 머티리얼을 갈아 끼우면 곧바로 따라온다.
    TerrainRenderDesc changed = TerrainAt(400.0);
    changed.materials = plain;
    const RenderTerrainUpdate update{Terrain(2), changed};
    SceneChangeList updates;
    updates.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
    REQUIRE(bench.Apply(updates));
    CHECK(!table.WorldOffsetActive(2) && !table.HasUnboundedWorldOffset(2));
}

// 지형을 고르는 규칙이다: 켰을 때만, 그림자를 드리우고 광원에 닿는 것을, 최대 변위만큼 넓혀
// 고른다.
TEST(VirtualShadowCasters_SelectsTerrain) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId wide[] = {WideLimitedId};
    const RenderMaterialId unbounded[] = {PolyteSceneBench::WorldOffsetId};
    RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                               {Terrain(1), TerrainAt(200.0)},
                               {Terrain(2), TerrainAt(400.0)},
                               {Terrain(3), TerrainAt(1000.0)},
                               {Terrain(4), TerrainAt(1000.0, 200.0)}};
    adds[1].desc.castShadow = false;
    adds[2].desc.materials = unbounded;
    // 전구(반지름 800)에서 973 cm라 구(90 cm)는 닿지 않는다. 넓히면 닿는다.
    adds[4].desc.materials = wide;
    REQUIRE(bench.AddTerrains(adds));
    const RenderTerrainTable& table = bench.scene.scene.Terrains();
    const Span<const uint32> none;
    VirtualShadowCasterRules rules;
    REQUIRE(bench.Collect(bench.lights.lamp, none, rules));
    CHECK(bench.casters->TerrainRows().IsEmpty());
    rules.terrain = true;
    REQUIRE(bench.Collect(bench.lights.lamp, none, rules));
    const Span<const VirtualShadowTerrainRow> rows = bench.casters->TerrainRows();
    REQUIRE(rows.Size() == 3);
    const uint32 expected[] = {0, 2, 4};
    const uint32 flags[] = {polyte_layout::PolyteDrawsStatic,
                            polyte_layout::PolyteAlwaysVisible | polyte_layout::PolyteDeforms,
                            polyte_layout::PolyteDeforms};
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(rows[index].row == expected[index] && rows[index].caster.maps != 0);
        CHECK(rows[index].caster.row == (table.GpuRow(expected[index]) | flags[index]));
    }

    const BoxSphereBounds<double>& bounds = table.Desc(0).bounds;
    CHECK(rows[0].caster.maps == VirtualShadowMapsTouching(bench.lights.MapsOf(bench.lights.lamp),
                                                           bounds.origin, bounds.sphereRadius));

    // 굽지 않은 정적 물체라 구운 것만 그리거나 정적인 것을 빼면 나오지 않는다.
    rules.casters = ShadowCasterSet::Baked;
    REQUIRE(bench.Collect(bench.lights.lamp, none, rules));
    CHECK(bench.casters->TerrainRows().IsEmpty());
    rules.casters = ShadowCasterSet::Unbaked;
    REQUIRE(bench.Collect(bench.lights.lamp, none, rules));
    CHECK(bench.casters->TerrainRows().Size() == 3);
    rules.unbuilt = UnbuiltCasterRule::SkipStatic;
    REQUIRE(bench.Collect(bench.lights.lamp, none, rules));
    CHECK(bench.casters->TerrainRows().IsEmpty());
}

// 화소의 모양이 달라지는 머티리얼의 지형은, 정점을 옮기지 않아도 늘 동적 층에 그린다.
TEST(VirtualShadowCasters_AnimatedTerrainStaysDynamic) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.animatesPixelShape = true;
    options.shaderSet = 0x72;
    const renderer_test::TestMaterial blinking(allocator, options);
    ViewDrawsBench bench;
    constexpr RenderMaterialId BlinkingId{SlotHandle{13, 1}};
    REQUIRE(bench.ready && blinking.ready &&
            bench.scene.materials.table.Add(BlinkingId, blinking.Desc()));
    const RenderMaterialId mixed[] = {DrawMaterialId, BlinkingId};
    RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    adds[1].desc.materials = mixed;
    REQUIRE(bench.AddTerrains(adds));
    const RenderTerrainTable& table = bench.scene.scene.Terrains();
    CHECK(!table.ShapeChanges(0) && table.ShapeChanges(1));
    CHECK(!table.WorldOffsetActive(1) && !table.HasUnboundedWorldOffset(1));

    VirtualShadowCasterRules rules;
    rules.terrain = true;
    REQUIRE(bench.Collect(bench.lights.lamp, {}, rules));
    const Span<const VirtualShadowTerrainRow> rows = bench.casters->TerrainRows();
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].caster.row == (table.GpuRow(0) | polyte_layout::PolyteDrawsStatic));
    CHECK(rows[1].caster.row == (table.GpuRow(1) | polyte_layout::PolyteDeforms));

    VirtualShadowSceneState state(bench.scene.allocator);
    const PolyteRowSource source(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                                 bench.scene.polyte);
    VirtualShadowStateInputs inputs;
    inputs.scene = &bench.scene.scene;
    inputs.polyte = &source;
    inputs.terrain = true;
    inputs.materials = &bench.scene.materials.table;
    inputs.scheduler = &bench.scheduler;
    REQUIRE(state.Update(inputs) && state.Changes().Size() == 2);
    CHECK(state.Changes()[0].touchesStatic && !state.Changes()[1].touchesStatic);
}

// 지형이 고른 캐시 방식이 층을 정한다(13.3절). 고르는 곳과 견주는 곳이 같은 답을 쓴다.
TEST(VirtualShadowCasters_TerrainCacheBehaviorChoosesTheLayer) {
    constexpr RenderShadowCacheBehavior Behaviors[] = {
        RenderShadowCacheBehavior::Auto, RenderShadowCacheBehavior::Always,
        RenderShadowCacheBehavior::Rigid, RenderShadowCacheBehavior::Static};
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.shaderSet = 0x73;
    const renderer_test::TestMaterial waving(allocator, options);
    ViewDrawsBench bench;
    constexpr RenderMaterialId WavingId{SlotHandle{13, 1}};
    REQUIRE(bench.ready && waving.ready &&
            bench.scene.materials.table.Add(WavingId, waving.Desc()));
    const RenderMaterialId materials[] = {WavingId, WavingId};
    // 앞의 넷은 가만히 있는 머티리얼, 뒤의 넷은 흔들리는 머티리얼이다.
    RenderTerrainAdd adds[8];
    for (uint32 row = 0; row < 8; ++row) {
        adds[row] = RenderTerrainAdd{Terrain(row), TerrainAt(200.0 * row)};
        adds[row].desc.shadowCacheBehavior = Behaviors[row % 4];
        if (row >= 4) {
            adds[row].desc.materials = materials;
        }
    }

    REQUIRE(bench.AddTerrains(adds));
    const RenderTerrainTable& table = bench.scene.scene.Terrains();
    constexpr bool Dynamic[] = {false, true, false, false, true, true, false, false};
    for (uint32 row = 0; row < 8; ++row) {
        CHECK(table.ShapeChanges(row) == Dynamic[row]);
        CHECK(table.WorldOffsetActive(row) == (row >= 4));
    }

    VirtualShadowSceneState state(bench.scene.allocator);
    const PolyteRowSource source(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                                 bench.scene.polyte);
    VirtualShadowStateInputs inputs;
    inputs.scene = &bench.scene.scene;
    inputs.polyte = &source;
    inputs.terrain = true;
    inputs.materials = &bench.scene.materials.table;
    inputs.scheduler = &bench.scheduler;
    REQUIRE(state.Update(inputs) && state.Changes().Size() == 8);
    for (uint32 row = 0; row < 8; ++row) {
        CHECK(state.Changes()[row].touchesStatic == !Dynamic[row]);
    }

    VirtualShadowCasterRules rules;
    rules.terrain = true;
    REQUIRE(bench.Collect(bench.lights.lamp, {}, rules));
    for (const VirtualShadowTerrainRow& item : bench.casters->TerrainRows()) {
        uint32 row = 0;
        while (row < 8 && table.GpuRow(row) != (item.caster.row & polyte_layout::PolyteRowMask)) {
            ++row;
        }

        REQUIRE(row < 8);
        CHECK(((item.caster.row & polyte_layout::PolyteDeforms) != 0) == Dynamic[row]);
        CHECK(((item.caster.row & polyte_layout::PolyteDrawsStatic) != 0) == !Dynamic[row]);
    }
}

// 지형의 상태를 지난번과 견주는 시험이다(9.1절). 물체는 없다.
struct TerrainStateBench {
    explicit TerrainStateBench(ViewDrawsBench& owner) : bench(owner), state(owner.scene.allocator) {
    }

    bool Update(bool terrain = true) noexcept {
        PolyteRowSource source(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                               bench.scene.polyte);
        VirtualShadowStateInputs inputs;
        inputs.scene = &bench.scene.scene;
        inputs.polyte = &source;
        inputs.terrain = terrain;
        VirtualShadowStateView views[ViewCount];
        for (uint32 index = 0; index < viewCount; ++index) {
            views[index] = VirtualShadowStateView{index + 1u, &bench.screens[index], shifts[index]};
        }

        const uint64 second = 2;
        inputs.views = Span<const VirtualShadowStateView>(views, viewCount);
        inputs.idleViews = Span<const uint64>(&second, idleSecond ? 1u : 0u);
        if (viewCount != 0) {
            inputs.localTerrainLods = bench.screens[0].terrainLods.View();
        }

        inputs.materials = &bench.scene.materials.table;
        inputs.scheduler = &bench.scheduler;
        return state.Update(inputs).IsOk();
    }

    // 화면이 모든 지형을 이 LOD로 그린다.
    void SetLod(uint32 view, float value) noexcept {
        for (float& lod : bench.screens[view].terrainLods) {
            lod = value;
        }
    }

    // 이 화면의 방향광에 내는 상자의 bit다.
    uint32 ViewBit(uint32 view) const noexcept {
        return 1u << state.SlotOf(view + 1u);
    }

    // 지형 하나를 갱신하고 견준다.
    bool Change(uint32 index, const TerrainRenderDesc& desc) noexcept {
        const RenderTerrainUpdate update{Terrain(index), desc};
        SceneChangeList changes;
        changes.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
        return bench.Apply(changes) && bench.FinishUpload() && Update();
    }

    ViewDrawsBench& bench;
    VirtualShadowSceneState state;
    // 가상 그림자를 읽는 화면의 수와, 화면마다 방향광을 읽는가(worldOffsetShift)다.
    uint32 viewCount = 0;
    int32 shifts[ViewCount] = {};
    // 둘째 화면은 읽지 않지만 그 페이지를 남겨 두었다.
    bool idleSecond = false;
};

// LOD가 0.25보다 크게 달라지면 다시 그려야 하는 높이 차다. 화면에서 작아도 마찬가지다.
void MakeLodsMatter(TerrainRenderDesc& desc, Span<const float> deltas) noexcept {
    desc.mipToMipMaxDeltas = deltas;
    desc.lod0ScreenSizeSquared = 0.03f;
    desc.lod1ScreenSizeSquared = 0.02f;
}

struct LinearDeltas {
    LinearDeltas() noexcept {
        usize index = 0;
        for (int32 source = 0; source <= terrain_draw_bench::MaxLod; ++source) {
            for (int32 target = source + 1; target <= terrain_draw_bench::MaxLod; ++target) {
                values[index++] = 1000.0f * static_cast<float>(target - source);
            }
        }
    }

    float values[15];
};

// 지형을 그리는 LOD가 그려 둔 것과 많이 달라지면 그 화면의 방향광과, 첫 화면이면 지역 광원에
// 상자를 낸다. 견주는 것은 화면마다 그린 LOD의 범위다.
TEST(VirtualShadowSceneState_TerrainLods) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId limited[] = {LimitedId};
    const LinearDeltas deltas;
    // 둘째에는 높이 차의 표가 없고 셋째는 늘 흔들린다. 둘은 LOD로 상자를 내지 않는다.
    RenderTerrainAdd adds[] = {TerrainOf(0, plain), TerrainOf(1, plain), TerrainOf(2, limited)};
    MakeLodsMatter(adds[0].desc, deltas.values);
    MakeLodsMatter(adds[2].desc, deltas.values);
    REQUIRE(bench.AddTerrains(adds));
    TerrainStateBench states(bench);
    states.viewCount = 2;
    const VirtualShadowSceneState& state = states.state;
    const auto only = [&](uint32 views, bool local) noexcept {
        if (!states.Update() || state.Changes().Size() != 1) {
            return false;
        }

        const VirtualShadowChange& change = state.Changes()[0];
        return change.center == adds[0].desc.bounds.origin && change.touchesStatic &&
               !change.unbounded && change.views == views && change.localLights == local;
    };
    const auto quiet = [&]() noexcept { return states.Update() && state.Changes().IsEmpty(); };
    REQUIRE(states.Update() && state.Changes().Size() == 3);
    REQUIRE(quiet());

    // 첫 화면: 0.25 → 0.45는 그대로이고, 0.05는 0.45와 많이 다르다.
    states.SetLod(0, 0.45f);
    CHECK(quiet());
    states.SetLod(0, 0.05f);
    CHECK(only(states.ViewBit(0), true));
    CHECK(quiet());
    states.SetLod(0, 0.25f);
    CHECK(quiet());

    // 둘째 화면의 LOD는 지역 광원과 상관없다.
    states.SetLod(1, 3.25f);
    CHECK(only(states.ViewBit(1), false));
    CHECK(quiet());

    // 두 화면이 함께 바뀌어도 상자는 하나다.
    states.SetLod(0, 2.0f);
    states.SetLod(1, 1.0f);
    CHECK(only(states.ViewBit(0) | states.ViewBit(1), true));

    // 방향광을 읽지 않는 동안의 LOD는 적지 않는다. 다시 읽을 때 그려 둔 것과 견준다.
    states.shifts[1] = VirtualShadowNoDirectionalShift;
    states.SetLod(1, 4.0f);
    CHECK(quiet());
    states.shifts[1] = 0;
    CHECK(only(states.ViewBit(1), false));

    // 쉬었다 돌아온 화면도 그렇다.
    states.viewCount = 1;
    states.idleSecond = true;
    states.SetLod(1, 1.0f);
    CHECK(quiet());
    states.viewCount = 2;
    states.idleSecond = false;
    CHECK(only(states.ViewBit(1), false));

    // 페이지를 남기지 않은 화면은 처음부터 다시 그리므로 알릴 것이 없다.
    states.viewCount = 1;
    CHECK(quiet());
    states.viewCount = 2;
    states.SetLod(1, 4.0f);
    CHECK(quiet());

    // 높이가 바뀐 프레임에는 모든 곳에 상자 하나이고, 그때의 LOD부터 다시 적는다.
    states.SetLod(0, 0.0f);
    TerrainRenderDesc desc = adds[0].desc;
    ++desc.heightmapRevision;
    const RenderTerrainUpdate update{Terrain(0), desc};
    SceneChangeList changes;
    changes.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(only(NumericLimits<uint32>::Max(), true));
    CHECK(quiet());
}

// custom primitive data는 깊이가 머티리얼을 읽는 지형만 상자를 낸다. 모양이 그대로라고 정한 지형은
// 내지 않는다(Renderer 58.6절).
TEST(VirtualShadowSceneState_TerrainCustomPrimitiveData) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId masked[] = {PolyteSceneBench::MaskedId};
    RenderTerrainAdd adds[] = {TerrainOf(0, plain), TerrainOf(1, masked), TerrainOf(2, masked)};
    adds[2].desc.shadowCacheBehavior = RenderShadowCacheBehavior::Rigid;
    REQUIRE(bench.AddTerrains(adds));
    TerrainStateBench states(bench);
    const VirtualShadowSceneState& state = states.state;
    REQUIRE(states.Update() && state.Changes().Size() == 3);
    const float values[] = {0.5f};
    const RenderTerrainCustomPrimitiveDataUpdate updates[] = {
        {Terrain(0), values}, {Terrain(1), values}, {Terrain(2), values}};
    SceneChangeList changes;
    changes.terrainCustomPrimitiveDataUpdates = updates;
    REQUIRE(bench.Apply(changes) && bench.FinishUpload() && states.Update());
    REQUIRE(state.Changes().Size() == 1);
    CHECK(state.Changes()[0].center == adds[1].desc.bounds.origin);
    REQUIRE(bench.Apply(changes) && bench.FinishUpload() && states.Update());
    CHECK(state.Changes().IsEmpty());
}

// 지형은 모양이나 머티리얼이 바뀔 때만 상자를 낸다. 상자가 그대로면 하나, 옮기면 옛 것과 새 것이다.
TEST(VirtualShadowSceneState_TerrainChanges) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId twoSided[] = {PolyteSceneBench::TwoSidedId};
    RenderTerrainAdd adds[] = {TerrainOf(0, plain), TerrainOf(1, plain)};
    REQUIRE(bench.AddTerrains(adds));
    TerrainStateBench states(bench);
    const VirtualShadowSceneState& state = states.state;
    REQUIRE(states.Update() && state.Changes().Size() == 2);
    CHECK(state.Changes()[0].touchesStatic && !state.Changes()[0].unbounded);
    CHECK(state.Changes()[0].center == adds[0].desc.bounds.origin);
    REQUIRE(states.Update() && state.Changes().IsEmpty());
    REQUIRE(bench.Apply() && bench.FinishUpload() && states.Update());
    CHECK(state.Changes().IsEmpty());

    // 높이가 바뀐다.
    TerrainRenderDesc desc = adds[1].desc;
    ++desc.heightmapRevision;
    REQUIRE(states.Change(1, desc) && state.Changes().Size() == 1);
    CHECK(state.Changes()[0].center == desc.bounds.origin && state.Changes()[0].touchesStatic);

    // 머티리얼을 갈아 끼운다.
    desc.materials = twoSided;
    REQUIRE(states.Change(1, desc) && state.Changes().Size() == 1);

    // 행은 그대로이고 머티리얼의 내용만 바뀐다. 그것을 쓰는 지형만 나온다.
    REQUIRE(states.Update() && state.Changes().IsEmpty());
    REQUIRE(bench.scene.materials.table.Replace(DrawMaterialId, bench.limited.Desc()));
    bench.scene.scene.Terrains().MarkMaterialsChanged();
    REQUIRE(bench.Apply() && bench.FinishUpload() && states.Update());
    REQUIRE(!state.Changes().IsEmpty());
    for (const VirtualShadowChange& change : state.Changes()) {
        CHECK(change.center == adds[0].desc.bounds.origin);
    }

    // 옮기면 옛 자리도 다시 그린다.
    const Vec3d oldCenter = desc.bounds.origin;
    desc.bounds.origin = oldCenter + Vec3d(0.0, 0.0, 700.0);
    REQUIRE(states.Change(1, desc) && state.Changes().Size() == 2);
    CHECK(state.Changes()[0].center == oldCenter);
    CHECK(state.Changes()[1].center == desc.bounds.origin);

    // 그림자를 끄면 한 번, 지형 그림자를 모두 끄면 남은 것이 한 번 나온다.
    desc.castShadow = false;
    REQUIRE(states.Change(1, desc) && state.Changes().Size() == 1);
    REQUIRE(states.Update(false) && state.Changes().Size() == 1);
    REQUIRE(states.Update(false) && state.Changes().IsEmpty());
    REQUIRE(states.Update() && state.Changes().Size() == 1);

    // 지운 지형은 그려 둔 자리를 지운다.
    const RenderTerrainId removed[] = {Terrain(0)};
    SceneChangeList removal;
    removal.terrainRemoves = removed;
    REQUIRE(bench.Apply(removal) && bench.FinishUpload() && states.Update());
    REQUIRE(state.Changes().Size() == 1);
    CHECK(state.Changes()[0].center == adds[0].desc.bounds.origin);
}

// 그리지 못한 지형은 다음 갱신에 상자를 한 번 낸다. 늘 흔들리는 지형과 모르는 행은 적지 않는다.
TEST(VirtualShadowSceneState_UndrawnTerrain) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId limited[] = {LimitedId};
    RenderTerrainAdd adds[] = {TerrainOf(0, plain), TerrainOf(1, plain), TerrainOf(2, limited)};
    REQUIRE(bench.AddTerrains(adds));
    TerrainStateBench states(bench);
    VirtualShadowSceneState& state = states.state;
    REQUIRE(states.Update() && states.Update() && state.Changes().IsEmpty());
    for (uint32 step = 0; step < 2; ++step) {
        state.ReportUndrawnTerrain(1);
        REQUIRE(states.Update() && state.Changes().Size() == 1);
        CHECK(state.Changes()[0].center == adds[1].desc.bounds.origin);
        CHECK(state.Changes()[0].touchesStatic && state.Changes()[0].fillsHole);
    }

    REQUIRE(states.Update() && state.Changes().IsEmpty());
    state.ReportUndrawnTerrain(2);
    state.ReportUndrawnTerrain(3);
    REQUIRE(states.Update() && state.Changes().IsEmpty());

    // 모양이 바뀐 것은 빠진 것을 채우는 것이 아니다.
    TerrainRenderDesc desc = adds[1].desc;
    ++desc.heightmapRevision;
    REQUIRE(states.Change(1, desc) && !state.Changes().IsEmpty());
    for (const VirtualShadowChange& change : state.Changes()) {
        CHECK(!change.fillsHole);
    }
}

// 머티리얼이 흔드는 지형은 늘 동적 층이다. 상자가 최대 변위만큼 넓고, 상자가 그대로면 알릴 것이
// 없다.
TEST(VirtualShadowSceneState_TerrainWorldOffsets) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId limited[] = {LimitedId};
    const RenderMaterialId unbounded[] = {PolyteSceneBench::WorldOffsetId};
    RenderTerrainAdd adds[] = {TerrainOf(0, limited)};
    REQUIRE(bench.AddTerrains(adds));
    TerrainStateBench states(bench);
    const VirtualShadowSceneState& state = states.state;
    REQUIRE(states.Update() && state.Changes().Size() == 1);
    CHECK(!state.Changes()[0].touchesStatic && !state.Changes()[0].unbounded);
    TerrainRenderDesc desc = adds[0].desc;
    CHECK(state.Changes()[0].extent.x >= desc.bounds.boxExtent.x + LimitedOffset);
    ++desc.heightmapRevision;
    REQUIRE(states.Change(0, desc) && state.Changes().IsEmpty());
    desc.materials = unbounded;
    REQUIRE(states.Change(0, desc) && state.Changes().Size() == 2);
    CHECK(state.Changes()[1].unbounded && !state.Changes()[1].touchesStatic);
}

// 지형의 그리기는 화면마다 atlas와 같다. 같은 화면을 쓰는 광원은 그리기를 나눠 쓴다.
TEST(VirtualShadowMeshDraws_TerrainFollowsTheView) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId masked[] = {PolyteSceneBench::MaskedId};
    const RenderMaterialId twoSided[] = {PolyteSceneBench::TwoSidedId};
    const RenderMaterialId unbounded[] = {PolyteSceneBench::WorldOffsetId};
    const RenderMaterialId translucent[] = {PolyteSceneBench::TranslucentId};
    RenderTerrainAdd adds[] = {TerrainOf(0, plain),       TerrainOf(1, masked),
                               TerrainOf(2, twoSided),    TerrainOf(3, unbounded),
                               TerrainOf(4, translucent), TerrainOf(5, plain),
                               TerrainOf(6, plain)};
    adds[5].desc.castShadow = false;
    adds[6].desc.castShadowTwoSided = true;
    REQUIRE(bench.AddTerrains(adds));
    const Span<const uint32> none;
    VirtualShadowMeshDraws& draws = bench.draws;
    draws.Begin(Vec3d());
    REQUIRE(bench.Add(bench.lights.lamp, 0, none) && bench.Add(bench.lights.sun, 1, none));
    REQUIRE(draws.Finish(bench.scene.scene, bench.Sources()));
    CHECK(bench.MatchesTerrain(0, 0) && bench.MatchesTerrain(1, 1));
    CHECK(draws.Draws().Size() == 10 && draws.Rows().IsEmpty());
    // 반투명은 이 그림자를 드리우지 않는다. 행은 남고 그리기가 없다.
    const VirtualShadowViewRow* const empty = bench.FindRow(0, true, 4);
    REQUIRE(empty != nullptr);
    CHECK(empty->draws.count == 0);

    draws.Begin(Vec3d());
    REQUIRE(bench.Add(bench.lights.lamp, 1, none) && bench.Add(bench.lights.sun, 1, none));
    REQUIRE(draws.Finish(bench.scene.scene, bench.Sources()));
    CHECK(bench.MatchesTerrain(0, 1) && bench.MatchesTerrain(1, 1));
    CHECK(draws.Draws().Size() == 5 && draws.ViewRows().Size() == 6);
}

// 입자의 그리기는 그 화면에서 고른 입자다. 메시의 그리기가 앞이고 서로 섞이지 않는다.
TEST(VirtualShadowMeshDraws_ParticlesFollowTheView) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.Add(0, DrawMaterialId, renderer_test::PlainInstanceFlags, 1));
    REQUIRE(bench.AddParticles(1, DrawMaterialId));
    REQUIRE(bench.AddParticles(2, PolyteSceneBench::MaskedId));
    REQUIRE(bench.AddParticles(3, DrawMaterialId, false));
    REQUIRE(bench.Apply() && bench.FinishUpload());
    const uint32 rows[] = {0, 1, 2, 3};
    VirtualShadowMeshDraws& draws = bench.draws;
    draws.Begin(Vec3d());
    REQUIRE(bench.Add(bench.lights.lamp, 0, rows) && bench.Add(bench.lights.sun, 1, rows));
    REQUIRE(draws.Finish(bench.scene.scene, bench.Sources()));
    REQUIRE(draws.Rows().Size() == 1 && draws.Draws().Size() == 5);
    CHECK(draws.Rows()[0].row == 0 && draws.Draws()[0].particleDraw == NoParticleDraw);
    const uint32 kept[ViewCount] = {3, 2};
    for (uint32 view = 0; view < ViewCount; ++view) {
        // 광원 0은 화면 0, 광원 1은 화면 1을 쓴다.
        CHECK(bench.FindCandidate(view, bench.scene.gpu.GpuRowOf(0)) != nullptr);
        CHECK(bench.FindCandidate(view, bench.scene.gpu.GpuRowOf(3)) == nullptr);
        for (uint32 row = 1; row < 3; ++row) {
            const VirtualShadowViewRow* const entry = bench.FindRow(view, false, row);
            const VirtualShadowMeshCandidate* const candidate =
                bench.FindCandidate(view, bench.scene.gpu.GpuRowOf(row));
            REQUIRE(entry != nullptr && candidate != nullptr);
            REQUIRE(entry->draws.count == 1 && candidate->firstDraw == entry->draws.first);
            CHECK((candidate->row & polyte_layout::PolyteDrawsStatic) == 0);
            const InstanceBatch& batch = draws.Draws()[draws.DrawLists()[entry->draws.first]];
            CHECK(batch.count == kept[view] && VirtualShadowItemInstances(batch) == kept[view]);

            // atlas가 같은 화면으로 만든 묶음과 같다.
            bench.particles.BeginView(ShadowParticleSortView(bench.screens[view].view));
            Array<uint32> indices(bench.scene.allocator);
            Array<InstanceBatch> expected(bench.scene.allocator);
            REQUIRE(AppendInstanceBatches(bench.scene.scene, bench.scene.gpu,
                                          Span<const uint32>(&row, 1), batch.pass, 1024,
                                          bench.scene.allocator, indices, expected, false, nullptr,
                                          0, nullptr, 0, &bench.particles));
            REQUIRE(expected.Size() == 1);
            CHECK(expected[0].count == batch.count && expected[0].cull == batch.cull);
            CHECK(expected[0].particleDraw == batch.particleDraw &&
                  expected[0].material == batch.material);
        }
    }

    // 같은 화면이면 그리기를 나눠 쓴다.
    draws.Begin(Vec3d());
    REQUIRE(bench.Add(bench.lights.lamp, 1, rows) && bench.Add(bench.lights.sun, 1, rows));
    REQUIRE(draws.Finish(bench.scene.scene, bench.Sources()));
    CHECK(draws.Draws().Size() == 3 && CandidatesOf(draws, bench.scene.allocator).Size() == 6);
}

// 화면이나 표를 주지 않으면 지형과 입자를 그리지 않는다. 메시는 그대로다.
TEST(VirtualShadowMeshDraws_MissingSourcesDrawNothing) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.Add(0, DrawMaterialId, renderer_test::PlainInstanceFlags, 1));
    REQUIRE(bench.AddParticles(1, DrawMaterialId));
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}};
    REQUIRE(bench.AddTerrains(adds));
    const uint32 rows[] = {0, 1};
    const auto candidates = [&bench, &rows](const VirtualShadowViewSources& sources) noexcept {
        bench.draws.Begin(Vec3d());
        const bool built = bench.Add(bench.lights.lamp, 0, rows) &&
                           bench.draws.Finish(bench.scene.scene, sources).IsOk();
        return built ? CandidatesOf(bench.draws, bench.scene.allocator).Size() : usize{100};
    };
    CHECK(candidates(bench.Sources()) == 3);
    CHECK(candidates({}) == 1);
    VirtualShadowViewSources sources = bench.Sources();
    sources.materials = nullptr;
    CHECK(candidates(sources) == 2);
    sources = bench.Sources();
    sources.particles = nullptr;
    CHECK(candidates(sources) == 2);
}

// 할당이 실패하면 결과가 비고, 다시 만들면 온전하다.
TEST(VirtualShadowMeshDraws_ViewRowsSurviveFailedAllocations) {
    ViewDrawsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.Add(0, DrawMaterialId, renderer_test::PlainInstanceFlags, 1));
    REQUIRE(bench.AddParticles(1, PolyteSceneBench::MaskedId));
    const RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
    REQUIRE(bench.AddTerrains(adds));
    const uint32 rows[] = {0, 1};
    VirtualShadowCasterRules rules;
    rules.terrain = true;
    REQUIRE(bench.Collect(bench.lights.lamp, rows, rules));
    NFailAllocator allocator(bench.scene.allocator);
    const Array<RenderViewResult> none(bench.scene.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
        VirtualShadowMeshDraws draws(allocator);
        bool finishing = false;
        const auto run = [&]() noexcept -> Result<void> {
            finishing = false;
            draws.Begin(Vec3d());
            for (uint32 view = 0; view < ViewCount; ++view) {
                if (auto added = draws.AddLight(bench.lights.maps, bench.lights.lamp, view,
                                                none.View(), *bench.casters);
                    !added) {
                    return added;
                }
            }

            finishing = true;
            return draws.Finish(bench.scene.scene, bench.Sources());
        };
        allocator.FailOnAttempt(attempt);
        const Result<void> status = run();
        allocator.DisableFailure();
        finished = status.IsOk();
        failures += finished ? 0 : 1;
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        CHECK(finished || !finishing || (!draws.HasWork() && draws.ViewRows().IsEmpty()));
        REQUIRE(run());
        CHECK(CandidatesOf(draws, bench.scene.allocator).Size() == 8);
        CHECK(draws.ViewRows().Size() == 6);
    }

    CHECK(finished && failures >= 8);
}

} // namespace virtual_shadow_view_draws_tests_file
