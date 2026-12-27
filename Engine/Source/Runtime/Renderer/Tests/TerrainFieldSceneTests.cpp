#include "TerrainFieldTestDesc.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainFieldScene.h>
#include <TestSupport/Test.h>

// 전역 거리장에 넣는 지형 목록의 시험이다(Docs/Design/Renderer 37.5s절 7): 넣는 조건, 텍스처를
// 기다리는 동안의 유지, 바뀐 상자, 순서, 두께·끄기.
using namespace rocks;

namespace terrain_field_scene_tests_file {

using render::RenderTerrainAdd;
using render::RenderTerrainTable;
using render::RenderTerrainUpdate;
using render::RenderTextureRef;
using render::SceneChangeList;
using render::TerrainFieldEntry;
using render::TerrainFieldInput;
using render::TerrainFieldScene;
using render::TerrainRenderDesc;
using terrain_field_test::DescAt;
using terrain_field_test::TerrainId;

namespace {

constexpr render::RenderSceneId Scene{14, 1, 0};

// 지형 표와 텍스처 핸들 표를 함께 갖는다.
struct FieldBench {
    explicit FieldBench(uint32 capacity = 16) noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene), table(allocator),
          gpu(allocator, render::GpuSceneDesc{capacity, 2}), handles(allocator), field(allocator) {
        ready = materials.ready;
    }

    ~FieldBench() {
        table.Clear(materials);
    }

    // 아직 준비되지 않은 텍스처다.
    RenderTextureRef Texture() noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        return handle ? RenderTextureRef{handle.Value().slot} : RenderTextureRef{};
    }

    bool MakeReady(RenderTextureRef texture) noexcept {
        ++deviceTextures;
        return handles
            .BindTexture(render::RenderHandle{texture.slot},
                         graphics::TextureHandle{SlotHandle{deviceTextures, 1}})
            .IsOk();
    }

    RenderTextureRef ReadyTexture() noexcept {
        const RenderTextureRef texture = Texture();
        return MakeReady(texture) ? texture : RenderTextureRef{};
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

    bool Add(uint32 row, const TerrainRenderDesc& desc) noexcept {
        const RenderTerrainAdd adds[] = {{TerrainId(row), desc}};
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

    bool Remove(uint32 row) noexcept {
        const render::RenderTerrainId removes[] = {TerrainId(row)};
        SceneChangeList changes;
        changes.terrainRemoves = removes;
        return Apply(changes);
    }

    // 한 프레임이다: 목록을 고치고 텍스처의 준비를 적는다. 준비는 다음 프레임에 든다.
    bool Frame(const TerrainFieldInput& input = {}) noexcept {
        const bool updated = field.Update(table, input).IsOk();
        field.UpdateReadiness(handles);
        return updated;
    }

    bool IsQuiet() const noexcept {
        return field.ModifiedBounds().IsEmpty() && !field.EverythingChanged();
    }

    SystemAllocator allocator;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    RenderTerrainTable table;
    render::GpuScene gpu;
    render::RenderHandleTable handles;
    TerrainFieldScene field;
    uint64 frame = 0;
    uint32 deviceTextures = 0;
    bool ready = false;
};

bool IsBoxOf(const Box<double>& box, const TerrainRenderDesc& desc) noexcept {
    return box.min == desc.bounds.origin - desc.bounds.boxExtent &&
           box.max == desc.bounds.origin + desc.bounds.boxExtent;
}

} // namespace

TEST(TerrainFieldScene_AddsMovesAndRemoves) {
    FieldBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = DescAt(0, bench.ReadyTexture());
    REQUIRE(RenderTerrainTable::ValidateDesc(desc) == nullptr);
    REQUIRE(bench.Add(0, desc));
    // 첫 프레임은 준비를 모른다. 다음 프레임에 들고 그 자리를 낸다.
    REQUIRE(bench.Frame());
    CHECK(bench.field.Entries().IsEmpty() && bench.field.WaitingCount() == 1 && bench.IsQuiet());
    REQUIRE(bench.Frame());
    REQUIRE(bench.field.Entries().Size() == 1);
    CHECK(bench.field.WaitingCount() == 0);
    REQUIRE(bench.field.ModifiedBounds().Size() == 1);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], desc));
    const TerrainFieldEntry& entry = bench.field.Entries()[0];
    CHECK(entry.row == 0 && entry.gpuRow == bench.table.GpuRow(0));
    CHECK(entry.heightmap == desc.heightmap && entry.holes.IsNull());
    CHECK(entry.subsectionQuads == desc.subsectionSizeQuads && entry.subsections == 2);
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet() && bench.field.Entries().Size() == 1);

    // 거리와 상관없는 값의 교체는 다시 만들지 않는다.
    TerrainRenderDesc shadowless = desc;
    shadowless.castShadow = false;
    shadowless.renderCustomDepth = true;
    REQUIRE(bench.Replace(0, shadowless));
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet() && bench.field.Entries().Size() == 1);

    // 옮기면 앞 자리와 새 자리, 지우면 마지막 자리다.
    const TerrainRenderDesc moved = DescAt(3, desc.heightmap);
    REQUIRE(bench.Replace(0, moved));
    REQUIRE(bench.Frame());
    REQUIRE(bench.field.ModifiedBounds().Size() == 2);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], desc));
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[1], moved));
    REQUIRE(bench.Remove(0));
    REQUIRE(bench.Frame());
    REQUIRE(bench.field.ModifiedBounds().Size() == 1);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], moved));
    CHECK(bench.field.Entries().IsEmpty() && bench.field.WaitingCount() == 0);
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet());
}

// 높이의 번호, 구멍, 텍스처 mip이 바뀌면 같은 자리를 다시 만든다.
TEST(TerrainFieldScene_ContentChangesRebuildTheBox) {
    FieldBench bench;
    REQUIRE(bench.ready);
    const TerrainRenderDesc desc = DescAt(0, bench.ReadyTexture());
    const RenderTextureRef holes = bench.ReadyTexture();
    REQUIRE(bench.Add(0, desc));
    REQUIRE(bench.Frame() && bench.Frame());
    const auto rebuilds = [&](const TerrainRenderDesc& changed) noexcept {
        if (!bench.Replace(0, changed) || !bench.Frame()) {
            return false;
        }

        return bench.field.Entries().Size() == 1 && bench.field.ModifiedBounds().Size() == 2 &&
               IsBoxOf(bench.field.ModifiedBounds()[0], desc) &&
               IsBoxOf(bench.field.ModifiedBounds()[1], desc);
    };
    TerrainRenderDesc changed = desc;
    ++changed.heightmapRevision;
    CHECK(rebuilds(changed));
    changed.lodBias = 1;
    CHECK(rebuilds(changed));

    // 새 구멍 텍스처는 준비를 한 프레임 기다린다. 그동안 앞의 것이 남는다.
    changed.holeWeightmap = holes;
    changed.holeChannel = 2;
    REQUIRE(bench.Replace(0, changed));
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet() && bench.field.WaitingCount() == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.field.ModifiedBounds().Size() == 2 && bench.field.WaitingCount() == 0);
    REQUIRE(bench.field.Entries().Size() == 1);
    CHECK(bench.field.Entries()[0].holes == holes && bench.field.Entries()[0].holeChannel == 2);
    changed.holeChannel = 3;
    CHECK(rebuilds(changed));

    // 구멍이 없으면 구멍의 값은 뜻이 없다.
    changed.holeWeightmap = RenderTextureRef{};
    REQUIRE(bench.Replace(0, changed));
    REQUIRE(bench.Frame() && bench.Frame());
    changed.holeChannel = 0;
    changed.weightmapSubsectionOffset = Vec2(0.5f, 0.5f);
    REQUIRE(bench.Replace(0, changed));
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet());
}

// 보이지 않거나 뺀 지형, GPU 행이 없는 지형은 넣지 않는다.
TEST(TerrainFieldScene_LeavesOutWhatHasNoSurface) {
    FieldBench bench;
    REQUIRE(bench.ready);
    const TerrainRenderDesc desc = DescAt(0, bench.ReadyTexture());
    REQUIRE(bench.Add(0, desc));
    REQUIRE(bench.Frame() && bench.Frame());
    REQUIRE(bench.field.Entries().Size() == 1);
    TerrainRenderDesc hidden = desc;
    hidden.visibleInMainPass = false;
    TerrainRenderDesc unaffecting = desc;
    unaffecting.affectDistanceFieldLighting = false;
    TerrainRenderDesc flat = desc;
    flat.localToWorld.m[10] = 0.0;
    const TerrainRenderDesc left[] = {hidden, unaffecting, flat};
    for (const TerrainRenderDesc& changed : left) {
        REQUIRE(bench.Replace(0, changed));
        REQUIRE(bench.Frame());
        CHECK(bench.field.Entries().IsEmpty() && bench.field.WaitingCount() == 0);
        CHECK(bench.field.ModifiedBounds().Size() == 1);
        // 준비를 다시 세므로 두 프레임 안에 돌아온다.
        REQUIRE(bench.Replace(0, desc));
        REQUIRE(bench.Frame());
        const usize first = bench.field.ModifiedBounds().Size();
        REQUIRE(bench.Frame());
        CHECK(bench.field.Entries().Size() == 1);
        CHECK(first + bench.field.ModifiedBounds().Size() == 1);
    }

    // 끄면 모두 빠지고 켜면 돌아온다.
    TerrainFieldInput off;
    off.enabled = false;
    REQUIRE(bench.Frame(off));
    CHECK(bench.field.Entries().IsEmpty() && bench.field.ModifiedBounds().Size() == 1);
    REQUIRE(bench.Frame(off));
    CHECK(bench.IsQuiet());
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bench.field.Entries().Size() == 1);

    // 두께가 바뀌면 모두 다시 만든다.
    REQUIRE(bench.Frame());
    TerrainFieldInput thick;
    thick.thickness = 8.0f;
    REQUIRE(bench.Frame(thick));
    CHECK(bench.field.ModifiedBounds().Size() == 2 && bench.field.Entries().Size() == 1);
    REQUIRE(bench.Frame(thick));
    CHECK(bench.IsQuiet());
}

// 새 heightmap을 기다리는 동안의 이동은 준비된 뒤에 한 번에 낸다.
TEST(TerrainFieldScene_WaitsForTextures) {
    FieldBench bench;
    REQUIRE(bench.ready);
    const TerrainRenderDesc desc = DescAt(0, bench.ReadyTexture());
    const RenderTextureRef late = bench.Texture();
    REQUIRE(bench.Add(0, desc));
    REQUIRE(bench.Frame() && bench.Frame());
    for (int32 gridX = 1; gridX <= 3; ++gridX) {
        REQUIRE(bench.Replace(0, DescAt(gridX, late)));
        REQUIRE(bench.Frame());
        CHECK(bench.IsQuiet() && bench.field.WaitingCount() == 1);
        CHECK(bench.field.Entries().IsEmpty());
    }

    REQUIRE(bench.MakeReady(late));
    bench.field.UpdateReadiness(bench.handles);
    REQUIRE(bench.Frame());
    REQUIRE(bench.field.ModifiedBounds().Size() == 2);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], desc));
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[1], DescAt(3, late)));
    CHECK(bench.field.Entries().Size() == 1 && bench.field.WaitingCount() == 0);

    // 기다리다 지우면 이미 합친 자리만 낸다.
    REQUIRE(bench.Replace(0, DescAt(5, bench.Texture())));
    REQUIRE(bench.Frame());
    CHECK(bench.IsQuiet());
    REQUIRE(bench.Remove(0));
    REQUIRE(bench.Frame());
    REQUIRE(bench.field.ModifiedBounds().Size() == 1);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], DescAt(3, late)));
}

// 같은 텍스처를 쓰는 지형이 이어지고, 그 안에서는 행의 순서다.
TEST(TerrainFieldScene_GroupsEntriesByTexture) {
    FieldBench bench;
    REQUIRE(bench.ready);
    const RenderTextureRef first = bench.ReadyTexture();
    const RenderTextureRef second = bench.ReadyTexture();
    const RenderTextureRef holes = bench.ReadyTexture();
    REQUIRE(bench.Add(0, DescAt(0, second)));
    REQUIRE(bench.Add(1, DescAt(1, first)));
    TerrainRenderDesc holed = DescAt(2, first);
    holed.holeWeightmap = holes;
    REQUIRE(bench.Add(2, holed));
    REQUIRE(bench.Add(3, DescAt(3, second)));
    REQUIRE(bench.Add(4, DescAt(4, first)));
    REQUIRE(bench.Frame() && bench.Frame());
    const Span<const TerrainFieldEntry> entries = bench.field.Entries();
    REQUIRE(entries.Size() == 5);
    CHECK(bench.field.ModifiedBounds().Size() == 5);
    uint32 changes = 0;
    for (usize index = 1; index < entries.Size(); ++index) {
        const TerrainFieldEntry& before = entries[index - 1];
        const TerrainFieldEntry& after = entries[index];
        const bool same = before.heightmap == after.heightmap && before.holes == after.holes;
        changes += same ? 0u : 1u;
        CHECK(!same || before.row < after.row);
    }

    // 묶음은 (first, 구멍 없음), (first, holes), (second, 구멍 없음)의 셋이다.
    CHECK(changes == 2);
}

// 행을 다시 쓰면 앞 지형의 자리와 새 지형의 자리를 모두 낸다.
TEST(TerrainFieldScene_ReusedRows) {
    FieldBench bench;
    REQUIRE(bench.ready);
    const RenderTextureRef texture = bench.ReadyTexture();
    REQUIRE(bench.Add(0, DescAt(0, texture)));
    REQUIRE(bench.Frame() && bench.Frame());
    const render::RenderTerrainId removes[] = {TerrainId(0)};
    const RenderTerrainAdd adds[] = {
        {render::RenderTerrainId{SlotHandle{0, 2}}, DescAt(6, texture)}};
    SceneChangeList changes;
    changes.terrainRemoves = removes;
    changes.terrainAdds = adds;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.Frame() && bench.field.ModifiedBounds().Size() == 2);
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[0], DescAt(0, texture)));
    CHECK(IsBoxOf(bench.field.ModifiedBounds()[1], DescAt(6, texture)));
    CHECK(bench.field.Entries().Size() == 1);
}

} // namespace terrain_field_scene_tests_file
