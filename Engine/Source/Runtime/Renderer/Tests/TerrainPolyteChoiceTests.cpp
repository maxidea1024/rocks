#include "PolyteSceneBench.h"
#include "TerrainDrawBench.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/TerrainPolyteChoice.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 지형 묶음을 heightmap과 Polyte 메시 가운데 무엇으로 그릴지 정하는 시험이다(Docs/Design/Terrain
// 16.6절). 렌더러의 view와 그림자까지 이은 시험은 RendererTerrainPolyteTests.cpp다.
using namespace rocks;
using namespace rocks::render;

namespace terrain_polyte_choice_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using terrain_draw_bench::Terrain;
using terrain_draw_bench::TerrainAt;

constexpr uint32 PolyteFlags = PlainInstanceFlags | RenderInstancePolyteOnly;
constexpr const char* PlainInstanceTemplate =
    "{Count} terrain components name a Polyte instance without RenderInstancePolyteOnly; both the "
    "instance and the terrain are drawn";

// 인스턴스 0을 가리키는 지형 0과 1, 아무것도 가리키지 않는 지형 2다.
struct ChoiceBench {
    ChoiceBench() noexcept : choice(scene.allocator) {
        ready = scene.ready && scene.materials.table.SetEngineDefault(DrawMaterialId).IsOk() &&
                scene.Add(0, PolyteSceneBench::ResponsiveId, PolyteFlags) && AddTerrain();
    }

    bool AddTerrain() noexcept {
        RenderTerrainAdd adds[] = {{Terrain(0), TerrainAt(0.0)},
                                   {Terrain(1), TerrainAt(200.0)},
                                   {Terrain(2), TerrainAt(400.0)}};
        adds[0].desc.polyteInstance = InstanceId(0);
        adds[1].desc.polyteInstance = InstanceId(0);
        SceneChangeList changes;
        changes.terrainAdds = adds;
        return ApplyTerrain(changes);
    }

    bool ApplyTerrain(const SceneChangeList& changes) noexcept {
        if (!scene.scene.Reserve(changes)) {
            return false;
        }

        scene.scene.ApplyTerrains(changes, scene.materials, scene.gpu);
        return scene.Apply();
    }

    bool SetFlags(uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{InstanceId(0), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return scene.Apply(changes);
    }

    // 지형 0과 1이 instance를 가리킨다. second는 지형 1을 더 고친다.
    template <typename Change>
    bool PointAt(RenderInstanceId instance, Change&& second) noexcept {
        TerrainRenderDesc descs[] = {TerrainAt(0.0), TerrainAt(200.0)};
        descs[0].polyteInstance = instance;
        descs[1].polyteInstance = instance;
        second(descs[1]);
        const RenderTerrainUpdate updates[] = {{Terrain(0), descs[0]}, {Terrain(1), descs[1]}};
        SceneChangeList changes;
        changes.terrainUpdates = updates;
        return ApplyTerrain(changes);
    }

    bool PointAt(RenderInstanceId instance) noexcept {
        return PointAt(instance, [](TerrainRenderDesc&) noexcept {});
    }

    Result<void> Update(TerrainPolyteChoice& out, bool enabled = true) noexcept {
        return out.Update(scene.scene,
                          PolyteRowSource(scene.scene, scene.gpu, scene.meshes, scene.polyte),
                          enabled);
    }

    // 다시 정한 뒤 묶음을 메시로 그리는가다. 메시와 지형의 답이 어긋나면 broken이다.
    bool DrawsPolyte(bool enabled = true) noexcept {
        if (!Update(choice, enabled)) {
            broken = true;
            return false;
        }

        const bool drawn = choice.DrawsInstance(0);
        broken = broken || choice.ReplacesTerrain(0) != drawn ||
                 choice.ReplacesTerrain(1) != drawn || choice.ReplacesTerrain(2);
        // 그림자도 같은 답을 쓴다.
        const RenderTerrainTable& table = scene.scene.Terrains();
        broken = broken || TerrainRowCastsShadow(table, 0, &choice) !=
                               (!drawn && TerrainRowCastsShadow(table, 0, nullptr));
        return drawn;
    }

    PolyteSceneBench scene;
    TerrainPolyteChoice choice;
    bool ready = false;
    bool broken = false;
};

// 두 목록을 같은 usesPolyte로 거르면 묶음은 한 번만 남는다. 다른 행은 그대로다.
TEST(TerrainPolyteChoice_FiltersOneOfTheTwo) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.scene.Add(1, DrawMaterialId));
    REQUIRE(bench.DrawsPolyte());
    for (const bool usesPolyte : {true, false}) {
        Array<uint32> instances(bench.scene.allocator);
        Array<uint32> terrain(bench.scene.allocator);
        const uint32 allInstances[] = {0, 1};
        const uint32 allTerrain[] = {0, 1, 2};
        REQUIRE(instances.TryAppend(allInstances) && terrain.TryAppend(allTerrain));
        bench.choice.FilterInstances(bench.scene.scene, usesPolyte, instances);
        bench.choice.FilterTerrain(usesPolyte, terrain);
        if (usesPolyte) {
            REQUIRE(instances.Size() == 2 && terrain.Size() == 1);
            CHECK(instances[0] == 0 && instances[1] == 1 && terrain[0] == 2);
        } else {
            REQUIRE(instances.Size() == 1 && terrain.Size() == 3);
            CHECK(instances[0] == 1 && terrain[0] == 0 && terrain[2] == 2);
        }
    }

    CHECK(!bench.DrawsPolyte(false) && !bench.broken);
}

// 편집 표시가 묶음의 한 component에만 있어도 묶음 전체가 heightmap이다.
TEST(TerrainPolyteChoice_EditorDisplayKeepsTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.DrawsPolyte());
    const RenderMaterialId base[] = {DrawMaterialId};
    RenderTerrainEditorDisplayUpdate update{Terrain(1), base, {}};
    SceneChangeList changes;
    changes.terrainEditorDisplayUpdates = Span<const RenderTerrainEditorDisplayUpdate>(&update, 1);
    REQUIRE(bench.ApplyTerrain(changes));
    CHECK(!bench.DrawsPolyte());
    update.baseMaterials = {};
    REQUIRE(bench.ApplyTerrain(changes));
    CHECK(bench.DrawsPolyte());

    // 묶음 밖의 표시는 상관없다.
    update = {Terrain(2), base, {}};
    REQUIRE(bench.ApplyTerrain(changes));
    CHECK(bench.DrawsPolyte() && !bench.broken);
}

// 머티리얼이 엔진 기본으로 바뀐 섹션이 있으면 heightmap이다. 바뀐 머티리얼도 Polyte로 그릴 수
// 있으므로 PolyteRowSource는 그린다고 답한다. 머티리얼이 null인 섹션은 바뀐 것이 아니다.
TEST(TerrainPolyteChoice_ReplacedMaterialsKeepTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.DrawsPolyte());
    RenderMaterialTable& materials = bench.scene.materials.table;
    renderer_test::TestMaterialContext& context = bench.scene.materials.context;
    // 렌더러처럼 바뀐 판정을 장면에 옮긴다.
    const auto refresh = [&]() noexcept {
        materials.SetContext(&context.context);
        bench.scene.scene.ApplyMaterialChanges(materials, true);
        materials.ClearChanged();
        return bench.scene.Apply();
    };
    const auto rowDraws = [&]() noexcept {
        const PolyteRowSource source(bench.scene.scene, bench.scene.gpu, bench.scene.meshes,
                                     bench.scene.polyte);
        return source.Draws(0);
    };

    // Polyte 셰이더가 없는 머티리얼이다.
    context.terrainOnlyBundle = materials.Find(PolyteSceneBench::ResponsiveId)->bundleId;
    REQUIRE(context.terrainOnlyBundle != 0 && refresh());
    CHECK(rowDraws() && !bench.DrawsPolyte());
    context.terrainOnlyBundle = 0;
    REQUIRE(refresh());
    CHECK(bench.DrawsPolyte());

    // 셰이더를 컴파일하는 동안이다.
    context.completeBundle = materials.Find(DrawMaterialId)->bundleId;
    context.bundle = MaterialBundleState::Incomplete;
    context.provision = MaterialBundleProvision::Pending;
    REQUIRE(refresh());
    CHECK(bench.scene.scene.SectionStates(0)[0].reason == RenderMaterialReason::Compiling);
    CHECK(rowDraws() && !bench.DrawsPolyte());
    context.bundle = MaterialBundleState::Complete;
    REQUIRE(refresh());
    CHECK(bench.DrawsPolyte());

    REQUIRE(bench.scene.Assign(0, RenderMaterialId{}));
    CHECK(bench.DrawsPolyte());
    // Polyte가 그릴 수 없는 머티리얼이다.
    REQUIRE(bench.scene.Assign(0, PolyteSceneBench::TranslucentId));
    CHECK(!bench.DrawsPolyte() && !bench.broken);
}

// 메시가 없거나 숨었거나 Polyte 데이터가 없으면 heightmap이다. 가리키는 지형이 없는 메시는 그리지
// 않는다.
TEST(TerrainPolyteChoice_MissingInstancesKeepTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.SetFlags(PolyteFlags & ~RenderInstanceVisible));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.SetFlags(PolyteFlags | RenderInstanceNoPolyte));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.SetFlags(PolyteFlags));
    CHECK(bench.DrawsPolyte());

    // 지우고 같은 자리에 다시 넣은 메시는 다른 메시다.
    REQUIRE(bench.scene.Remove(0));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.scene.Add(0, DrawMaterialId, PolyteFlags, 0, 2));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.PointAt(InstanceId(0, 2)));
    CHECK(bench.DrawsPolyte());

    // Polyte 데이터가 없는 메시다.
    REQUIRE(bench.scene.Add(3, DrawMaterialId, PolyteFlags, 1));
    REQUIRE(bench.PointAt(InstanceId(3)) && bench.Update(bench.choice));
    CHECK(!bench.choice.DrawsInstance(3) && !bench.choice.ReplacesTerrain(0));
    // 이제 메시 0을 가리키는 지형이 없다.
    CHECK(!bench.choice.DrawsInstance(0) && !bench.broken);
}

// 어떤 view나 그림자가 메시만 뺄 수 있으면 묶음 전체가 heightmap이다. 아니면 그 view에는 둘 다
// 없다.
TEST(TerrainPolyteChoice_PartlyDrawnInstancesKeepTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.DrawsPolyte());
    for (const uint32 flag : {RenderInstanceNoMainPass, RenderInstanceNoReflectionCapture,
                              RenderInstanceCastInsetShadow, RenderInstanceSelfShadowOnly}) {
        REQUIRE(bench.SetFlags(PolyteFlags | flag));
        CHECK(!bench.DrawsPolyte());
    }

    REQUIRE(bench.SetFlags(PolyteFlags));
    CHECK(bench.DrawsPolyte());

    // 그리기 거리는 메시와 component의 경계 중심에서 재므로 한쪽만 빠질 수 있다.
    const RenderMaterialId material = DrawMaterialId;
    uint32 index = 1;
    for (const bool minimum : {true, false}) {
        RenderInstanceAdd add =
            renderer_test::InstanceAddOf(index, renderer_test::TranslationOf(0.0), PolyteFlags);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        (minimum ? add.desc.minDrawDistance : add.desc.maxDrawDistance) = 5000.0;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        REQUIRE(bench.scene.Apply(changes) && bench.PointAt(add.id) && bench.Update(bench.choice));
        CHECK(!bench.choice.DrawsInstance(index) && !bench.choice.ReplacesTerrain(0));
        ++index;
    }

    CHECK(!bench.broken);
}

// 묶음의 한 component라도 메시와 다르게 보이거나 그림자를 드리우면 heightmap이다.
TEST(TerrainPolyteChoice_DifferentComponentsKeepTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.DrawsPolyte());
    REQUIRE(bench.PointAt(InstanceId(0),
                          [](TerrainRenderDesc& desc) noexcept { desc.castShadow = false; }));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.PointAt(
        InstanceId(0), [](TerrainRenderDesc& desc) noexcept { desc.visibleInMainPass = false; }));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.PointAt(InstanceId(0),
                          [](TerrainRenderDesc& desc) noexcept { desc.maxDrawDistance = 5000.0; }));
    CHECK(!bench.DrawsPolyte());
    REQUIRE(bench.PointAt(InstanceId(0)));
    CHECK(bench.DrawsPolyte());
    REQUIRE(bench.SetFlags(PolyteFlags & ~RenderInstanceCastShadow));
    CHECK(!bench.DrawsPolyte() && !bench.broken);
}

// 가상 텍스처에만 그리는 component를 어떤 view만 보이면 묶음의 모양이 view마다 다르다. 그때는
// heightmap이다. 모든 view에서 빠지면 메시와 보이는 값이 달라 역시 heightmap이다.
TEST(TerrainPolyteChoice_VirtualTextureOnlyTerrainKeepsTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.DrawsPolyte());
    const RenderVirtualTextureId texture{AssetId{Guid{0x5450, 1}}};
    const auto paint = [&texture](TerrainRenderDesc& desc, RenderVirtualTextureMainPass pass) {
        desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&texture, 1);
        desc.virtualTexture.mainPass = pass;
    };
    REQUIRE(bench.PointAt(InstanceId(0), [&](TerrainRenderDesc& desc) noexcept {
        paint(desc, RenderVirtualTextureMainPass::Always);
    }));
    (void)bench.scene.scene.UpdateVirtualTexturePrimitives(true, true);
    CHECK(bench.DrawsPolyte());
    REQUIRE(bench.PointAt(InstanceId(0), [&](TerrainRenderDesc& desc) noexcept {
        paint(desc, RenderVirtualTextureMainPass::Never);
    }));
    (void)bench.scene.scene.UpdateVirtualTexturePrimitives(true, true);
    CHECK(!bench.DrawsPolyte());
    (void)bench.scene.scene.UpdateVirtualTexturePrimitives(true, false);
    CHECK(!bench.DrawsPolyte() && !bench.broken);
}

// RenderInstancePolyteOnly가 아닌 메시를 가리키면 바꾸지 않고 Error를 수가 바뀔 때 한 번 남긴다.
TEST(TerrainPolyteChoice_ReportsPlainInstances) {
    terrain_draw_bench::DrawCapturedLogs logs;
    LogInstallScope installed(logs.logs);
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.SetFlags(PlainInstanceFlags));
    CHECK(!bench.DrawsPolyte() && !bench.DrawsPolyte());
    CHECK(logs.Count(LogLevel::Error, PlainInstanceTemplate) == 1);
    REQUIRE(bench.SetFlags(PolyteFlags));
    CHECK(bench.DrawsPolyte());
    REQUIRE(bench.SetFlags(PlainInstanceFlags));
    CHECK(!bench.DrawsPolyte() && !bench.broken);
    CHECK(logs.Count(LogLevel::Error, PlainInstanceTemplate) == 2);

    // 장면마다 따로 센다. 다른 장면을 번갈아 갱신해도 다시 남기지 않는다.
    RenderScene other(bench.scene.allocator, RenderSceneId{13, 1, 0});
    for (uint32 frame = 0; frame < 2; ++frame) {
        REQUIRE(bench.choice.Update(
            other, PolyteRowSource(other, bench.scene.gpu, bench.scene.meshes, bench.scene.polyte),
            true));
        CHECK(!bench.DrawsPolyte());
    }

    CHECK(logs.Count(LogLevel::Error, PlainInstanceTemplate) == 2);
    bench.choice.RemoveScene(PolyteSceneBench::Scene);
    CHECK(!bench.DrawsPolyte());
    CHECK(logs.Count(LogLevel::Error, PlainInstanceTemplate) == 3);
}

// 할당이 실패하면 모든 묶음이 heightmap이고, 다음 갱신은 정상이다.
TEST(TerrainPolyteChoice_FailedUpdateKeepsTheHeightmap) {
    ChoiceBench bench;
    REQUIRE(bench.ready);
    SystemAllocator system;
    test::NFailAllocator failing(system);
    // 할당은 셋이다: 묶음의 지형 행, 지형 행마다의 답, 그릴 메시 행.
    for (uint64 attempt = 1; attempt <= 3; ++attempt) {
        TerrainPolyteChoice choice(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> updated = bench.Update(choice);
        failing.DisableFailure();
        REQUIRE(!updated);
        CHECK(updated.Error() == ErrorCode::OutOfMemory);
        CHECK(!choice.DrawsInstance(0) && !choice.ReplacesTerrain(0) && !choice.ReplacesTerrain(1));
        REQUIRE(bench.Update(choice));
        CHECK(choice.DrawsInstance(0) && choice.ReplacesTerrain(0) && choice.ReplacesTerrain(1));
    }
}

// 지형은 거리장과 Radia 카드에 heightmap으로 들어간다(렌더러 RD2d). 메시 행은 들어가지 않는다.
TEST(TerrainPolyteChoice_InstancesStayOutOfIndirectLighting) {
    ChoiceBench bench;
    REQUIRE(bench.ready && bench.SetFlags(PlainInstanceFlags));
    CHECK(IsDistanceFieldRow(bench.scene.scene, 0) && IsRadiaRow(bench.scene.scene, 0));
    REQUIRE(bench.SetFlags(PolyteFlags));
    CHECK(!IsDistanceFieldRow(bench.scene.scene, 0) && !IsRadiaRow(bench.scene.scene, 0));
}

} // namespace terrain_polyte_choice_tests_file
