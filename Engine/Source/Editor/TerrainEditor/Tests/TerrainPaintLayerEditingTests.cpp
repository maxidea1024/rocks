// 칠 layer 목록의 명령과 layer info 에셋의 시험이다(Docs/Design/Terrain 8.10.4절 — 에디터 데이터
// 빌드): 폴더와 이름의 규칙, 에셋 만들기(새 에셋과 사본)와 찾기, 명령마다 undo 하나, 거부한 까닭,
// 자동으로 채우기, 머티리얼에서 만들기, 편집을 막은 동안.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Material/Material.generated.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "../Private/Layers/TerrainLayerInfoAssets.h"
#include "../Private/Layers/TerrainLayerInfoNames.h"
#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "../Private/Tools/TerrainLayerInfoFolder.h"
#include "TerrainHoleMaterialTestSupport.h"

namespace rocks::test::terrain_editor::paint_layer_editing_tests_file {

using namespace hole_material_support;
using namespace sculpt_mode_support;
using editor_level_session_test::MainLevelPath;

namespace {

// 시험 레벨(MainLevelPath) 옆의 공유 에셋 폴더다.
constexpr StringView LayersFolder = "/Game/Maps/Main_sharedassets";
constexpr StringView LayersBareInfoPath = "/Game/Maps/Main_sharedassets/Bare_LayerInfo";
constexpr StringView LayersOtherFolder = "/Game/Layers";
constexpr StringView LayersOtherMaterialPath = "/Game/Materials/Other";
constexpr AssetId LayersOtherMaterialId{Guid{0x6c61796572656431ull, 1}};
constexpr usize LayersTextBytes = 256;

// layer info를 만들고 찾는 에셋 세션이 있는 편집 모드다. 지형의 칠 layer는 풀과 바위, layer info가
// 없는 "Bare"다.
struct LayersScene : SculptModeScene {
    explicit LayersScene(AssetEnv& env) noexcept : SculptModeScene(env), tokens(env.allocator) {
        tools.withPaintLayers = true;
        tools.withBareLayer = true;
        tools.setup.level.extraTypes = &RegisterHoleTypes;
        services.assets = &Session();
    }

    bool StartLayers(AssetEnv& env) noexcept {
        return Start(env) &&
               RegisterTerrainLayerInfoTags(tools.setup.level.base.hooks, tokens).IsOk() &&
               tools.setup.MakeLayerInfo(ServiceGrassPath, OpsGrass,
                                         TerrainLayerBlendMethod::FinalWeightBlending) &&
               tools.setup.MakeLayerInfo(ServiceRockPath, OpsRock,
                                         TerrainLayerBlendMethod::PremultipliedAlphaBlending) &&
               Mode()->SetToolMode(TerrainToolMode::Paint) && Settle();
    }

    editor::EditorAssetSession& Session() noexcept {
        return tools.setup.level.base.session;
    }

    TerrainPaintLayerEditing& Layers() noexcept {
        return Mode()->PaintLayers();
    }

    Name Layer(StringView name) noexcept {
        auto found = tools.setup.GetWorld().Objects().Names()->TryIntern(name);
        CHECK(found);
        return found ? found.Value() : Name{};
    }

    const TerrainInfo& Info() noexcept {
        return *tools.target->Info();
    }

    // name layer의 layer info다. 목록에 없으면 실패로 적는다.
    AssetId InfoOf(StringView name) noexcept {
        const TerrainInfoLayer* layer = Info().FindLayer(Layer(name));
        CHECK(layer != nullptr);
        return layer != nullptr ? layer->layerInfo : AssetId{};
    }

    bool HasLayer(StringView name) noexcept {
        return Info().FindLayer(Layer(name)) != nullptr;
    }

    // 색인에 있는 id의 경로다.
    StringView PathOf(const AssetId& id) noexcept {
        auto entry = Session().Service().Index().FindById(id);
        return entry ? entry.Value()->path.View() : StringView();
    }

    // 고치는 edit layer의 weight다.
    int32 Weight(const AssetId& layerInfo) noexcept {
        uint8 weight = 0;
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(tools.setup.GetWorld(), tools.guid,
                                           {SculptTestVertex, SculptTestVertex}, discard);
        CHECK(edit);
        if (edit) {
            CHECK(edit.Value().Data().ReadWeights(tools.target->EditLayer(), layerInfo,
                                                  {SculptTestVertex, SculptTestVertex},
                                                  Span<uint8>(&weight, 1)));
        }

        return weight;
    }

    // 닫힌 layer info를 열어 change로 읽거나 바꾼다. 열린 채 남는다.
    template <class Change>
    bool WithInfo(const AssetId& id, Change&& change) noexcept {
        EditorPackageSet& set = tools.setup.Packages();
        if (!set.Open(id)) {
            return false;
        }

        auto asset = tools.setup.Representative(id);
        return asset && asset_test::WithBorrow<TerrainLayerInfo>(
                            set.Registry(), asset.Value(), [&](TerrainLayerInfo& value) noexcept {
                                change(value);
                                return true;
                            });
    }

    bool HasNotice(ui::NoticeKind kind) noexcept {
        const Optional<TerrainEditNotice>& notice = Layers().Notice();
        return notice && notice->kind == kind && !notice->message.IsEmpty();
    }

    // 열린 머티리얼 id에 연결하지 않은 칠 layer 노드를 더한다.
    bool AddLayerNode(const AssetId& id, uint64 node, StringView name) noexcept {
        EditorPackageSet& set = tools.setup.Packages();
        ObjectRegistry& registry = set.Registry();
        auto type = registry.Names()->TryIntern(TerrainLayerWeightNodeType);
        auto lease = registry.Types().AcquireValueType(
            GeneratedType<TerrainLayerWeightProperties>::Id(), TypeKind::Struct);
        auto asset = tools.setup.Representative(id);
        if (!type || !lease || !asset) {
            return false;
        }

        TerrainLayerWeightProperties properties;
        properties.parameterName = Layer(name);
        auto saved = SaveStructRecord(registry.ObjectAllocator(), registry, set.Access(),
                                      lease.Value(), &properties);
        nodegraph::GraphNode added(registry.ObjectAllocator());
        added.id = Guid{HoleNodeId.high, HoleNodeId.low + node};
        added.type = type.Value();
        added.typeSchemaVersion = 1;
        return saved && added.properties.bytes.TryAppend(saved.Value().View()) &&
               asset_test::WithBorrow<Material>(
                   registry, asset.Value(), [&](Material& material) noexcept {
                       return material.graph.graphs[0].nodes.TryPushBack(Move(added)).IsOk();
                   });
    }

    Array<AssetTypeHookRegistration> tokens;
};

} // namespace

// 폴더는 정한 것이거나 레벨 옆이고, 이름은 늘 쓸 수 있는 에셋 이름이다.
TEST(TerrainPaintLayers_NamesFit) {
    SystemAllocator allocator;
    StringBuilder<LayersTextBytes> text(allocator);
    TerrainLayerInfoFolder folder(allocator);
    REQUIRE(TerrainLayerInfoNames::AppendFolder(folder, "/Game/Maps/Valley", text));
    CHECK(text.View() == "/Game/Maps/Valley_sharedassets");
    text.Clear();
    CHECK(TerrainLayerInfoNames::AppendFolder(folder, "", text).Error() == ErrorCode::NotFound);
    REQUIRE(folder.path.TryAssign("/Game/Terrain/Layers/"));
    // 끈 경로는 쓰지 않는다.
    REQUIRE(TerrainLayerInfoNames::AppendFolder(folder, "/Game/Maps/Valley", text));
    CHECK(text.View() == "/Game/Maps/Valley_sharedassets");
    folder.isUsed = true;
    text.Clear();
    REQUIRE(TerrainLayerInfoNames::AppendFolder(folder, "", text));
    CHECK(text.View() == "/Game/Terrain/Layers");
    // 켰지만 빈 경로도 레벨 옆이다. 긴 레벨 이름은 자른다.
    folder.path.Clear();
    text.Clear();
    StringBuilder<LayersTextBytes> level(allocator);
    REQUIRE(level.TryAppend("/Game/") && level.TryAppendRepeated('v', MaxNameComponentBytes));
    REQUIRE(TerrainLayerInfoNames::AppendFolder(folder, level.View(), text));
    CHECK(text.View().ByteCount() == StringView("/Game/").ByteCount() + MaxNameComponentBytes);
    CHECK(text.View().EndsWith("v_sharedassets", StringComparison::CaseSensitive));

    const auto named = [&](StringView layer, uint32 number) noexcept {
        text.Clear();
        CHECK(TerrainLayerInfoNames::AppendName(layer, number, text));
        CHECK(ValidateNameComponent(text.View(), allocator));
        return text.View();
    };
    CHECK(named("Grass", 0) == "Grass_LayerInfo");
    CHECK(named("Grass", 2) == "Grass_LayerInfo_2");
    CHECK(named("My Grass.v2", 0) == "My_Grass_v2_LayerInfo");
    CHECK(named("바위", 1) == "바위_LayerInfo_1");
    StringBuilder<LayersTextBytes> wide(allocator);
    constexpr int32 WideLetters = 40;
    for (int32 index = 0; index < WideLetters; ++index) {
        REQUIRE(wide.TryAppend("돌"));
    }

    // 한글 하나가 3 byte다. 번호 없이는 54 byte에 18자, 번호가 있으면 52 byte에 17자가 들어간다.
    CHECK(named(wide.View(), 0).ByteCount() == MaxNameComponentBytes);
    CHECK(named(wide.View(), 1).ByteCount() == MaxNameComponentBytes - 1);
    text.Clear();
    CHECK(TerrainLayerInfoNames::AppendName(StringView("\xff", 1), 0, text).Error() ==
          ErrorCode::InvalidArgument);
}

// 새 에셋은 이름과 기본값을 갖고, 찾기는 폴더에 가장 가까운 것을 준다.
TEST(TerrainPaintLayers_CreateAndFindInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    const TerrainLayerInfoAssets assets(scene.Session(), nullptr);
    auto none = assets.Find("Moss", "/Game");
    REQUIRE(none);
    CHECK(none.Value().IsNull());

    auto deep = assets.Create("Moss", "/Game/Layers/Deep");
    auto first = assets.Create("Moss", LayersOtherFolder);
    auto second = assets.Create("moss", LayersOtherFolder);
    REQUIRE(deep && first && second);
    CHECK(scene.PathOf(first.Value()) == "/Game/Layers/Moss_LayerInfo");
    CHECK(scene.PathOf(second.Value()) == "/Game/Layers/moss_LayerInfo_1");
    REQUIRE(scene.WithInfo(first.Value(), [&](TerrainLayerInfo& info) noexcept {
        CHECK(info.layerName == scene.Layer("Moss"));
        CHECK(info.layerUsageDebugColor ==
              TerrainLayerInfo::MakeUsageDebugColor("/Game/Layers/Moss_LayerInfo"));
        CHECK(info.blendMethod == TerrainSettings(env.allocator).targetLayerDefaultBlendMethod);
    }));

    // 대소문자는 가리지 않는다. 같은 폴더의 둘은 경로 순서로 앞의 것이다.
    auto nearest = assets.Find("MOSS", LayersOtherFolder);
    auto deepest = assets.Find("Moss", "/Game/Layers/Deep");
    auto root = assets.Find("Moss", "/Game");
    REQUIRE(nearest && deepest && root);
    CHECK(nearest.Value() == first.Value() && root.Value() == first.Value());
    CHECK(deepest.Value() == deep.Value());
    CHECK(assets.Find("Moss", "Layers").Error() == ErrorCode::InvalidArgument);

    auto named = assets.IsNamed(first.Value(), "moss");
    auto other = assets.IsNamed(first.Value(), "Rock");
    REQUIRE(named && other);
    CHECK(named.Value() && !other.Value());
    CHECK(assets.IsNamed(FixedId(MainLevelId), "Moss").Error() == ErrorCode::InvalidArgument);
    CHECK(assets.IsNamed(LayersOtherMaterialId, "Moss").Error() == ErrorCode::NotFound);
    CHECK(!assets.Create("Moss", "/Engine/Layers"));
}

// 프로젝트의 기본 layer info가 있으면 그 사본이고, 쓸 수 없으면 Warning을 남기고 새 에셋이다.
TEST(TerrainPaintLayers_CreateCopiesDefault) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainSettings settings(env.allocator);
    REQUIRE(settings.defaultLayerInfoObject.TryAssign(ServiceRockPath));
    const TerrainLayerInfoAssets assets(scene.Session(), &settings);
    auto copy = assets.Create("Moss", LayersOtherFolder);
    REQUIRE(copy);
    CHECK(copy.Value() != OpsRock && scene.InfoOf("Rock") == OpsRock);
    REQUIRE(scene.WithInfo(copy.Value(), [&](TerrainLayerInfo& info) noexcept {
        CHECK(info.layerName == scene.Layer("Moss"));
        CHECK(info.blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);
        CHECK(info.hardness == ServiceLayerHardness);
        CHECK(info.layerUsageDebugColor ==
              TerrainLayerInfo::MakeUsageDebugColor("/Game/Layers/Moss_LayerInfo"));
    }));
    REQUIRE(scene.WithInfo(
        OpsRock, [](TerrainLayerInfo& info) noexcept { CHECK(info.layerName.IsNone()); }));

    // 기본 에셋의 이름을 바꿔도 설정의 옛 경로로 찾는다.
    const uint32 warnings = scene.tools.setup.EditorWarnings();
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.Session().Rename(ServiceRockPath, "Boulder", report));
    auto renamed = assets.Create("Fern", LayersOtherFolder);
    REQUIRE(renamed);
    REQUIRE(scene.WithInfo(renamed.Value(), [](TerrainLayerInfo& info) noexcept {
        CHECK(info.hardness == ServiceLayerHardness);
    }));
    CHECK(scene.tools.setup.EditorWarnings() == warnings);

    const StringView unusable[] = {"/Game/Layers/Missing", MainLevelPath, "not a path"};
    for (const StringView path : unusable) {
        REQUIRE(settings.defaultLayerInfoObject.TryAssign(path));
        auto made = assets.Create("Sand", LayersOtherFolder);
        REQUIRE(made);
        REQUIRE(scene.WithInfo(made.Value(), [&](TerrainLayerInfo& info) noexcept {
            CHECK(info.blendMethod == settings.targetLayerDefaultBlendMethod);
        }));
    }

    CHECK(scene.tools.setup.EditorWarnings() == warnings + 3);
}

// 더하기, 이름 바꾸기, 지우기는 undo 하나이고 칠할 layer가 따라간다.
TEST(TerrainPaintLayers_AddRenameRemove) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const usize undo = scene.Level().UndoCount();
    CHECK(layers.Add() && !layers.Notice());
    CHECK(scene.HasLayer("Layer_3") && scene.Info().LayerCount() == 4);
    CHECK(scene.Mode()->PaintLayer() == scene.Layer("Layer_3"));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Create a Target Layer"));

    CHECK(layers.Rename(scene.Layer("Layer_3"), "Cliff"));
    CHECK(!scene.HasLayer("Layer_3") && scene.Mode()->PaintLayer() == scene.Layer("Cliff"));
    // 고르지 않은 layer의 이름을 바꿔도 칠할 layer는 그대로다. layer info는 떨어진다.
    CHECK(layers.Rename(scene.Layer("Rock"), "Stone"));
    CHECK(scene.InfoOf("Stone").IsNull());
    CHECK(scene.Mode()->PaintLayer() == scene.Layer("Cliff"));
    CHECK(scene.Level().UndoCount() == undo + 3);

    const StringView refused[] = {"", "Hole", "grass"};
    for (const StringView name : refused) {
        CHECK(!layers.Rename(scene.Layer("Cliff"), name));
        CHECK(scene.HasNotice(ui::NoticeKind::Warning));
        CHECK(!layers.NameProblem(name, scene.Layer("Cliff")).IsEmpty());
    }

    CHECK(layers.NameProblem("CLIFF", scene.Layer("Cliff")).IsEmpty());
    // 대소문자만 바꾸면 같은 이름이다. 바뀐 것이 없고 알릴 것도 없다.
    CHECK(!layers.Rename(scene.Layer("Cliff"), "CLIFF") && !layers.Notice());
    CHECK(!layers.Rename(scene.Layer("Missing"), "Any") && layers.Notice());
    CHECK(scene.Level().UndoCount() == undo + 3);

    CHECK(layers.Remove(scene.Layer("Cliff")) && !layers.Notice());
    CHECK(!scene.HasLayer("Cliff") && scene.Mode()->PaintLayer() == scene.Layer("Grass"));
    REQUIRE(scene.Level().Undo());
    CHECK(scene.HasLayer("Cliff"));
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Level().Undo());
    CHECK(scene.InfoOf("Rock") == OpsRock && scene.Info().LayerCount() == 3);
}

// layer info 만들기는 빈 layer에만 하고, 고르기는 이름이 같은 에셋만 받는다.
TEST(TerrainPaintLayers_CreateAndAssignInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const usize undo = scene.Level().UndoCount();
    const AssetId made = layers.CreateLayerInfo(scene.Layer("Bare"));
    REQUIRE(!made.IsNull());
    CHECK(scene.InfoOf("Bare") == made && scene.PathOf(made) == LayersBareInfoPath);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Creating New Terrain Layer"));

    CHECK(layers.CreateLayerInfo(scene.Layer("Bare")).IsNull());
    CHECK(scene.HasNotice(ui::NoticeKind::Error));
    // 이름이 다른 에셋은 거부하고 그대로다.
    CHECK(!layers.Assign(scene.Layer("Rock"), made));
    CHECK(scene.HasNotice(ui::NoticeKind::Warning) && scene.InfoOf("Rock") == OpsRock);
    CHECK(!layers.Assign(scene.Layer("Bare"), FixedId(MainLevelId)));
    CHECK(scene.HasNotice(ui::NoticeKind::Error) && scene.InfoOf("Bare") == made);
    CHECK(scene.Level().UndoCount() == undo + 1);

    CHECK(layers.Assign(scene.Layer("Bare"), AssetId{}) && scene.InfoOf("Bare").IsNull());
    CHECK(layers.Assign(scene.Layer("Bare"), made) && scene.InfoOf("Bare") == made);
    // 같은 것을 다시 고르면 바뀌지 않는다.
    CHECK(!layers.Assign(scene.Layer("Bare"), made) && !layers.Notice());
    CHECK(scene.Level().UndoCount() == undo + 3);

    // 레벨의 undo는 고른 것만 되돌린다. 에셋은 남는다.
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Level().Undo());
    CHECK(scene.InfoOf("Bare").IsNull() && scene.PathOf(made) == LayersBareInfoPath);
}

// 채우기와 비우기는 고른 edit layer의 weight를 바꾼다. layer info가 없거나 편집을 막으면 하지
// 않는다.
TEST(TerrainPaintLayers_FillClearAndBlock) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const Name rock = scene.Layer("Rock");
    const usize undo = scene.Level().UndoCount();
    CHECK(layers.Fill(rock) && scene.Weight(OpsRock) == 255);
    CHECK(!layers.Fill(rock) && !layers.Notice());
    CHECK(layers.Clear(rock) && scene.Weight(OpsRock) == 0);
    CHECK(scene.Level().NextUndoTitle().StartsWith("Clear Edit Layer ",
                                                   StringComparison::CaseSensitive));
    CHECK(scene.Level().UndoCount() == undo + 2);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Weight(OpsRock) == 255);

    CHECK(!layers.Fill(scene.Layer("Bare")) && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(!layers.Clear(scene.Layer("Missing")) && scene.HasNotice(ui::NoticeKind::Error));

    scene.block = EditorModeBlock::Tryout;
    CHECK(!layers.Add() && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(!layers.Clear(rock) && !layers.Remove(rock));
    CHECK(layers.CreateLayerInfo(scene.Layer("Bare")).IsNull());
    CHECK(scene.Info().LayerCount() == 3 && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.PathOf(scene.InfoOf("Bare")).IsEmpty());

    // 다른 편집이 열려 있으면 에셋도 만들지 않는다.
    scene.block = EditorModeBlock::None;
    {
        editor::TransactionScope other(scene.tools.setup.History(), "Other");
        REQUIRE(other.IsOpen());
        CHECK(layers.CreateLayerInfo(scene.Layer("Bare")).IsNull());
        CHECK(scene.HasNotice(ui::NoticeKind::Warning));
        CHECK(!layers.AutoFill({.createsMissing = true}));
    }

    auto made = TerrainLayerInfoAssets(scene.Session(), nullptr).Find("Bare", "/Game");
    REQUIRE(made);
    CHECK(made.Value().IsNull());
}

// 태그가 없는 옛 layer info도 이름으로 찾고 고른다.
TEST(TerrainPaintLayers_InfoWithoutTag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const TerrainLayerInfoAssets assets(scene.Session(), nullptr);
    // 저장하지 않고 이름만 적으면 색인에는 태그가 없다.
    REQUIRE(scene.WithInfo(
        OpsRock, [&](TerrainLayerInfo& info) noexcept { info.layerName = scene.Layer("Bare"); }));
    auto named = assets.IsNamed(OpsRock, "bare");
    auto other = assets.IsNamed(OpsRock, "Rock");
    auto unnamed = assets.IsNamed(OpsGrass, "Grass");
    REQUIRE(named && other && unnamed);
    CHECK(named.Value() && !other.Value() && !unnamed.Value());
    auto found = assets.Find("Bare", "/Game");
    REQUIRE(found);
    CHECK(found.Value() == OpsRock);

    // 바위가 쓰는 것이라 넣지는 못한다. 까닭은 이름이 아니다.
    CHECK(!layers.Assign(scene.Layer("Bare"), OpsRock) && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(layers.Assign(scene.Layer("Rock"), AssetId{}));
    CHECK(layers.Assign(scene.Layer("Bare"), OpsRock) && scene.InfoOf("Bare") == OpsRock);
}

// 지워진 layer info를 가리키는 layer는 빈 것으로 본다. 새로 만들면 칠이 이어진다.
TEST(TerrainPaintLayers_RepairDeletedInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const Name bare = scene.Layer("Bare");
    const AssetId first = layers.CreateLayerInfo(bare);
    REQUIRE(!first.IsNull());
    REQUIRE(layers.Fill(bare));
    CHECK(scene.Weight(first) == 255);

    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.Session().Delete(LayersBareInfoPath, editor::AssetDeleteMode::Force, report));
    CHECK(!TerrainLayerInfoAssets(scene.Session(), nullptr).Exists(first));
    const AssetId second = layers.CreateLayerInfo(bare);
    REQUIRE(!second.IsNull());
    CHECK(second != first && scene.InfoOf("Bare") == second && scene.Weight(second) == 255);

    REQUIRE(scene.Session().Delete(scene.PathOf(second), editor::AssetDeleteMode::Force, report));
    CHECK(layers.AutoFill({.createsMissing = true}) && !layers.Notice());
    const AssetId third = scene.InfoOf("Bare");
    CHECK(third != second && !scene.PathOf(third).IsEmpty() && scene.Weight(third) == 255);
    // 다 채워졌다.
    CHECK(!layers.AutoFill({}) && scene.HasNotice(ui::NoticeKind::Info));
}

// 자동으로 채우기는 폴더에서 찾은 것을 넣고, 고르면 없는 것을 만든다. undo는 하나다.
TEST(TerrainPaintLayers_AutoFill) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const usize undo = scene.Level().UndoCount();
    CHECK(!layers.AutoFill({}) && scene.HasNotice(ui::NoticeKind::Info));
    CHECK(scene.Level().UndoCount() == undo);

    // 폴더에 있는 것만 넣는다. 이미 정한 풀은 그대로다.
    const TerrainLayerInfoAssets assets(scene.Session(), nullptr);
    auto bare = assets.Create("Bare", LayersFolder);
    auto grass = assets.Create("Grass", LayersFolder);
    REQUIRE(bare && grass);
    CHECK(layers.AutoFill({}) && !layers.Notice());
    CHECK(scene.InfoOf("Bare") == bare.Value() && scene.InfoOf("Grass") == OpsGrass);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Auto-Fill Target Layer Assets"));

    // 모두 채우면 폴더의 것으로 바꾸고, 없는 바위는 그대로 둔다. 만들면 바위도 바뀐다.
    CHECK(layers.AutoFill({.includesAssigned = true}));
    CHECK(scene.InfoOf("Grass") == grass.Value() && scene.InfoOf("Rock") == OpsRock);
    CHECK(layers.AutoFill({.includesAssigned = true, .createsMissing = true}));
    CHECK(scene.PathOf(scene.InfoOf("Rock")) == "/Game/Maps/Main_sharedassets/Rock_LayerInfo");
    CHECK(scene.Level().UndoCount() == undo + 3);
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Level().Undo());
    CHECK(scene.InfoOf("Grass") == OpsGrass && scene.InfoOf("Rock") == OpsRock);
    CHECK(scene.InfoOf("Bare").IsNull());
}

// 지형, component, LOD의 머티리얼에서 목록에 없는 이름만 더한다. 구멍은 뺀다.
TEST(TerrainPaintLayers_AddFromMaterials) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    CHECK(!layers.AddFromMaterials() && scene.HasNotice(ui::NoticeKind::Warning));

    ServiceTerrainScene& setup = scene.tools.setup;
    REQUIRE(MakeHoleMaterial(setup, HoleMaskedPath, HoleMaskedId, true) &&
            MakeHoleMaterial(setup, HoleSolidPath, HoleSolidId, false) &&
            MakeHoleMaterial(setup, LayersOtherMaterialPath, LayersOtherMaterialId, false));
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 1, "Snow") &&
            scene.AddLayerNode(HoleMaskedId, 2, "Grass") &&
            scene.AddLayerNode(HoleSolidId, 1, "Sand") &&
            scene.AddLayerNode(HoleSolidId, 2, "snow") &&
            scene.AddLayerNode(LayersOtherMaterialId, 1, "Moss"));
    REQUIRE(SetGroundMaterial(setup, scene.Info().Owner(), HoleMaskedId));
    REQUIRE(setup.GetWorld().With<TerrainComponent>(
        scene.tools.Component(IntVec2(1, 0)),
        [&](TerrainComponent& component) noexcept -> Result<void> {
            component.overrideMaterial.asset = HoleSolidId;
            TerrainPerLodMaterial far(component.perLodOverrideMaterials.GetAllocator());
            far.lodIndex = 1;
            far.material.asset = LayersOtherMaterialId;
            return component.perLodOverrideMaterials.TryPushBack(Move(far));
        }));

    const usize undo = scene.Level().UndoCount();
    CHECK(layers.AddFromMaterials() && !layers.Notice());
    CHECK(scene.Info().LayerCount() == 6);
    CHECK(scene.HasLayer("Snow") && scene.HasLayer("Sand") && scene.HasLayer("Moss"));
    CHECK(scene.InfoOf("Snow").IsNull());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(!layers.AddFromMaterials() && scene.HasNotice(ui::NoticeKind::Warning));
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Info().LayerCount() == 3);
}

} // namespace rocks::test::terrain_editor::paint_layer_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
