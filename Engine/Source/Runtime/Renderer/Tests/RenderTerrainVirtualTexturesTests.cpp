#include "TerrainDrawBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <Renderer/RenderTerrainVirtualTextures.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/TerrainVirtualTexture.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 런타임 가상 텍스처에 그리는 지형의 시험이다(Docs/Design/VirtualTexture 6.4절, 8.2절과 8.3절).
using namespace rocks;
using namespace rocks::render;

namespace render_terrain_virtual_textures_tests_file {

using namespace terrain_draw_bench;

constexpr RenderVirtualTextureId GroundTexture{AssetId{Guid{0x5456, 1}}};
constexpr RenderVirtualTextureId WetTexture{AssetId{Guid{0x5456, 2}}};
constexpr double Quads = SubsectionQuads * Subsections;
constexpr uint32 DrawnFlags = RenderInstanceVisible | RenderInstanceCastShadow;

// x에 놓이고 GroundTexture에 그리는 component다. 한 칸은 1 cm다.
TerrainRenderDesc PaintedAt(double x) noexcept {
    TerrainRenderDesc desc = TerrainAt(x);
    desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&GroundTexture, 1);
    desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Always;
    return desc;
}

RenderTerrainVirtualTextureEdit EditOf(IntVec2 min, IntVec2 max, bool movesSurface) noexcept {
    RenderTerrainVirtualTextureEdit edit;
    edit.min = min;
    edit.max = max;
    edit.movesSurface = movesSurface;
    return edit;
}

void SetHeight(TerrainRenderDesc& desc, double extent) noexcept {
    desc.localBounds.extent.z = extent;
    desc.bounds.boxExtent.z = extent;
}

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) < 1e-3;
}

bool HasX(const VirtualTextureDamage::Area& area, double low, double high) noexcept {
    return IsNear(area.box.min.x, low) && IsNear(area.box.max.x, high);
}

bool HasY(const VirtualTextureDamage::Area& area, double low, double high) noexcept {
    return IsNear(area.box.min.y, low) && IsNear(area.box.max.y, high);
}

bool HasZ(const VirtualTextureDamage::Area& area, double low, double high) noexcept {
    return IsNear(area.box.min.z, low) && IsNear(area.box.max.z, high);
}

// 렌더러처럼 적용 → 머티리얼 변화 → 볼륨 고르기 → 주 pass 판정 → 범위 모으기 순으로 돈다.
//
// 사용 예:
//   VirtualTextureBench bench;
//   REQUIRE(bench.ready && bench.Add(0, PaintedAt(0.0)));
//   CHECK(bench.Areas().Size() == 1);
struct VirtualTextureBench {
    VirtualTextureBench() noexcept
        : scheduler(allocator), meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, GpuSceneDesc{16, FrameSlots}) {
        ready = materials.ready;
    }

    ~VirtualTextureBench() {
        scene.Clear(meshes, materials);
    }

    bool Step(const SceneChangeList& changes = {}) noexcept {
        scene.TerrainVirtualTextures().Damage().Clear();
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame)) {
            return false;
        }

        scene.ApplyTerrains(changes, materials, gpu);
        scene.ApplyMaterialChanges(materials.table, true);
        materials.table.ClearChanged();
        scene.VirtualTextureVolumes().Apply(changes);
        scene.VirtualTextureVolumes().Choose(true);
        mainPassChanged = scene.UpdateVirtualTexturePrimitives(enabled, shown);
        scene.CollectVirtualTextureDamage(materials.table);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Add(uint32 index, const TerrainRenderDesc& desc, uint32 generation = 1) noexcept {
        const RenderTerrainAdd add{Terrain(index, generation), desc};
        SceneChangeList changes;
        changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
        return Step(changes) && scene.Terrains().Find(add.id) != nullptr;
    }

    bool Change(uint32 index, const TerrainRenderDesc& desc,
                bool onlyVirtualTextureEdit = false) noexcept {
        const RenderTerrainUpdate update{Terrain(index), desc, onlyVirtualTextureEdit};
        SceneChangeList changes;
        changes.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
        return Step(changes);
    }

    bool Remove(uint32 index) noexcept {
        const RenderTerrainId id = Terrain(index);
        SceneChangeList changes;
        changes.terrainRemoves = Span<const RenderTerrainId>(&id, 1);
        return Step(changes);
    }

    bool Select(uint32 index, uint32 editorFlags) noexcept {
        const RenderTerrainEditorFlagsUpdate update{Terrain(index), editorFlags};
        SceneChangeList changes;
        changes.terrainEditorFlagUpdates = Span<const RenderTerrainEditorFlagsUpdate>(&update, 1);
        return Step(changes);
    }

    // 지형 둘레를 덮는 볼륨이다.
    bool AddVolume(uint32 index, RenderVirtualTextureId texture, bool hidePrimitives,
                   const Quatd& rotation = Quatd::Identity()) noexcept {
        RenderVirtualTextureVolumeAdd add;
        add.id = RenderVirtualTextureVolumeId{SlotHandle{index, 1}};
        add.desc.texture = texture;
        add.desc.localToWorld.translation = Vec3d(-1000.0, -1000.0, -500.0);
        add.desc.localToWorld.rotation = rotation;
        add.desc.localToWorld.scale = Vec3d(4000.0, 4000.0, 1000.0);
        add.desc.order = index + uint64{1};
        add.desc.hidePrimitives = hidePrimitives;
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        return Step(changes);
    }

    Span<const VirtualTextureDamage::Area>
    Areas(bool high = false, RenderVirtualTextureId texture = GroundTexture) noexcept {
        for (const VirtualTextureDamage::Texture& item :
             scene.TerrainVirtualTextures().Damage().Textures()) {
            if (item.texture == texture) {
                return item.Areas(high);
            }
        }

        return {};
    }

    // 다시 그릴 것이 X가 [low, high]인 상자 하나인가다.
    bool IsOne(double low, double high) noexcept {
        const Span<const VirtualTextureDamage::Area> areas = Areas();
        return areas.Size() == 1 && HasX(areas[0], low, high);
    }

    bool IsClean() noexcept {
        return scene.TerrainVirtualTextures().Damage().IsEmpty();
    }

    // 테이블이 실제로 그리는 값이다.
    uint32 DrawnFlagsOf(uint32 row) noexcept {
        const TerrainRenderDesc& desc = scene.Terrains().Desc(row);
        return (desc.visibleInMainPass ? RenderInstanceVisible : 0u) |
               (desc.castShadow ? RenderInstanceCastShadow : 0u);
    }

    bool Sees(uint32 row, bool shows) noexcept {
        RenderView view = FrontView();
        view.showVirtualTexturePrimitives = shows;
        Array<uint32> visible(allocator);
        return ComputeVisibleTerrain(scene.Terrains(), scene.TerrainVirtualTextures().Rows(), view,
                                     scheduler, allocator, visible)
                   .IsOk() &&
               visible.Contains(row);
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    GpuScene gpu;
    uint64 frame = 0;
    bool enabled = true;
    bool shown = false;
    bool mainPassChanged = false;
    bool ready = false;
};

// LOD의 수는 가장 거친 것부터 센다. 강제 LOD와 픽셀에서 읽는 높이는 하나만 쓴다.
TEST(TerrainVirtualTexture_LodRange) {
    TerrainRenderDesc desc = PaintedAt(0.0);
    const auto isRange = [&desc](bool perPixel, uint32 first, uint32 last) noexcept {
        const TerrainVirtualTextureLods lods = TerrainVirtualTextureLodsOf(desc, perPixel);
        return lods.first == first && lods.last == last;
    };
    CHECK(isRange(false, 0, 5) && isRange(true, 5, 5));
    desc.virtualTextureNumLods = 2;
    CHECK(isRange(false, 3, 5) && TerrainVirtualTextureMaterialLod(desc) == 0);
    desc.virtualTextureNumLods = 0;
    CHECK(isRange(false, 5, 5));
    desc.virtualTextureNumLods = 7;
    desc.lastLodIndex = 2;
    desc.forcedLod = 2;
    CHECK(isRange(false, 2, 2) && TerrainVirtualTextureMaterialLod(desc) == 2);
}

// 위쪽이 나란하면 뒤집힌 볼륨과 늘린 지형도 픽셀에서 읽는다. 기울면 읽지 않는다.
TEST(TerrainVirtualTexture_HeightPerPixelNeedsAParallelVolume) {
    TerrainRenderDesc desc = PaintedAt(0.0);
    CHECK(!CanReadTerrainHeightPerPixel(desc, Vec3d::UnitZ()));
    desc.virtualTextureHeight = RenderTerrainVirtualTextureHeight::PixelBilinear;
    CHECK(CanReadTerrainHeightPerPixel(desc, Vec3d::UnitZ()));
    CHECK(CanReadTerrainHeightPerPixel(desc, Vec3d::UnitZ() * -1.0));
    CHECK(!CanReadTerrainHeightPerPixel(desc, Vec3d::UnitX()));
    const Vec3d tilted = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.001).RotateVector(Vec3d::Up());
    CHECK(!CanReadTerrainHeightPerPixel(desc, tilted));

    // 늘린 지형을 Z로 돌려도 위쪽은 그대로고 지름은 칸의 대각선으로 잰다.
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.7);
    desc.localToWorld = Mat4d::Scale(Vec3d(3.0, 4.0, 20.0)) * MakeRotation(turn);
    CHECK(CanReadTerrainHeightPerPixel(desc, Vec3d::UnitZ()));
    CHECK(IsNear(TerrainVirtualTextureDiameter(desc), Quads * 5.0));
    // 기울어진 지형은 같은 각도로 기울어진 볼륨에서만 읽는다.
    desc.localToWorld = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.001));
    CHECK(CanReadTerrainHeightPerPixel(desc, tilted));
    CHECK(!CanReadTerrainHeightPerPixel(desc, Vec3d::UnitZ()));
}

// 표면이 움직이면 가장 고운 LOD의 격자 두 칸까지, 아니면 필터의 한 칸까지 바뀐다. 거친 LOD를 더
// 쓰면 페이지마다 더 넓힌다.
TEST(TerrainVirtualTexture_EditReachFollowsTheLods) {
    TerrainRenderDesc desc = PaintedAt(1000.0);
    const auto areaOf = [&desc](bool movesSurface, bool perPixel) noexcept {
        return TerrainVirtualTextureEditAreaOf(
            desc, EditOf(IntVec2(60, 50), IntVec2(62, 54), movesSurface), perPixel, -7.0, 9.0);
    };
    const auto matches = [](const TerrainVirtualTextureEditArea& area, double reach,
                            double pageMargin) noexcept {
        const double lowY = math::Max(50.0 - reach, 0.0);
        const double highY = math::Min(54.0 + reach, Quads);
        return IsNear(area.box.min.x, 1000.0 + math::Max(60.0 - reach, 0.0)) &&
               IsNear(area.box.max.x, 1000.0 + math::Min(62.0 + reach, Quads)) &&
               IsNear(area.box.min.y, lowY) && IsNear(area.box.max.y, highY) &&
               IsNear(area.box.min.z, -7.0) && IsNear(area.box.max.z, 9.0) &&
               math::Abs(area.pageMargin - pageMargin) < 1e-6;
    };
    CHECK(matches(areaOf(true, false), 1.0, 4.0 / Quads));
    CHECK(matches(areaOf(true, true), 1.0, 0.0));
    CHECK(matches(areaOf(false, false), 1.0, 0.0));
    desc.virtualTexture.lodBias = 2;
    CHECK(matches(areaOf(true, false), 1.0, 16.0 / Quads));
    desc.virtualTextureNumLods = 3;
    CHECK(matches(areaOf(true, false), 16.0, 16.0 / Quads));
    // LOD 하나만 쓰면 더 넓힐 것이 없다. component 밖으로 나가지 않는다.
    desc.virtualTextureNumLods = 0;
    CHECK(matches(areaOf(true, false), 128.0, 0.0));

    // 돌리고 늘린 지형의 상자는 돌린 네 모서리를 감싼다.
    desc.localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)) *
                        MakeRotation(Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>));
    const Box<double> turned = areaOf(false, false).box;
    CHECK(IsNear(turned.min.x, -110.0) && IsNear(turned.max.x, -98.0));
    CHECK(IsNear(turned.min.y, 118.0) && IsNear(turned.max.y, 126.0));
    CHECK(IsNear(turned.min.z, -14.0) && IsNear(turned.max.z, 18.0));
}

// 더하고 옮기고 빼면 그 자리를 다시 그린다. 그림과 상관없는 값 교체는 아무것도 다시 그리지 않는다.
TEST(RenderTerrainVirtualTextures_FollowsAddMoveAndRemove) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(1, TerrainAt(600.0)));
    CHECK(bench.IsClean() && bench.scene.TerrainVirtualTextures().Rows().Rows().IsEmpty());
    REQUIRE(bench.Add(0, PaintedAt(0.0)));
    CHECK(bench.IsOne(0.0, 126.0));
    // 메시의 범위와 섞이지 않는다.
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    REQUIRE(bench.Step());
    CHECK(bench.IsClean());

    TerrainRenderDesc same = PaintedAt(0.0);
    same.castContactShadow = !same.castContactShadow;
    REQUIRE(bench.Change(0, same));
    CHECK(bench.IsClean());

    REQUIRE(bench.Change(0, PaintedAt(200.0)));
    REQUIRE(bench.Areas().Size() == 2);
    CHECK(HasX(bench.Areas()[0], 0.0, 126.0) && HasX(bench.Areas()[1], 200.0, 326.0));
    CHECK(bench.Areas()[0].pageMargin == 0.0f && bench.Areas()[1].pageMargin == 0.0f);

    REQUIRE(bench.Remove(0));
    CHECK(bench.IsOne(200.0, 326.0));
    CHECK(bench.scene.TerrainVirtualTextures().Rows().Find(0) == nullptr);

    // 같은 적용에서 빼고 같은 값으로 다시 더해도 높이의 내용이 같은지 알 수 없다.
    REQUIRE(bench.Add(0, PaintedAt(0.0), 2));
    const RenderTerrainId old = Terrain(0, 2);
    const RenderTerrainAdd again{Terrain(0, 3), PaintedAt(0.0)};
    SceneChangeList changes;
    changes.terrainRemoves = Span<const RenderTerrainId>(&old, 1);
    changes.terrainAdds = Span<const RenderTerrainAdd>(&again, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.IsOne(0.0, 126.0));
}

// 붓이 고친 값 교체는 고친 자리만 다시 그린다. 높이는 고치기 전과 뒤를 모두 감싼다.
TEST(RenderTerrainVirtualTextures_EditsRedrawTheTouchedPart) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = PaintedAt(0.0);
    // 추가할 때의 고친 자리는 읽지 않는다.
    desc.virtualTextureEdit = EditOf(IntVec2(1, 1), IntVec2(2, 2), true);
    REQUIRE(bench.Add(0, desc));
    CHECK(bench.IsOne(0.0, 126.0));

    desc.virtualTextureEdit = EditOf(IntVec2(10, 20), IntVec2(12, 30), true);
    ++desc.heightmapRevision;
    SetHeight(desc, 50.0);
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsOne(9.0, 13.0));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasY(bench.Areas()[0], 19.0, 31.0) && HasZ(bench.Areas()[0], -50.0, 50.0));
    CHECK(math::Abs(bench.Areas()[0].pageMargin - 4.0f / static_cast<float>(Quads)) < 1e-6f);

    // 낮춘 뒤에도 옛 높이까지 다시 그린다.
    SetHeight(desc, 5.0);
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasZ(bench.Areas()[0], -50.0, 50.0));

    // weightmap만 고치면 표면이 그대로다. 높이 범위는 이제 지금 것뿐이다.
    desc.virtualTextureEdit = EditOf(IntVec2(0, 0), IntVec2(3, 126), false);
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasX(bench.Areas()[0], 0.0, 4.0) && HasY(bench.Areas()[0], 0.0, 126.0));
    CHECK(HasZ(bench.Areas()[0], -5.0, 5.0) && bench.Areas()[0].pageMargin == 0.0f);
    REQUIRE(bench.Step());
    CHECK(bench.IsClean());

    // 한 적용의 두 교체는 고친 자리를 합친다.
    TerrainRenderDesc other = desc;
    desc.virtualTextureEdit = EditOf(IntVec2(10, 10), IntVec2(12, 12), false);
    other.virtualTextureEdit = EditOf(IntVec2(20, 30), IntVec2(22, 32), true);
    const RenderTerrainUpdate updates[] = {{Terrain(0), desc}, {Terrain(0), other}};
    SceneChangeList changes;
    changes.terrainUpdates = updates;
    REQUIRE(bench.Step(changes));
    CHECK(bench.IsOne(9.0, 23.0) && HasY(bench.Areas()[0], 9.0, 33.0));
    CHECK(bench.Areas()[0].pageMargin > 0.0f);

    // 그림을 정하는 값도 바뀌었으면 전체다.
    desc.virtualTexture.lodBias = 1;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasX(bench.Areas()[0], 0.0, 126.0) && bench.Areas()[0].pageMargin == 0.0f);

    // 테이블이 거절한 교체의 고친 자리는 버린다.
    TerrainRenderDesc rejected = desc;
    rejected.lodBlendRange = 0.0f;
    REQUIRE(bench.Change(0, rejected));
    CHECK(bench.IsClean() && bench.scene.Terrains().ContractViolations() == 1);
}

// 목록이 바뀌면 옛 가상 텍스처에서는 지우고 새것에는 처음 그린다.
TEST(RenderTerrainVirtualTextures_ListChangesRedrawBothTextures) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    // 값 교체로 처음 그리기 시작한다.
    REQUIRE(bench.Add(0, TerrainAt(0.0)));
    REQUIRE(bench.Change(0, PaintedAt(0.0)));
    CHECK(bench.IsOne(0.0, 126.0));

    TerrainRenderDesc wet = PaintedAt(0.0);
    wet.virtualTexture.textures = Span<const RenderVirtualTextureId>(&WetTexture, 1);
    wet.virtualTextureEdit = EditOf(IntVec2(1, 1), IntVec2(2, 2), true);
    REQUIRE(bench.Change(0, wet));
    CHECK(bench.IsOne(0.0, 126.0));
    REQUIRE(bench.Areas(false, WetTexture).Size() == 1);
    CHECK(HasX(bench.Areas(false, WetTexture)[0], 0.0, 126.0));

    REQUIRE(bench.Change(0, TerrainAt(0.0)));
    CHECK(bench.Areas().IsEmpty() && bench.Areas(false, WetTexture).Size() == 1);
    CHECK(bench.scene.TerrainVirtualTextures().Rows().Find(0) == nullptr);
    REQUIRE(bench.Change(0, TerrainAt(300.0)));
    CHECK(bench.IsClean());
}

// 픽셀에서 높이를 읽는 지형은 고친 자리의 옆 칸까지만 다시 그린다. 그릴 볼륨 하나라도 기울었으면
// 메시로 그리므로 다시 넓어진다.
TEST(RenderTerrainVirtualTextures_HeightPerPixelNarrowsTheEdit) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId textures[] = {GroundTexture, WetTexture};
    TerrainRenderDesc desc = PaintedAt(0.0);
    desc.virtualTexture.textures = textures;
    desc.virtualTextureNumLods = 2;
    desc.virtualTextureHeight = RenderTerrainVirtualTextureHeight::PixelTriangle;
    REQUIRE(bench.Add(0, desc) && bench.AddVolume(0, GroundTexture, false));
    desc.virtualTextureEdit = EditOf(IntVec2(60, 60), IntVec2(60, 60), true);
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasX(bench.Areas()[0], 59.0, 61.0) && bench.Areas()[0].pageMargin == 0.0f);

    REQUIRE(bench.AddVolume(1, WetTexture, false, Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.2)));
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.Areas().Size() == 1);
    CHECK(HasX(bench.Areas()[0], 28.0, 92.0) && bench.Areas()[0].pageMargin > 0.0f);
}

// LOD 격자의 칸을 잃은 component와 자료가 장치의 상한을 넘은 지형은 페이지에서도 빠진다.
TEST(RenderTerrainVirtualTextures_FollowsWhatTheTerrainCannotDraw) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    RenderTerrainVirtualTextures& painted = bench.scene.TerrainVirtualTextures();
    TerrainRenderDesc moved = PaintedAt(0.0);
    moved.gridCoord = IntVec2(7, 0);
    REQUIRE(bench.Add(2, moved));
    CHECK(painted.Draws(2, bench.scene.Terrains()));
    // 번호가 작은 행이 같은 칸에 들어온다. 가상 텍스처에 그리지 않는 component여도 같다.
    TerrainRenderDesc first = TerrainAt(400.0);
    first.gridCoord = IntVec2(7, 0);
    REQUIRE(bench.Add(0, first));
    CHECK(!painted.Draws(2, bench.scene.Terrains()) && bench.IsOne(0.0, 126.0));
    REQUIRE(bench.Remove(0));
    CHECK(painted.Draws(2, bench.scene.Terrains()) && bench.IsOne(0.0, 126.0));

    painted.SetOverLimit(true);
    REQUIRE(bench.Step());
    CHECK(!painted.Draws(2, bench.scene.Terrains()) && bench.IsOne(0.0, 126.0));
    painted.SetOverLimit(true);
    REQUIRE(bench.Step());
    CHECK(bench.IsClean());
    painted.SetOverLimit(false);
    REQUIRE(bench.Step());
    CHECK(bench.IsOne(0.0, 126.0));
}

// custom primitive data가 달라진 component만 다시 그린다.
TEST(RenderTerrainVirtualTextures_FollowsCustomPrimitiveData) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(0, PaintedAt(0.0)) && bench.Add(1, PaintedAt(200.0)) &&
            bench.Add(2, TerrainAt(400.0)));
    REQUIRE(bench.Step());
    REQUIRE(bench.IsClean());
    const auto change = [&bench](uint32 index, Span<const float> values) noexcept {
        const RenderTerrainCustomPrimitiveDataUpdate update{Terrain(index), values};
        SceneChangeList changes;
        changes.terrainCustomPrimitiveDataUpdates =
            Span<const RenderTerrainCustomPrimitiveDataUpdate>(&update, 1);
        return bench.Step(changes);
    };
    const float values[] = {0.5f};
    REQUIRE(change(1, values));
    CHECK(bench.IsOne(200.0, 326.0));
    REQUIRE(change(1, values));
    CHECK(bench.IsClean());
    REQUIRE(change(2, values));
    CHECK(bench.IsClean());
    REQUIRE(change(1, {}));
    CHECK(bench.IsOne(200.0, 326.0));
}

// 머티리얼의 새 판과 다른 머티리얼은 다시 그린다. 페이지가 쓰지 않는 LOD의 머티리얼은 아니다.
TEST(RenderTerrainVirtualTextures_FollowsMaterials) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial second(bench.allocator, DrawBench::TwoSidedOptions());
    REQUIRE(second.ready && bench.materials.table.Add(TwoSidedMaterialId, second.Desc()).IsOk());
    const RenderMaterialId materials[] = {renderer_test::DrawMaterialId, TwoSidedMaterialId};
    uint8 lods[MaxLod + 1] = {0, 0, 0, 0, 0, 0};
    TerrainRenderDesc desc = PaintedAt(0.0);
    desc.materials = materials;
    desc.lodToMaterial = lods;
    REQUIRE(bench.Add(0, desc) && bench.Step());
    CHECK(bench.IsClean());
    REQUIRE(bench.materials.table
                .Replace(renderer_test::DrawMaterialId, bench.materials.material.Desc())
                .IsOk());
    REQUIRE(bench.Step());
    CHECK(bench.IsOne(0.0, 126.0));

    lods[MaxLod] = 1;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsClean());
    lods[0] = 1;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsOne(0.0, 126.0));
}

// 텍스처의 그림이 늦게 바뀌면 다시 그린다. 값만 바뀐 갱신과, 가상 텍스처에 내는 출력이 없는
// 머티리얼은 아니다.
TEST(RenderTerrainVirtualTextures_RedrawsWhenATextureArrivesLate) {
    for (const uint8 outputs : {uint8{0}, uint8{1}}) {
        VirtualTextureBench bench;
        REQUIRE(bench.ready);
        renderer_test::TestMaterialOptions options;
        options.usesTexture = true;
        options.virtualTextureOutputs = outputs;
        renderer_test::TestMaterial paint(bench.allocator, options);
        REQUIRE(paint.ready && bench.materials.table.Add(TwoSidedMaterialId, paint.Desc()).IsOk());
        TerrainRenderDesc desc = PaintedAt(0.0);
        desc.materials = Span<const RenderMaterialId>(&TwoSidedMaterialId, 1);
        REQUIRE(bench.Add(0, desc) && bench.Step());
        CHECK(bench.IsClean());

        RenderMaterialUpdate update;
        update.id = TwoSidedMaterialId;
        update.parameters = paint.parameters.View();
        update.textures = paint.textures.View();
        update.textureExtents = paint.textureExtents.View();
        paint.textures[0] = RenderTextureRef{SlotHandle{8, 1}};
        REQUIRE(bench.materials.table.Update(update));
        REQUIRE(bench.Step());
        CHECK(bench.IsClean());

        update.lateTextureRevision = 1;
        for (const bool isFirst : {true, false}) {
            REQUIRE(bench.materials.table.Update(update));
            REQUIRE(bench.Step());
            CHECK(isFirst && outputs != 0 ? bench.IsOne(0.0, 126.0) : bench.IsClean());
        }
    }
}

// 숨기고 보이는 것은 빼고 더하는 것이다. 고른 component는 먼저 그린다.
TEST(RenderTerrainVirtualTextures_FollowsVisibilityAndSelection) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = PaintedAt(0.0);
    REQUIRE(bench.Add(0, desc));
    REQUIRE(bench.Select(0, RenderInstanceEditorSelected));
    CHECK(bench.IsClean());
    desc.editorFlags = RenderInstanceEditorSelected;
    desc.virtualTextureEdit = EditOf(IntVec2(5, 5), IntVec2(6, 6), true);
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.Areas(true).Size() == 1 && bench.Areas(false).IsEmpty());

    desc.editorFlags = 0;
    desc.visibleInMainPass = false;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsOne(0.0, 126.0));
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsClean());
    desc.visibleInMainPass = true;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.IsOne(0.0, 126.0));
}

// 가상 텍스처에만 그리는 component는 주 pass와 그림자에서 빠지고, 페이지에는 그린다.
TEST(RenderTerrainVirtualTextures_LeavesTheMainPass) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    RenderTerrainTable& table = bench.scene.Terrains();
    TerrainRenderDesc desc = PaintedAt(0.0);
    desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::FromVirtualTexture;
    REQUIRE(bench.Add(0, desc));
    CHECK(bench.DrawnFlagsOf(0) == DrawnFlags && !bench.mainPassChanged && bench.Sees(0, false));
    const uint64 before = table.Revision(0);
    REQUIRE(bench.AddVolume(0, GroundTexture, true));
    CHECK(bench.DrawnFlagsOf(0) == 0 && table.SentFlags(0) == DrawnFlags && bench.mainPassChanged);
    CHECK(table.Revision(0) > before && !bench.Sees(0, false));
    CHECK(bench.scene.TerrainVirtualTextures().Draws(0, table) && bench.IsClean());

    // 다음 값 교체 뒤에도 빠져 있다. 바뀐 것이 없으면 revision이 그대로다.
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.DrawnFlagsOf(0) == 0);
    const uint64 settled = table.Revision(0);
    REQUIRE(bench.Step());
    CHECK(!bench.mainPassChanged && table.Revision(0) == settled);

    // 가상 텍스처의 편집만 실은 교체는 주 pass에서 빠진 채로 두고 revision도 올리지 않는다.
    desc.virtualTextureEdit.min = IntVec2(3, 3);
    desc.virtualTextureEdit.max = IntVec2(4, 4);
    REQUIRE(bench.Change(0, desc, true));
    CHECK(bench.DrawnFlagsOf(0) == 0 && !bench.mainPassChanged);
    CHECK(table.Revision(0) == settled);
    CHECK(!bench.scene.TerrainVirtualTextures().Damage().IsEmpty());
    desc.virtualTextureEdit = render::RenderTerrainVirtualTextureEdit{};

    desc.virtualTexture.castHiddenShadow = true;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.DrawnFlagsOf(0) == RenderInstanceCastShadow);
    bench.enabled = false;
    REQUIRE(bench.Step());
    CHECK(bench.DrawnFlagsOf(0) == DrawnFlags && bench.mainPassChanged);
}

// 어떤 view가 보이라고 하면 테이블에는 남고, 보이라고 하지 않은 view는 따로 뺀다. 고른 component는
// 어느 view에서나 보인다.
TEST(RenderTerrainVirtualTextures_ShowFlagIsPerView) {
    VirtualTextureBench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = PaintedAt(0.0);
    desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Never;
    REQUIRE(bench.Add(0, desc));
    CHECK(!bench.Sees(0, true));
    bench.shown = true;
    REQUIRE(bench.Step());
    CHECK(bench.DrawnFlagsOf(0) == DrawnFlags);
    CHECK(bench.Sees(0, true) && !bench.Sees(0, false));
    REQUIRE(bench.Select(0, RenderInstanceEditorSelected));
    CHECK(bench.Sees(0, false));
    bench.shown = false;
    REQUIRE(bench.Step());
    CHECK(bench.DrawnFlagsOf(0) == DrawnFlags && bench.Sees(0, false));
    REQUIRE(bench.Select(0, 0));
    CHECK(bench.DrawnFlagsOf(0) == 0 && !bench.Sees(0, true));
}

// 자리를 잡지 못한 적용은 행을 바꾸지 않는다.
TEST(RenderTerrainVirtualTextures_ReserveSurvivesAllocationFailure) {
    const RenderTerrainAdd add{Terrain(3), PaintedAt(0.0)};
    SceneChangeList changes;
    changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
    bool succeeded = false;
    for (usize attempt = 1; attempt < 16 && !succeeded; ++attempt) {
        SystemAllocator memory;
        test::NFailAllocator allocator(memory);
        RenderTerrainVirtualTextures textures(allocator);
        allocator.FailOnAttempt(attempt);
        succeeded = textures.Reserve(changes, 4).IsOk();
        CHECK(textures.Rows().Rows().IsEmpty());
        allocator.DisableFailure();
        CHECK(textures.Reserve(changes, 4).IsOk());
        CHECK(attempt > 1 || !succeeded);
    }

    CHECK(succeeded);
}

} // namespace render_terrain_virtual_textures_tests_file
