// New 도구의 칠 layer 줄의 시험이다(Docs/Design/Terrain 8.10.6절 TN8e3 — 에디터 데이터 빌드):
// 머티리얼을 따르는 줄, layer info 넣기와 만들기와 자동으로 채우기, 함께 가져올 weight 파일과 두
// 가지 뜻, 읽는 동안의 변경, 패널의 줄.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Localization/Text.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <TerrainEditor/Tools/TerrainNewLayerChange.h>
#include <TerrainEditor/Tools/TerrainNewLayerValues.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/World/TerrainAlphamapType.generated.h>
#include <TerrainTools/World/TerrainAlphamapType.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NoticeKind.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/Layers/TerrainAutoFillOptions.h"
#include "../Private/Layers/TerrainNewLayer.h"
#include "../Private/Layers/TerrainNewLayerEditing.h"
#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Panel/Layers/TerrainLayerThumbnail.h"
#include "../Private/Panel/TerrainFileDialog.h"
#include "TerrainGatedWeightFormat.h"
#include "TerrainHoleMaterialTestSupport.h"
#include "TerrainLayerTransferTestSupport.h"

namespace rocks::test::terrain_editor::new_layers_tests_file {

using namespace hole_material_support;
using namespace layer_transfer_support;

namespace {

// TerrainToolSettings::material과 alphamapType의 id다(TerrainEditor.rocksids.json).
constexpr Guid NewLayersMaterialField{0x9f2a4eab07d64318ull, 0xbdd688a3bc6f3349ull};
constexpr Guid NewLayersAlphamapField{0xf2e5e6869225430full, 0xab200258e38bae25ull};
// 새 지형의 크기인 파일이다(7 quad, 2 × 1 component).
constexpr TerrainFileSize NewLayersExtent{.width = 15, .height = 8};
constexpr TerrainSizing NewLayersSizing{
    .subsectionSizeQuads = 7, .numSubsections = 1, .componentCountX = 2, .componentCountY = 1};
constexpr StringView NewLayersInfoFolder = "/Game/Maps/Main_sharedassets/";

// 지형이 있는 레벨에서 New 도구를 켜고, 칠 layer가 풀과 바위인 머티리얼을 고른 장면이다. 두 번째
// 머티리얼(HoleSolidId)의 칠 layer는 풀과 이끼다.
struct NewLayersScene : LayerTransferScene {
    using LayerTransferScene::LayerTransferScene;

    bool StartNew(AssetEnv& env) noexcept {
        assets.assets = &Session();
        return folder.created && StartLayers(env) &&
               MakeHoleMaterial(tools.setup, HoleMaskedPath, HoleMaskedId, true) &&
               AddLayerNode(HoleMaskedId, 1, "Grass") && AddLayerNode(HoleMaskedId, 2, "Rock") &&
               MakeHoleMaterial(tools.setup, HoleSolidPath, HoleSolidId, false) &&
               AddLayerNode(HoleSolidId, 1, "Grass") && AddLayerNode(HoleSolidId, 2, "Moss") &&
               Mode()->SetTool(TerrainToolKind::New) && Settle() &&
               Mode()->Settings().SetSizing(NewLayersSizing, "Test").IsOk() &&
               SetMaterial(HoleMaskedId);
    }

    // 새 지형의 높이 파일까지 고른다.
    bool StartImport(AssetEnv& env) noexcept {
        if (!StartNew(env) || !WriteImage("Peak.png", Pattern(NewLayersExtent))) {
            return false;
        }

        Mode()->SetImporting(true);
        return Choose("Peak.png");
    }

    TerrainNewLayerEditing& New() noexcept {
        return Mode()->NewLayers();
    }

    bool SetMaterial(const AssetId& material) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::SoftObjectReference;
        value.guid = material.value;
        return SetField(NewLayersMaterialField, value) && Settle();
    }

    bool SetAlphamap(TerrainAlphamapType type) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainAlphamapType>::Id();
        value.signedInteger = static_cast<int64>(type);
        return SetField(NewLayersAlphamapField, value);
    }

    // 이름을 보지 않고 layer info를 정한다. 문서의 것은 그대로 쓰인다.
    bool SetInfo(StringView layer, const AssetId& layerInfo) noexcept {
        const TerrainNewLayerChange change{.layer = layer, .values = {.layerInfo = layerInfo}};
        return Mode()
            ->Settings()
            .SetNewLayers(Span<const TerrainNewLayerChange>(&change, 1), "Test")
            .IsOk();
    }

    // 줄의 이름이 names와 같은 차례인지다.
    bool HasNames(Span<const StringView> names) noexcept {
        Array<TerrainNewLayer> rows(TerrainAllocator());
        if (!New().Collect(rows) || rows.Size() != names.Size()) {
            return false;
        }

        for (usize index = 0; index < names.Size(); ++index) {
            if (!(rows[index].text.View() == names[index])) {
                return false;
            }
        }

        return true;
    }

    // layer 줄의 값이다. 줄이 없으면 실패로 적는다.
    TerrainNewLayer Row(StringView layer) noexcept {
        Array<TerrainNewLayer> rows(TerrainAllocator());
        CHECK(New().Collect(rows));
        for (TerrainNewLayer& row : rows) {
            if (row.text.View() == layer) {
                return Move(row);
            }
        }

        CHECK(false);
        return {};
    }

    bool ShowsNewNotice(ui::NoticeKind kind, const Text& expected) noexcept {
        const Optional<TerrainEditNotice> notice = Mode()->NewNotice();
        return notice && notice->kind == kind && IsSameText(notice->message, expected);
    }

    void ChooseFile(StringView layer, StringView name) noexcept {
        Mode()->ChooseLayerFile(layer, folder.Path(name));
        FinishImport();
    }

    // 단추를 누르고 다 읽을 때까지 기다린다.
    void Create() noexcept {
        Mode()->CreateNewTerrain();
        FinishImport();
    }

    usize TerrainCount() noexcept {
        return tools.setup.Subsystem().InfoCount();
    }

    // 방금 만든 지형이다.
    const TerrainInfo& Made() noexcept {
        const TerrainInfo* info = PartsInfo(tools.setup.GetWorld(), Mode()->TerrainGuid());
        CHECK(info != nullptr);
        return *info;
    }

    // 방금 만든 지형의 처음 edit layer에서 읽은 weight다.
    TerrainWeightImage MadeWeights(const AssetId& layerInfo) noexcept {
        World& world = tools.setup.GetWorld();
        ObjectHandle layer{};
        CHECK(world.With<Terrain>(Made().Owner(), [&](Terrain& owner) noexcept {
            CHECK(owner.editLayers.Size() == 1);
            layer = owner.editLayers[0];
        }));
        Guid guid;
        CHECK(world.With<TerrainEditLayer>(
            layer, [&](TerrainEditLayer& value) noexcept { guid = value.guid; }));
        TerrainWeightImage image;
        CHECK(ReadTerrainLayerWeights(world, Mode()->TerrainGuid(), guid, layerInfo, image));
        return image;
    }

    static TerrainWeightImage Filled(uint8 weight) noexcept {
        TerrainWeightImage image = Weights(NewLayersExtent, 0);
        for (uint8& value : image.values) {
            value = weight;
        }

        return image;
    }
};

// type의 뜻으로 풀과 바위의 파일을 함께 넣은 지형을 만든다. 바위가 위 layer다.
void CheckNewLayersImport(TerrainAlphamapType type, uint8 expectedGrass) noexcept {
    constexpr uint8 GrassWeight = 100;
    constexpr uint8 RockWeight = 51; // 255의 1/5
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.SetAlphamap(type));
    REQUIRE(scene.WriteWeights("Grass.png", NewLayersScene::Filled(GrassWeight)) &&
            scene.WriteWeights("Rock.r8", NewLayersScene::Filled(RockWeight)));
    REQUIRE(scene.SetInfo("Grass", OpsGrass) && scene.SetInfo("Rock", OpsRock));
    scene.ChooseFile("Grass", "Grass.png");
    scene.ChooseFile("Rock", "Rock.r8");
    REQUIRE(mode.CanCreateNewTerrain());
    const usize undo = scene.Level().UndoCount();
    scene.Create();
    REQUIRE(scene.TerrainCount() == 2 && mode.Tool() == TerrainToolKind::Sculpt);
    CHECK(!mode.NewNotice() && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Creating and Importing New Terrain"));
    REQUIRE(scene.Made().LayerCount() == 2);
    CHECK(scene.Made().LayerAt(0).layerInfo == OpsGrass);
    CHECK(scene.Made().LayerAt(1).layerInfo == OpsRock);
    CHECK(NewLayersScene::IsSameWeights(scene.MadeWeights(OpsGrass),
                                        NewLayersScene::Filled(expectedGrass)));
    CHECK(NewLayersScene::IsSameWeights(scene.MadeWeights(OpsRock),
                                        NewLayersScene::Filled(RockWeight)));

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.TerrainCount() == 1);
}

} // namespace

// 줄은 고른 머티리얼의 칠 layer다. 값은 이름에 남아 머티리얼을 바꾸었다 돌아와도 그대로다.
TEST(TerrainNewLayers_FollowMaterial) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartNew(env));
    // 구멍 노드는 줄이 아니다.
    CHECK(scene.HasNames({{"Grass", "Rock"}}));
    REQUIRE(scene.SetInfo("Grass", OpsGrass) && scene.SetInfo("Rock", OpsRock));
    REQUIRE(scene.SetMaterial(HoleSolidId));
    CHECK(scene.HasNames({{"Grass", "Moss"}}));
    CHECK(scene.Row("Grass").layerInfo == OpsGrass && scene.Row("Moss").layerInfo.IsNull());
    REQUIRE(scene.SetMaterial({}));
    CHECK(scene.HasNames({}));
    REQUIRE(scene.SetMaterial(HoleMaskedId));
    CHECK(scene.Row("Rock").layerInfo == OpsRock);

    // 지워진 에셋은 정하지 않은 것과 같다.
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.Session().Delete(ServiceRockPath, editor::AssetDeleteMode::Force, report));
    CHECK(scene.Row("Rock").layerInfo.IsNull() && scene.New().HasValue("Rock"));
    CHECK(scene.New().Reset("Rock") && !scene.New().HasValue("Rock"));
}

// 이름이 맞는 에셋만 넣고, 다른 줄이 쓰는 에셋은 거부한다.
TEST(TerrainNewLayers_AssignsInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainNewLayerEditing& layers = scene.New();
    const usize undo = scene.Settings().UndoCount();
    const AssetId grass = layers.CreateLayerInfoAt("Grass", "/Game/Layers/Meadow");
    REQUIRE(!grass.IsNull());
    CHECK(scene.PathOf(grass) == "/Game/Layers/Meadow" && !layers.Notice());
    CHECK(scene.Row("Grass").layerInfo == grass && scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Creating New Terrain Layer"));
    // 이미 있으면 만들지 않는다.
    CHECK(layers.CreateLayerInfoAt("Grass", "/Game/Layers/Other").IsNull());
    REQUIRE(layers.Notice());
    CHECK(layers.Notice()->kind == ui::NoticeKind::Error);
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Error, TerrainLayerInfoFailedText()));

    CHECK(layers.CanAssign("grass", grass) && !layers.CanAssign("Rock", grass));
    CHECK(!layers.Assign("Rock", grass));
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, TerrainLayerInfoMismatchText()));
    CHECK(layers.Assign("Grass", {}) && !scene.Mode()->NewNotice());
    CHECK(scene.Row("Grass").layerInfo.IsNull());
    CHECK(layers.Assign("Grass", grass) && !layers.Assign("Grass", grass));

    REQUIRE(layers.Assign("Grass", {}) && scene.SetInfo("Rock", grass));
    CHECK(!layers.Assign("Grass", grass));
    CHECK(scene.ShowsNewNotice(
        ui::NoticeKind::Warning,
        TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse)));

    // 설정에 다른 편집이 열려 있으면 에셋도 만들지 않는다.
    {
        editor::TransactionScope drag(scene.Settings(), "Drag");
        CHECK(layers.CreateLayerInfoAt("Grass", "/Game/Layers/Late").IsNull());
        CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, TerrainLayerBusyText()));
    }

    editor::AssetOperationReport report(env.allocator);
    auto isFree = scene.Session().IsPathAvailable("/Game/Layers/Late", report);
    CHECK(isFree && isFree.Value());
}

// 빈 줄만 채운다. 고르면 없는 것을 만들고, undo는 하나다.
TEST(TerrainNewLayers_AutoFill) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainNewLayerEditing& layers = scene.New();
    const usize undo = scene.Settings().UndoCount();
    CHECK(!layers.AutoFill(false) && scene.Settings().UndoCount() == undo);
    REQUIRE(layers.Notice());
    CHECK(layers.Notice()->kind == ui::NoticeKind::Info);

    REQUIRE(scene.SetInfo("Grass", OpsGrass));
    CHECK(layers.AutoFill(true) && !layers.Notice());
    CHECK(scene.Settings().UndoCount() == undo + 2);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Auto-Fill Target Layer Assets"));
    const AssetId rock = scene.Row("Rock").layerInfo;
    CHECK(scene.Row("Grass").layerInfo == OpsGrass && !rock.IsNull());
    CHECK(scene.PathOf(rock).StartsWith(NewLayersInfoFolder));
    CHECK(!layers.AutoFill(true));
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Info, TerrainAutoFillAssignedText()));

    // undo는 줄만 되돌린다. 만든 에셋은 남고, 다시 채우면 그것을 찾는다.
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Row("Rock").layerInfo.IsNull());
    CHECK(layers.AutoFill(false) && scene.Row("Rock").layerInfo == rock);
}

TEST(TerrainNewLayers_ImportsAdditive) {
    CheckNewLayersImport(TerrainAlphamapType::Additive, 100);
}

// 바위가 1/5을 차지하고 남은 자리의 비율이다.
TEST(TerrainNewLayers_ImportsLayered) {
    CheckNewLayersImport(TerrainAlphamapType::Layered, 80);
}

// 파일이 있으면 layer info가 있어야 하고 높이와 크기가 같아야 한다. 파일이 없는 줄은 칠 없이
// 들어간다.
TEST(TerrainNewLayers_ChecksFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    const Name grass = scene.PaintName("Grass");
    REQUIRE(scene.WriteWeights("Grass.png", NewLayersScene::Filled(LayerTestWeight)) &&
            scene.WriteWeights("Small.png", LayerTransferScene::Weights(TransferTestSmall, 1)));
    REQUIRE(mode.CanCreateNewTerrain());
    scene.ChooseFile("Grass", "Grass.png");
    CHECK(!mode.CanCreateNewTerrain());
    CHECK(NewLayersScene::IsSameText(mode.LayerFileError(grass), TerrainNewLayerFileNoInfoText()));
    scene.Create();
    CHECK(scene.TerrainCount() == 1);

    // 파일을 남긴 채 layer info만 정한다.
    REQUIRE(!scene.New().CreateLayerInfoAt("Grass", "/Game/Layers/Grass").IsNull());
    scene.FinishImport();
    CHECK(mode.LayerFileError(grass).IsEmpty() && mode.CanCreateNewTerrain());
    scene.ChooseFile("Grass", "Small.png");
    CHECK(!mode.CanCreateNewTerrain());
    CHECK(NewLayersScene::IsSameText(
        mode.LayerFileError(grass), TerrainImportMismatchText(TransferTestSmall, NewLayersExtent)));
    scene.ChooseFile("Grass", "Missing.png");
    CHECK(!mode.CanCreateNewTerrain() && !mode.LayerFileError(grass).IsEmpty());

    // undo는 고른 파일을 되돌리고 다시 연다.
    REQUIRE(scene.Settings().Undo() && scene.Settings().Undo());
    scene.FinishImport();
    REQUIRE(mode.CanCreateNewTerrain());
    const AssetId info = scene.Row("Grass").layerInfo;
    scene.Create();
    REQUIRE(scene.TerrainCount() == 2 && scene.Made().LayerCount() == 2);
    CHECK(scene.Made().FindLayer(grass)->layerInfo == info);
    CHECK(scene.Made().FindLayer(scene.PaintName("Rock"))->layerInfo.IsNull());
    CHECK(NewLayersScene::IsSameWeights(scene.MadeWeights(info),
                                        NewLayersScene::Filled(LayerTestWeight)));
}

// 새로 만들 때는 고른 파일을 쓰지 않는다. layer info는 들어간다.
TEST(TerrainNewLayers_FlatIgnoresFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.SetInfo("Grass", OpsGrass));
    scene.ChooseFile("Grass", "Missing.png");
    scene.ChooseFile("Rock", "Missing.png");
    CHECK(!mode.CanCreateNewTerrain());
    mode.SetImporting(false);
    CHECK(mode.LayerFileError(scene.PaintName("Grass")).IsEmpty());
    REQUIRE(mode.CanCreateNewTerrain());
    scene.Create();
    REQUIRE(scene.TerrainCount() == 2 && scene.Made().LayerCount() == 2);
    CHECK(scene.Made().LayerAt(0).layerInfo == OpsGrass);
    CHECK(NewLayersScene::IsSameWeights(scene.MadeWeights(OpsGrass), NewLayersScene::Filled(0)));
}

// 읽는 동안 줄이 바뀌면 만들지 않고 알린다.
TEST(TerrainNewLayers_ChangesWhileReading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    const OpenWeightGateOnExit guard{proceed};
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format = SharedPtr<GatedWeightFormat>::TryMake(env.allocator, arrived, proceed,
                                                        NewLayersExtent, LayerTestWeight);
    REQUIRE(format && formats.AddWeight(format.Value()));
    REQUIRE(scene.SetInfo("Grass", OpsGrass));
    scene.ChooseFile("Grass", "Slow.hold");
    REQUIRE(mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    arrived.Wait();
    CHECK(mode.NeedsTick() && !mode.CanCreateNewTerrain());
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Info, TerrainReadingText()));
    REQUIRE(scene.New().Assign("Grass", {}));
    proceed.Open();
    scene.FinishImport();
    CHECK(scene.TerrainCount() == 1);
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, TerrainImportChangedText()));

    REQUIRE(scene.Settings().Undo());
    scene.FinishImport();
    scene.ChooseFile("Grass", "Bad.hold");
    REQUIRE(mode.CanCreateNewTerrain());
    scene.Create();
    CHECK(scene.TerrainCount() == 1);
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Error, Text::FromValue(GatedWeightFormat::Problem)));

    formats.RemoveWeight(*format.Value());
}

// 두 줄이 같은 에셋이면 만들지 않는다. 자동으로 채우기도 다른 줄의 에셋은 넣지 않는다.
TEST(TerrainNewLayers_RefusesSharedInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    const Text inUse = TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse);
    REQUIRE(scene.SetInfo("Grass", OpsGrass) && scene.SetInfo("Rock", OpsGrass));
    REQUIRE(mode.CanCreateNewTerrain());
    const usize undo = scene.Level().UndoCount();
    scene.Create();
    CHECK(scene.TerrainCount() == 1 && scene.Level().UndoCount() == undo);
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, inUse));

    // 새 명령은 앞의 까닭을 지운다.
    REQUIRE(scene.New().Reset("Rock") && !mode.NewNotice());
    REQUIRE(scene.New().Reset("Grass"));
    const AssetId rock = scene.New().CreateLayerInfoAt("Rock", "/Game/Maps/Main_sharedassets/Rock");
    REQUIRE(!rock.IsNull() && scene.New().Assign("Rock", {}) && scene.SetInfo("Grass", rock));
    CHECK(!scene.New().AutoFill(false) && scene.Row("Rock").layerInfo.IsNull());
    CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, TerrainAutoFillPartialText()));
}

// 파일이 없는 줄과 새 지형의 다른 값도 누른 때와 같아야 한다. 높이 파일을 새로 고르면 앞 명령의
// 알림을 지운다.
TEST(TerrainNewLayers_StopsOnChangedPlan) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteWeights("Grass.png", NewLayersScene::Filled(LayerTestWeight)));
    REQUIRE(scene.SetInfo("Grass", OpsGrass));
    scene.ChooseFile("Grass", "Grass.png");
    const auto stopsOn = [&](auto&& change) noexcept {
        REQUIRE(mode.CanCreateNewTerrain());
        // 읽은 것은 다음 프레임에 받으므로 change는 늘 읽는 동안이다.
        mode.CreateNewTerrain();
        change();
        scene.FinishImport();
        CHECK(scene.TerrainCount() == 1);
        CHECK(scene.ShowsNewNotice(ui::NoticeKind::Warning, TerrainImportChangedText()));
    };
    stopsOn([&]() noexcept { CHECK(scene.SetInfo("Rock", OpsRock)); });
    stopsOn([&]() noexcept { CHECK(scene.SetAlphamap(TerrainAlphamapType::Layered)); });
    stopsOn([&]() noexcept {
        TerrainSizing sizing = NewLayersSizing;
        sizing.componentCountY = 2;
        CHECK(mode.Settings().SetSizing(sizing, "Test"));
    });

    CHECK(!scene.New().AutoFill(false) && mode.NewNotice());
    REQUIRE(scene.Choose("Peak.png"));
    CHECK(!mode.NewNotice());
    scene.Create();
    CHECK(scene.TerrainCount() == 2);
}

// 머티리얼에 칠 layer가 생기면 남아 있던 파일을 연다.
TEST(TerrainNewLayers_OpensAddedLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartImport(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteWeights("Snow.png", NewLayersScene::Filled(LayerTestWeight)));
    const String path = [&]() noexcept {
        String text(TerrainAllocator());
        CHECK(text.TryAssign(scene.folder.Path("Snow.png")));
        return text;
    }();
    const TerrainNewLayerChange snow{.layer = "Snow",
                                     .values = {.layerInfo = OpsGrass, .file = path.View()}};
    REQUIRE(mode.Settings().SetNewLayers(Span<const TerrainNewLayerChange>(&snow, 1), "Test"));
    scene.FinishImport();
    REQUIRE(mode.CanCreateNewTerrain() && !mode.NeedsTick());

    REQUIRE(scene.AddLayerNode(HoleMaskedId, 3, "Snow"));
    const AssetId material = HoleMaskedId;
    scene.tools.setup.services.NotifyPackagesChanged(Span<const AssetId>(&material, 1));
    CHECK(mode.NeedsTick());
    scene.FinishImport();
    CHECK(scene.HasNames({{"Grass", "Rock", "Snow"}}));
    REQUIRE(mode.CanCreateNewTerrain());
    scene.Create();
    REQUIRE(scene.TerrainCount() == 2);
    CHECK(NewLayersScene::IsSameWeights(scene.MadeWeights(OpsGrass),
                                        NewLayersScene::Filled(LayerTestWeight)));
}

// 패널의 줄이다: 머티리얼과 만드는 방식을 따르고, 칸은 모드의 명령을 부른다.
TEST(TerrainNewLayers_PanelRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewLayersScene scene(env);
    REQUIRE(scene.StartNew(env) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    CHECK(scene.HasRows(
        {{"Source", "material", "layerInfoFolder", "NewLayers", "NewLayer0", "NewLayer1",
          "location", "rotation", "Scale", "SectionSize", "SectionsPerComponent",
          "NumberOfComponents", "OverallResolution", "TotalComponents", "Actions"}}));
    {
        // 새로 만들 때는 파일 칸이 없다.
        const SharedPtr<ui::Element> cell = scene.MakeCell("NewLayer0");
        CHECK(Part<ui::EditableTextBox>(cell) == nullptr);
    }

    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("NewLayer1"), item));
    auto name = scene.Rows().MakeNameElement(item, env.allocator);
    REQUIRE(name);
    auto* label = Part<ui::TextLabel>(name.Value());
    REQUIRE(label != nullptr && Part<TerrainLayerThumbnail>(name.Value()) != nullptr);
    CHECK(label->GetText() == "Rock" && !item.customResetVisible);

    // Auto-Fill 단추는 폴더를 보이고 묻는다.
    const SharedPtr<ui::Element> heading = scene.MakeCell("NewLayers");
    auto* fill = Part<ui::Button>(heading);
    REQUIRE(fill != nullptr && fill->IsEnabled());
    PressElement(*fill);
    REQUIRE(scene.layerQuestion.newFillCount == 1 && scene.layerQuestion.fillCount == 0);
    scene.layerQuestion.fill.Execute(TerrainAutoFillOptions{.createsMissing = true});
    REQUIRE(scene.Update());
    CHECK(!scene.Row("Rock").layerInfo.IsNull());
    REQUIRE(scene.Rows().Describe(scene.RowKey("NewLayer1"), item));
    CHECK(item.customResetVisible);
    scene.Rows().OnResetToDefault(scene.RowKey("NewLayer1"));
    REQUIRE(scene.Update());
    CHECK(scene.Row("Rock").layerInfo.IsNull());

    // 가져올 때는 뜻과 파일 칸이 생긴다.
    REQUIRE(scene.WriteWeights("Rock.png", NewLayersScene::Filled(LayerTestWeight)));
    mode.SetImporting(true);
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("alphamapType") != 0);
    const SharedPtr<ui::Element> cell = scene.MakeCell("NewLayer1");
    auto* box = Part<ui::EditableTextBox>(cell);
    REQUIRE(box != nullptr && !box->HasError());
    box->Editor().OnFocusReceived(PanelTestUser);
    REQUIRE(box->Editor().SetText(scene.folder.Path("Rock.png")));
    box->Editor().OnFocusLost(PanelTestUser);
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(scene.Row("Rock").file.View() == scene.folder.Path("Rock.png"));
    CHECK(box->HasError());
    REQUIRE(scene.New().AutoFill(true) && scene.Update());
    CHECK(!box->HasError());

    // 창에서 고른 파일은 누른 줄의 것이다.
    ui::Button* browse = nullptr;
    for (usize index = 0; ui::Button* found = Part<ui::Button>(cell, index); ++index) {
        browse = found;
    }

    REQUIRE(browse != nullptr && scene.panel->LayerFileDialog() != nullptr);
    PressElement(*browse);
    scene.panel->LayerFileDialog()->TakeFile(scene.folder.Path("Other.png"));
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(scene.Row("Rock").file.View() == scene.folder.Path("Other.png"));
    CHECK(scene.Row("Grass").file.IsEmpty() && box->HasError());

    // 머티리얼이 없으면 안내만 있다.
    REQUIRE(scene.SetMaterial({}) && scene.Update());
    CHECK(scene.RowKey("NewLayer0") == 0 && scene.RowKey("NewLayersHint") != 0);
    const SharedPtr<ui::Element> empty = scene.MakeCell("NewLayers");
    REQUIRE(Part<ui::Button>(empty) != nullptr);
    CHECK(!Part<ui::Button>(empty)->IsEnabled());
}

} // namespace rocks::test::terrain_editor::new_layers_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
