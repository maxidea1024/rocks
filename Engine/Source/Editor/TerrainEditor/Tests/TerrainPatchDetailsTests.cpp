// 지형 패치의 Inspector 배치와 붙이기 화면의 시험이다(Docs/Design/Terrain 15.11절 TN15d2, TN15d3 —
// 에디터 데이터 빌드): 지형을 바꾼 뒤의 edit layer, layer 목록, 단추의 적용과 거절, 붙지 않은
// 패치의 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorView.h>
#include <Object/PropertyPath.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchLayerEntry.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/Button.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

#include "../Private/Panel/Patch/TerrainPatchActions.h"
#include "../Private/Panel/Patch/TerrainPatchDetails.h"
#include "../Private/Panel/Patch/TerrainPatchLayerChoices.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::patch_details_tests_file {

using namespace panel_support;
using editor::CommandHeader;
using editor::CommandStatus;
using editor::TransactionScope;

namespace {

// 지형 둘과 패치를 보이는 Inspector 하나를 더한 장면이다.
struct PatchDetailsScene : PanelScene {
    explicit PatchDetailsScene(AssetEnv& env) noexcept : PanelScene(env), layouts(env.allocator) {
    }

    ~PatchDetailsScene() {
        inspector.Reset();
        details.Reset();
    }

    bool Open(AssetEnv& env) noexcept {
        if (!Start(env) || !MakePanel()) {
            return false;
        }

        first = Owner(tools.guid);
        second = Owner(tools.AddTerrain());
        auto made = SharedPtr<TerrainPatchDetails>::TryMake(allocator, allocator,
                                                            tools.setup.service, notifications);
        auto view =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (first.IsNull() || second.IsNull() || !made || !view ||
            !made.Value()->Register(layouts) ||
            !view.Value()->Initialize({.editors = &editors, .layouts = &layouts})) {
            return false;
        }

        details = made.Value();
        inspector = view.Value();
        return Settle();
    }

    World& GetWorld() noexcept {
        return tools.setup.GetWorld();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    TerrainEditorPatchBindings& Bindings() noexcept {
        return tools.setup.service.Find(GetWorld())->PatchBindings();
    }

    ObjectHandle Owner(const Guid& terrain) noexcept {
        const TerrainInfo* info = PartsInfo(GetWorld(), terrain);
        return info != nullptr ? info->Owner() : ObjectHandle{};
    }

    // 지형에 이름이 name인 패치 layer를 기록 없이 만든다.
    Guid AddLayer(ObjectHandle terrain, StringView name) noexcept {
        auto scope = Level().BeginUnrecorded();
        auto interned = GetWorld().Objects().Names()->TryIntern(name);
        TerrainDiscardChangeSink sink;
        const TerrainSettings settings(TerrainAllocator());
        if (!scope || !interned) {
            return {};
        }

        auto made = CreateTerrainEditLayer(GetWorld(), terrain, ObjectTypeIdOf<TerrainPatchLayer>(),
                                           interned.Value(), settings, sink);
        CHECK(made);
        return made ? made.Value() : Guid{};
    }

    usize LayerCount(ObjectHandle terrain) noexcept {
        Array<TerrainPatchLayerEntry> layers(TerrainAllocator());
        CHECK(TerrainPatchBinding::ListLayers(GetWorld(), terrain, layers));
        return layers.Size();
    }

    // 텍스처 패치를 기록 없이 만들어 붙인다. terrain이 null이면 붙이지 않는다.
    ObjectHandle AddPatch(ObjectHandle terrain, const Guid& layer) noexcept {
        World& world = GetWorld();
        ObjectHandle patch;
        {
            auto scope = Level().BeginUnrecorded();
            SpawnParams params;
            params.level = tools.setup.level.levels->Level();
            auto actor = world.SpawnActor<Actor>(params);
            auto added = scope && actor ? world.AddComponent<TerrainTexturePatch>(actor.Value())
                                        : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
            if (!added) {
                return {};
            }

            patch = added.Value();
            if (!terrain.IsNull()) {
                auto ref = world.MakeEntityRef(TerrainAllocator(), terrain);
                CHECK(ref);
                CHECK(world.With<TerrainTexturePatch>(
                    patch, [&](TerrainTexturePatch& value) noexcept {
                        CHECK(ref && value.SetTerrain(ref.Value()));
                        CHECK(value.SetEditLayer(layer));
                    }));
            }
        }

        CHECK(Settle());
        return patch;
    }

    // 사람이 Inspector에서 하듯 patches의 지형을 바꾼다.
    bool ChooseTerrain(Span<const ObjectHandle> patches, ObjectHandle terrain) noexcept {
        World& world = GetWorld();
        editor::EditorLevelSession& levels = *tools.setup.level.levels;
        PropertyPathBuffer path;
        if (!ParsePropertyPath(world.Objects(), world.Access(), patches[0], "terrain", path)) {
            return false;
        }

        CommandHeader header;
        header.requestId = ++requests;
        header.document = levels.Document()->Id();
        header.expectedRevision = editor::AnyRevision;
        const auto result =
            levels.Commands().SetEntityReference(header, patches, path.View(), terrain, {});
        return result.status == CommandStatus::Success;
    }

    Guid LayerOf(ObjectHandle patch) noexcept {
        Guid layer{};
        CHECK(GetWorld().With<TerrainPatchComponent>(
            patch, [&](TerrainPatchComponent& value) noexcept { layer = value.EditLayer(); }));
        return layer;
    }

    ObjectHandle TerrainOf(ObjectHandle patch) noexcept {
        auto found = TerrainPatchBinding::FindTerrain(GetWorld(), patch);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    bool IsBound(ObjectHandle patch) noexcept {
        auto problem = TerrainPatchBinding::Check(GetWorld(), patch);
        return problem && problem.Value() == TerrainPatchProblem::None;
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

    // 필드의 도구 이름이나 단추 줄의 이름이 name인 줄의 key다. 없으면 0이다.
    uint64 FindUnder(uint64 parent, StringView name) noexcept {
        for (uint32 index = 0; index < Shown().ChildCount(parent); ++index) {
            const uint64 key = Shown().ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Shown().Describe(key, item) &&
                (item.internalName == name || item.persistId.EndsWith(name))) {
                return key;
            }

            if (const uint64 found = FindUnder(key, name)) {
                return found;
            }
        }

        return 0;
    }

    uint64 FindShown(StringView name) noexcept {
        for (uint32 index = 0; index < Shown().RootCount(); ++index) {
            if (const uint64 found = FindUnder(Shown().RootKey(index), name)) {
                return found;
            }
        }

        return 0;
    }

    // 줄의 값 칸이나 줄 전체다. 없으면 null이다.
    SharedPtr<ui::Element> ShownCell(StringView name) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = FindShown(name);
        if (key == 0 || !Shown().Describe(key, item)) {
            return {};
        }

        auto whole = Shown().MakeWholeRowElement(item, allocator);
        if (whole && whole.Value()) {
            return whole.Value();
        }

        auto made = Shown().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool PressRow(StringView name) noexcept {
        const SharedPtr<ui::Element> cell = ShownCell(name);
        auto* const button = Part<ui::Button>(cell);
        if (button == nullptr) {
            return false;
        }

        PressElement(*button);
        return Settle();
    }

    editor::EditorNotifications notifications;
    editor::InspectorClassLayouts layouts;
    SharedPtr<TerrainPatchDetails> details;
    SharedPtr<editor::InspectorView> inspector;
    ObjectHandle first{};
    ObjectHandle second{};
    uint64 requests = 0;
};

} // namespace

// 지형을 바꾸면 edit layer가 같은 편집에서 따라간다: 새 지형의 첫 패치 layer, 비우면 빈 값. undo
// 하나가 둘 다 되돌린다.
TEST(TerrainPatchDetails_LayerFollowsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchDetailsScene scene(env);
    REQUIRE(scene.Open(env));
    const Guid firstLayer = scene.AddLayer(scene.first, "First");
    const Guid otherLayer = scene.AddLayer(scene.first, "Other");
    const Guid secondLayer = scene.AddLayer(scene.second, "Second");
    REQUIRE(firstLayer != Guid{} && otherLayer != Guid{} && secondLayer != Guid{});
    const ObjectHandle patches[] = {scene.AddPatch(scene.first, otherLayer),
                                    scene.AddPatch(scene.first, firstLayer)};
    REQUIRE(scene.IsBound(patches[0]) && scene.IsBound(patches[1]));

    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.ChooseTerrain(patches, scene.second) && scene.Settle());
    CHECK(scene.Level().UndoCount() == undo + 1);
    for (const ObjectHandle patch : patches) {
        CHECK(scene.TerrainOf(patch) == scene.second && scene.LayerOf(patch) == secondLayer);
        CHECK(scene.IsBound(patch));
    }

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.TerrainOf(patches[0]) == scene.first && scene.LayerOf(patches[0]) == otherLayer);
    CHECK(scene.TerrainOf(patches[1]) == scene.first && scene.LayerOf(patches[1]) == firstLayer);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(scene.LayerOf(patches[0]) == secondLayer);

    // 첫 지형의 첫 패치 layer는 지형의 차례를 따른다.
    Array<TerrainPatchLayerEntry> layers(TerrainAllocator());
    REQUIRE(TerrainPatchBinding::ListLayers(scene.GetWorld(), scene.first, layers));
    REQUIRE(layers.Size() == 2);
    REQUIRE(scene.ChooseTerrain({patches, 1}, scene.first) && scene.Settle());
    CHECK(scene.LayerOf(patches[0]) == layers[0].guid && scene.IsBound(patches[0]));

    REQUIRE(scene.ChooseTerrain({patches, 1}, {}) && scene.Settle());
    CHECK(scene.LayerOf(patches[0]) == Guid{} && scene.TerrainOf(patches[0]).IsNull());
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.LayerOf(patches[0]) == layers[0].guid && scene.IsBound(patches[0]));
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 패치 layer가 없는 지형을 고르면 닫을 때 layer를 하나 만들어 모두 붙인다. undo 하나가 layer까지
// 되돌린다. 취소하면 만들지 않고, 다음 편집도 만들지 않는다.
TEST(TerrainPatchDetails_CreatesMissingLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchDetailsScene scene(env);
    REQUIRE(scene.Open(env));
    const Guid layer = scene.AddLayer(scene.first, "First");
    const ObjectHandle patches[] = {scene.AddPatch(scene.first, layer),
                                    scene.AddPatch(scene.first, layer)};
    REQUIRE(scene.LayerCount(scene.second) == 0);

    {
        TransactionScope scope(scene.Level(), "Cancelled");
        REQUIRE(scope.IsOpen() && scene.ChooseTerrain(patches, scene.second));
        CHECK(scene.LayerOf(patches[0]) == Guid{});
        CHECK(scene.tools.setup.Subsystem().PatchesWantingLayer().Size() == 2);
        REQUIRE(scope.Cancel());
    }

    REQUIRE(scene.Settle());
    CHECK(scene.tools.setup.Subsystem().PatchesWantingLayer().IsEmpty());
    CHECK(scene.LayerCount(scene.second) == 0 && scene.LayerOf(patches[0]) == layer);

    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.ChooseTerrain(patches, scene.second) && scene.Settle());
    CHECK(scene.Level().UndoCount() == undo + 1);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(scene.LayerCount(scene.second) == 1);
        CHECK(scene.IsBound(patches[0]) && scene.IsBound(patches[1]));
        CHECK(scene.LayerOf(patches[0]) == scene.LayerOf(patches[1]));
        REQUIRE(scene.Level().Undo() && scene.Settle());
        CHECK(scene.LayerCount(scene.second) == 0);
        CHECK(scene.LayerOf(patches[0]) == layer && scene.LayerOf(patches[1]) == layer);
        REQUIRE(scene.Level().Redo() && scene.Settle());
    }

    // 닫기 전에 다시 비우면 만들지 않는다.
    REQUIRE(scene.Level().Undo() && scene.Settle());
    {
        TransactionScope scope(scene.Level(), "Changed Back");
        REQUIRE(scope.IsOpen() && scene.ChooseTerrain(patches, scene.second));
        REQUIRE(scene.ChooseTerrain(patches, {}));
    }

    REQUIRE(scene.Settle());
    CHECK(scene.LayerCount(scene.second) == 0 && scene.LayerOf(patches[0]) == Guid{});
    CHECK(scene.tools.setup.EditorErrors() == 0);
}

// "Edit Layer"의 후보는 패치들이 함께 가리키는 지형의 패치 layer다. 지형이 다르면 후보가 없다.
TEST(TerrainPatchDetails_LayerChoices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchDetailsScene scene(env);
    REQUIRE(scene.Open(env));
    const Guid firstLayer = scene.AddLayer(scene.first, "Hills");
    REQUIRE(scene.AddLayer(scene.first, "Roads") != Guid{});
    const Guid secondLayer = scene.AddLayer(scene.second, "Second");
    const ObjectHandle patches[] = {scene.AddPatch(scene.first, firstLayer),
                                    scene.AddPatch(scene.second, secondLayer)};

    TerrainPatchLayerChoices choices;
    REQUIRE(choices.patches.TryPushBack(patches[0]));
    Array<String> options(TerrainAllocator());
    REQUIRE(choices.Read(scene.GetWorld(), options));
    REQUIRE(options.Size() == 2);
    String name(TerrainAllocator());
    bool hasHills = false;
    bool hasRoads = false;
    for (const String& option : options) {
        REQUIRE(choices.Describe(scene.GetWorld(), option.View(), name));
        hasHills = hasHills || name.View() == StringView("Hills");
        hasRoads = hasRoads || name.View() == StringView("Roads");
    }

    CHECK(hasHills && hasRoads);
    REQUIRE(choices.Describe(scene.GetWorld(), "00000000-0000-0001-0000-000000000002", name));
    CHECK(name.View() == StringView("Layer Not Found"));

    // Inspector의 칸에는 None이 더 있다.
    REQUIRE(scene.Inspect({patches, 1}));
    SharedPtr<ui::Element> cell = scene.ShownCell("editLayer");
    auto* combo = Part<ui::SearchableComboBox>(cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 3);

    REQUIRE(choices.patches.TryPushBack(patches[1]));
    options.Clear();
    REQUIRE(choices.Read(scene.GetWorld(), options));
    CHECK(options.IsEmpty());
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 단추는 undo 하나로 하고, 거절한 까닭을 글로 준다. 패치가 여럿이면 되는 것은 한다. 원 패치에는
// 단추가 없다.
TEST(TerrainPatchDetails_Buttons) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchDetailsScene scene(env);
    REQUIRE(scene.Open(env));
    World& world = scene.GetWorld();
    const Guid layer = scene.AddLayer(scene.first, "First");
    const ObjectHandle patches[] = {scene.AddPatch(scene.first, layer), scene.AddPatch({}, {})};
    const auto sourceOf = [&](ObjectHandle patch) noexcept {
        TerrainPatchSourceKind source = TerrainPatchSourceKind::None;
        CHECK(world.With<TerrainTexturePatch>(
            patch, [&](TerrainTexturePatch& value) noexcept { source = value.HeightSource(); }));
        return source;
    };

    REQUIRE(scene.Inspect({patches, 1}));
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.PressRow("/ReinitializeHeight"));
    CHECK(sourceOf(patches[0]) == TerrainPatchSourceKind::Internal);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Reinitialize Height"));
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(sourceOf(patches[0]) == TerrainPatchSourceKind::None);
    CHECK(scene.FindShown("/ReinitializeWeights") != 0 && scene.FindShown("/SnapToTerrain") != 0);

    // 붙지 않은 패치만 거절한다.
    TerrainPaintLayerSource& paint = scene.tools.setup.service.PaintLayers();
    TerrainPatchActionOutcome outcome = RunTerrainPatchAction(
        world, scene.Level(), paint, TerrainPatchAction::ReinitializeHeight, patches);
    CHECK(outcome.applied == 1 && outcome.refused == 1 && outcome.failure == ErrorCode::None);
    CHECK(outcome.firstRefusal == TerrainTexturePatchRefusal::NotBound);
    CHECK(PanelShowsAs(TerrainPatchActionMessage(TerrainPatchAction::ReinitializeHeight, outcome),
                       "Reinitialize Height did not change 1 of 2 patches. The patch is not "
                       "assigned to a terrain and a patch edit layer."));
    CHECK(sourceOf(patches[0]) == TerrainPatchSourceKind::Internal);
    CHECK(sourceOf(patches[1]) == TerrainPatchSourceKind::None);
    CHECK(scene.Level().UndoCount() == undo + 1);

    // 모두 거절하면 undo가 생기지 않는다.
    outcome = RunTerrainPatchAction(world, scene.Level(), paint, TerrainPatchAction::SnapToTerrain,
                                    {patches + 1, 1});
    CHECK(outcome.applied == 0 && outcome.refused == 1);
    CHECK(PanelShowsAs(TerrainPatchActionMessage(TerrainPatchAction::SnapToTerrain, outcome),
                       "Snap To Terrain did not change the patch. The patch is not assigned to a "
                       "terrain and a patch edit layer."));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(!TerrainPatchActionMessage(TerrainPatchAction::SnapToTerrain, {.applied = 1}).IsValid());

    // 이 지형에는 칠 layer가 없어 담을 weight도 없다.
    outcome = RunTerrainPatchAction(world, scene.Level(), paint,
                                    TerrainPatchAction::ReinitializeWeights, {patches, 1});
    CHECK(outcome.applied == 0 && outcome.refused == 1);
    CHECK(outcome.firstRefusal == TerrainTexturePatchRefusal::NothingToStore);
    CHECK(PanelShowsAs(TerrainPatchActionMessage(TerrainPatchAction::ReinitializeWeights, outcome),
                       "Reinitialize Weights did not change the patch. The terrain has no paint "
                       "layer whose weight patch uses internal data."));
    CHECK(scene.Level().UndoCount() == undo + 1);

    // 없는 패치는 실패다. 앞에 한 것도 되돌린다.
    REQUIRE(scene.Level().Undo() && scene.Settle());
    REQUIRE(sourceOf(patches[0]) == TerrainPatchSourceKind::None);
    const ObjectHandle broken[] = {patches[0], ObjectHandle{}};
    outcome = RunTerrainPatchAction(world, scene.Level(), paint,
                                    TerrainPatchAction::ReinitializeHeight, broken);
    CHECK(outcome.failure != ErrorCode::None && outcome.applied == 0 && !outcome.isPartlyChanged);
    CHECK(PanelShowsAs(TerrainPatchActionMessage(TerrainPatchAction::ReinitializeHeight, outcome),
                       "Reinitialize Height failed. The patches were not changed."));
    CHECK(scene.Level().UndoCount() == undo);
    CHECK(sourceOf(patches[0]) == TerrainPatchSourceKind::None);
    outcome.isPartlyChanged = true;
    CHECK(PanelShowsAs(TerrainPatchActionMessage(TerrainPatchAction::ReinitializeHeight, outcome),
                       "Reinitialize Height failed and could not be undone. Some patches may have "
                       "changed."));
}

// 붙지 않은 패치가 있으면 모드의 패널이 수와 단추를 보인다. 단추는 undo 하나로 모두 붙인다.
TEST(TerrainPatchDetails_PanelNotice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PatchDetailsScene scene(env);
    REQUIRE(scene.Open(env));
    const auto isShown = [&]() noexcept {
        REQUIRE(scene.Update());
        CHECK(scene.panel->PatchNotice()->Parent() != nullptr);
        const bool isVisible =
            scene.panel->PatchNotice()->Parent()->GetVisibility() == ui::Visibility::Visible;
        CHECK(isVisible == (scene.Bindings().UnassignedCount() != 0));
    };

    isShown();
    CHECK(scene.Bindings().UnassignedCount() == 0);
    const ObjectHandle patches[] = {scene.AddPatch({}, {}), scene.AddPatch({}, {})};
    scene.modes.RequestUpdate();
    isShown();
    CHECK(scene.Bindings().UnassignedCount() == 2);
    CHECK(scene.panel->PatchNotice()->Message() ==
          StringView("2 terrain patches are not assigned to an edit layer. They do not change the "
                     "terrain."));

    // 다른 Transaction이 열린 동안에는 붙이지 못한다. 알림이 그것을 말한다.
    const usize undo = scene.Level().UndoCount();
    {
        TransactionScope scope(scene.Level(), "Other");
        REQUIRE(scope.IsOpen());
        PressElement(*scene.panel->FixPatchesButton());
        REQUIRE(scope.Cancel());
    }

    isShown();
    CHECK(scene.Bindings().UnassignedCount() == 2 && scene.Level().UndoCount() == undo);
    CHECK(scene.panel->PatchNotice()->Message() ==
          StringView("2 terrain patches could not be assigned to an edit layer. The Output Log has "
                     "the details."));

    PressElement(*scene.panel->FixPatchesButton());
    isShown();
    CHECK(scene.Bindings().UnassignedCount() == 0);
    CHECK(scene.IsBound(patches[0]) && scene.IsBound(patches[1]));
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Level().Undo());
    isShown();
    CHECK(scene.Bindings().UnassignedCount() == 2);
}

} // namespace rocks::test::terrain_editor::patch_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
