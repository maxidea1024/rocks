// 지형 Actor의 Inspector 배치 시험이다(Docs/Design/Terrain 9.8.5절 TN12b3 — 에디터 데이터 빌드):
// 상속과 덮어쓰기 가능 속성의 줄, 상자로 켜고 끄기와 undo, 두 지형의 region, 주인이 없을 때의
// 거절, "Information" 줄의 값과 보임, 레벨에 따라 숨기는 줄.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorView.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainRegion.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include "../Private/Panel/Proxy/TerrainInformationLabel.h"
#include "../Private/Panel/Proxy/TerrainProxyDetails.h"
#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::proxy_details_tests_file {

using namespace panel_support;

namespace {

constexpr StringView ProxyInheritedNote("This property is inherited from the parent terrain.");

// 고른 지형 Actor를 보이는 Inspector 하나를 더한 장면이다.
struct ProxyDetailsScene : PanelScene {
    explicit ProxyDetailsScene(AssetEnv& env) noexcept : PanelScene(env), layouts(env.allocator) {
    }

    ~ProxyDetailsScene() {
        inspector.Reset();
        details.Reset();
    }

    // 지형 하나와 Inspector를 만든다. gridSize가 0이 아니면 region으로 나눈다.
    // settings는 World의 설정 문맥이다(렌더 장면을 붙이는 시험).
    bool Open(AssetEnv& env, int32 gridSize, config::ConfigContext* settings = nullptr) noexcept {
        if (!Start(env, true, settings) || !MakePanel() || !Divide(tools.guid, gridSize)) {
            return false;
        }

        auto made =
            SharedPtr<TerrainProxyDetails>::TryMake(allocator, allocator, tools.setup.service);
        auto view =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !view || !made.Value()->Register(layouts) ||
            !view.Value()->Initialize({.editors = &editors, .layouts = &layouts})) {
            return false;
        }

        details = made.Value();
        inspector = view.Value();
        return true;
    }

    World& GetWorld() noexcept {
        return tools.setup.GetWorld();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    bool Divide(const Guid& terrain, int32 gridSize) noexcept {
        {
            auto scope = Level().BeginUnrecorded();
            TerrainDiscardChangeSink sink;
            if (!scope || !ChangeTerrainGridSize(GetWorld(), terrain, gridSize, sink)) {
                return false;
            }
        }

        return Settle();
    }

    ObjectHandle Owner(const Guid& terrain) noexcept {
        const TerrainInfo* info = PartsInfo(GetWorld(), terrain);
        return info != nullptr ? info->Owner() : ObjectHandle{};
    }

    ObjectHandle Region(const Guid& terrain, usize index) noexcept {
        const TerrainInfo* info = PartsInfo(GetWorld(), terrain);
        return info != nullptr && index < info->RegionCount() ? info->RegionAt(index)
                                                              : ObjectHandle{};
    }

    bool Inspect(Span<const ObjectHandle> objects) noexcept {
        editor::EditorLevelSession& levels = *tools.setup.level.levels;
        const bool isSet = inspector
                               ->SetTargets({.document = levels.Document(),
                                             .commands = &levels.Commands(),
                                             .objects = objects})
                               .IsOk();
        inspector->FlushPending();
        return isSet;
    }

    ui::PropertyGridSource& Shown() noexcept {
        return inspector->Grid()->Source();
    }

    // 도구 이름이나 이름표가 name인 줄의 key다. 없으면 0이다.
    uint64 FindShown(StringView name) noexcept {
        for (uint32 index = 0; index < Shown().RootCount(); ++index) {
            if (const uint64 found = FindUnder(Shown().RootKey(index), name)) {
                return found;
            }
        }

        return 0;
    }

    uint64 FindUnder(uint64 parent, StringView name) noexcept {
        for (uint32 index = 0; index < Shown().ChildCount(parent); ++index) {
            const uint64 key = Shown().ChildKey(parent, index);
            ui::PropertyGridItem item;
            StringView before;
            StringView tag;
            if (Shown().Describe(key, item) &&
                (item.internalName == name ||
                 (item.persistId.Split("Information/", before, tag) && tag == name) ||
                 (item.persistId.Split("Polyte/", before, tag) && tag == name))) {
                return key;
            }

            if (const uint64 found = FindUnder(key, name)) {
                return found;
            }
        }

        return 0;
    }

    ui::PropertyGridItem Item(StringView name) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = FindShown(name);
        CHECK(key != 0 && Shown().Describe(key, item));
        return item;
    }

    ui::CheckState Box(StringView name) noexcept {
        const ui::PropertyGridItem item = Item(name);
        CHECK(item.editConditionToggle.HasValue());
        return item.editConditionToggle ? *item.editConditionToggle : ui::CheckState::Unchecked;
    }

    void Press(StringView name, bool isEnabled) noexcept {
        Shown().OnEditConditionChanged(FindShown(name), isEnabled);
        inspector->FlushPending();
    }

    void Reset(StringView name) noexcept {
        Shown().OnResetToDefault(FindShown(name));
        inspector->FlushPending();
    }

    bool IsOverridden(ObjectHandle region, StringView name) noexcept {
        auto read = GetWorld().With<TerrainRegion>(
            region, [&](const TerrainRegion& value) noexcept { return value.IsOverridden(name); });
        CHECK(read);
        return read && read.Value();
    }

    bool CastsShadow(ObjectHandle proxy) noexcept {
        auto read = GetWorld().With<TerrainProxy>(
            proxy, [](const TerrainProxy& value) noexcept { return value.castShadow; });
        CHECK(read);
        return read && read.Value();
    }

    // "Information"이나 "Polyte" 줄의 값 칸이다. 줄이 없으면 null이다.
    SharedPtr<ui::Element> InformationCell(StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = FindShown(tag);
        if (key == 0 || !Shown().Describe(key, item)) {
            return {};
        }

        auto made = Shown().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 화면에 붙은 칸은 프레임마다 글을 다시 묻는다.
    static bool CellShows(const SharedPtr<ui::Element>& cell, StringView expected) noexcept {
        auto* label = Part<TerrainInformationLabel>(cell);
        auto* text = Part<ui::TextLabel>(cell);
        if (label == nullptr || text == nullptr) {
            return false;
        }

        label->UpdateBoundAttributes();
        return PanelShowsAs(text->BoundText(), expected);
    }

    bool InformationShows(StringView tag, StringView expected) noexcept {
        return CellShows(InformationCell(tag), expected);
    }

    editor::InspectorClassLayouts layouts;
    SharedPtr<TerrainProxyDetails> details;
    SharedPtr<editor::InspectorView> inspector;
};

} // namespace

// 상속 속성의 줄은 안내를 달고 잠긴다. 덮어쓰기 가능 속성은 상자를 켜야 열린다. 켜기와 되돌리기는
// undo 하나씩이고, 끄면 주인의 값이다. 주인의 줄에는 상자가 없다.
TEST(TerrainProxyDetails_RegionRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProxyDetailsScene scene(env);
    REQUIRE(scene.Open(env, 2));
    const ObjectHandle region = scene.Region(scene.tools.guid, 0);
    REQUIRE(!region.IsNull());
    const ObjectHandle one[] = {region};
    REQUIRE(scene.Inspect(one));

    ui::PropertyGridItem item = scene.Item("maxLodLevel");
    CHECK(item.readOnly && !item.editConditionToggle.HasValue());
    REQUIRE(item.toolTipNote != nullptr);
    CHECK(item.toolTipNote->SourcePattern() == ProxyInheritedNote);
    CHECK(scene.Item("terrain").readOnly);

    item = scene.Item("castShadow");
    CHECK(item.readOnly && item.editConditionToolTip != nullptr && !item.customResetVisible);
    CHECK(scene.Box("castShadow") == ui::CheckState::Unchecked);

    const usize undo = scene.Level().UndoCount();
    scene.Press("castShadow", true);
    CHECK(scene.IsOverridden(region, "castShadow"));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Change Property Override"));
    CHECK(scene.Box("castShadow") == ui::CheckState::Checked);
    item = scene.Item("castShadow");
    CHECK(!item.readOnly && item.customResetVisible);
    CHECK(scene.Box("negativeZBoundsExtension") == ui::CheckState::Unchecked);

    {
        auto scope = scene.Level().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(scene.GetWorld().With<TerrainRegion>(
            region, [](TerrainRegion& value) noexcept { value.castShadow = false; }));
    }

    scene.Reset("castShadow");
    CHECK(!scene.IsOverridden(region, "castShadow") && scene.CastsShadow(region));
    CHECK(scene.Level().UndoCount() == undo + 2);
    CHECK(scene.Level().NextUndoTitle() == StringView("Reset Property Override"));
    CHECK(scene.Item("castShadow").readOnly);

    REQUIRE(scene.Level().Undo() && scene.Settle());
    scene.inspector->FlushPending();
    CHECK(scene.IsOverridden(region, "castShadow") && !scene.CastsShadow(region));
    CHECK(scene.Box("castShadow") == ui::CheckState::Checked);

    const ObjectHandle owner[] = {scene.Owner(scene.tools.guid)};
    REQUIRE(scene.Inspect(owner));
    item = scene.Item("castShadow");
    CHECK(!item.readOnly && !item.editConditionToggle.HasValue());
    CHECK(!scene.Item("maxLodLevel").readOnly);
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 고른 region을 지형이 달라도 undo 하나로 함께 바꾼다. 서로 다르면 상자가 미정 모양이다. 주인이
// 없는 region이 있으면 아무것도 바꾸지 않고 알린다.
TEST(TerrainProxyDetails_ManyRegions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProxyDetailsScene scene(env);
    REQUIRE(scene.Open(env, 2));
    const Guid first = scene.tools.guid;
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(second != Guid{} && scene.Divide(second, 3));
    const ObjectHandle regions[] = {scene.Region(first, 0), scene.Region(second, 0),
                                    scene.Region(first, 1)};
    REQUIRE(!regions[0].IsNull() && !regions[1].IsNull() && !regions[2].IsNull());

    REQUIRE(scene.Inspect({regions, 1}));
    scene.Press("castShadow", true);
    REQUIRE(scene.Inspect(regions));
    CHECK(scene.Box("castShadow") == ui::CheckState::Indeterminate);
    CHECK(scene.Item("castShadow").readOnly && scene.Item("castShadow").customResetVisible);

    const usize undo = scene.Level().UndoCount();
    scene.Press("castShadow", true);
    CHECK(scene.Box("castShadow") == ui::CheckState::Checked);
    CHECK(!scene.Item("castShadow").readOnly);
    for (const ObjectHandle region : regions) {
        CHECK(scene.IsOverridden(region, "castShadow"));
    }

    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.IsOverridden(regions[0], "castShadow"));
    CHECK(!scene.IsOverridden(regions[1], "castShadow"));
    CHECK(!scene.IsOverridden(regions[2], "castShadow"));

    scene.Reset("castShadow");
    CHECK(!scene.IsOverridden(regions[0], "castShadow"));

    // 두 번째 지형의 주인을 지운다.
    {
        auto scope = scene.Level().BeginUnrecorded();
        REQUIRE(scope && scene.GetWorld().DestroyActor(scene.Owner(second)));
        REQUIRE(scene.GetWorld().Settle());
    }

    REQUIRE(scene.Settle());
    REQUIRE(scene.Owner(second).IsNull() && scene.Inspect(regions));
    const usize before = scene.Level().UndoCount();
    const uint32 warnings = scene.tools.setup.EditorWarnings();
    scene.Press("castShadow", true);
    CHECK(!scene.IsOverridden(regions[0], "castShadow"));
    CHECK(!scene.IsOverridden(regions[2], "castShadow"));
    CHECK(scene.Level().UndoCount() == before);
    CHECK(scene.tools.setup.EditorWarnings() == warnings + 1);
    CHECK(scene.Box("castShadow") == ui::CheckState::Unchecked);
}

// "Information" 줄은 한 지형의 Actor만 골랐을 때 보인다. region을 골랐으면 region의 값이고, 서로
// 다르면 "Multiple Values"다. 이미 만든 칸도 지형이 바뀌면 따라온다.
TEST(TerrainProxyDetails_Information) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProxyDetailsScene scene(env);
    REQUIRE(scene.Open(env, 0));
    const Guid terrain = scene.tools.guid;
    const ObjectHandle owner = scene.Owner(terrain);
    REQUIRE(scene.Inspect({&owner, 1}));
    CHECK(scene.InformationShows("ComponentResolution", "8 x 8"));
    CHECK(scene.InformationShows("ComponentCount", "6"));
    CHECK(scene.InformationShows("ComponentSubsections", "1 x 1"));
    CHECK(scene.InformationShows("Resolution", "22 x 15"));
    CHECK(scene.InformationShows("RegionCount", "0"));
    CHECK(scene.InformationShows("TotalComponentCount", "6"));
    CHECK(scene.InformationShows("OverallResolution", "22 x 15"));

    const SharedPtr<ui::Element> count = scene.InformationCell("ComponentCount");
    const SharedPtr<ui::Element> regionCount = scene.InformationCell("RegionCount");
    REQUIRE(scene.Divide(terrain, 2));
    CHECK(ProxyDetailsScene::CellShows(count, "0"));
    CHECK(ProxyDetailsScene::CellShows(regionCount, "2"));

    // component 3×2가 2×2와 1×2로 나뉜다. 주인을 함께 골라도 region의 값이다.
    const ObjectHandle some[] = {owner, scene.Region(terrain, 0)};
    REQUIRE(scene.Inspect(some));
    CHECK(scene.InformationShows("ComponentCount", "4"));
    CHECK(scene.InformationShows("Resolution", "15 x 15"));
    const ObjectHandle both[] = {scene.Region(terrain, 0), scene.Region(terrain, 1)};
    REQUIRE(scene.Inspect(both));
    CHECK(scene.InformationShows("ComponentCount", "Multiple Values"));
    CHECK(scene.InformationShows("Resolution", "Multiple Values"));
    CHECK(scene.InformationShows("TotalComponentCount", "6"));
    CHECK(scene.InformationShows("OverallResolution", "22 x 15"));

    const Guid other = scene.tools.AddTerrain();
    REQUIRE(other != Guid{} && scene.Settle());
    const ObjectHandle two[] = {scene.Region(terrain, 0), scene.Owner(other)};
    REQUIRE(scene.Inspect(two));
    CHECK(scene.FindShown("ComponentCount") == 0 && scene.FindShown("OverallResolution") == 0);
    CHECK(scene.FindShown("castShadow") != 0);
}

// "Polyte" 범주의 상태 줄은 묶음이 있을 때만 보이고, 고른 Actor들의 묶음을 센다.
TEST(TerrainProxyDetails_PolyteStatus) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(terrain::RegisterTerrainConsoleSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    terrain_render_send::SendFakeScene render;
    terrain_render_send::SendFakeMaterials materials(render);
    ProxyDetailsScene scene(env);
    REQUIRE(scene.Open(env, 0, &context));
    World& world = scene.GetWorld();
    REQUIRE(world.SetRenderTerrainScene(&render));
    REQUIRE(world.SetRenderMaterialScene(&materials));
    render.Connect();
    const ObjectHandle owner = scene.Owner(scene.tools.guid);
    REQUIRE(world.Tick(terrain_render_send::SendStep));
    REQUIRE(scene.Inspect({&owner, 1}));
    CHECK(scene.FindShown("PolyteStatus") == 0 && scene.FindShown("enablePolyte") != 0);

    REQUIRE(world.With<TerrainProxy>(
        owner, [](TerrainProxy& proxy) noexcept { proxy.enablePolyte = true; }));
    scene.tools.setup.Subsystem().PolyteGroupsChanged();
    REQUIRE(world.Tick(terrain_render_send::SendStep));
    REQUIRE(scene.Inspect({}) && scene.Inspect({&owner, 1}));
    CHECK(scene.InformationShows("PolyteStatus", "Ready 0 of 1, 1 need a save"));
    // 보기와 편집 모드가 레벨 문서를 보므로 닫기 전에 놓는다.
    scene.inspector.Reset();
    scene.modes.LeaveForWorldEnd();
    scene.tools.target.Reset();
    REQUIRE(scene.tools.setup.level.levels->Close(true));
}

// 새 region을 스트리밍으로 만들지는 스트리밍을 켠 레벨에서만 묻는다.
TEST(TerrainProxyDetails_StreamingRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProxyDetailsScene scene(env);
    REQUIRE(scene.Open(env, 0));
    const ObjectHandle owner = scene.Owner(scene.tools.guid);
    REQUIRE(scene.Inspect({&owner, 1}));
    CHECK(scene.FindShown("newRegionsSpatiallyLoaded") == 0);

    World& world = scene.GetWorld();
    {
        auto scope = scene.Level().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(world.With<WorldSettings>(
            world.LevelWorldSettings(scene.tools.setup.level.levels->Level()),
            [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; }));
    }

    REQUIRE(scene.Inspect({}) && scene.Inspect({&owner, 1}));
    CHECK(scene.FindShown("newRegionsSpatiallyLoaded") != 0);
}

} // namespace rocks::test::terrain_editor::proxy_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
