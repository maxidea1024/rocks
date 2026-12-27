// Target Layers 목록의 시험이다(Docs/Design/Terrain 8.10.5절 — 에디터 데이터 빌드): 네 차례와
// 거꾸로, 낱말 거르기, 끌어 옮기기, 줄의 값, 쓰지 않는 layer, 차례와 빼기 표시의 undo.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "../Private/Layers/TerrainLayerEntry.h"
#include "../Private/Layers/TerrainLayerInfoAssets.h"
#include "../Private/Layers/TerrainLayerList.h"
#include "../Private/Layers/TerrainLayerOrdering.h"
#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "TerrainHoleMaterialTestSupport.h"
#include "TerrainPaintLayersTestSupport.h"

namespace rocks::test::terrain_editor::layer_list_tests_file {

using namespace paint_layers_support;

namespace {

// 이름만으로 만든 항목들이다.
struct OrderScene {
    OrderScene() noexcept {
        CHECK(names.Initialize());
    }

    void Add(StringView name, bool hasInfo = false,
             TerrainLayerBlendMethod method = TerrainLayerBlendMethod::None,
             StringView group = StringView()) noexcept {
        TerrainLayerEntry entry;
        auto layer = names.TryIntern(name);
        CHECK(layer && entry.name.TryAssign(name) && entry.blendGroup.TryAssign(group));
        entry.layer = layer ? layer.Value() : Name{};
        entry.hasLayerInfo = hasInfo;
        entry.blendMethod = method;
        CHECK(entries.TryPushBack(Move(entry)));
    }

    Name Layer(StringView name) noexcept {
        auto layer = names.TryIntern(name);
        CHECK(layer);
        return layer ? layer.Value() : Name{};
    }

    // 보이는 차례가 expected(빈칸으로 나눈 이름들)인지다.
    bool Shows(StringView expected) noexcept {
        Array<usize> order(TerrainAllocator());
        if (!TerrainLayerOrdering::Sort(entries.View(), ordering, order)) {
            return false;
        }

        StringBuilder<128> text(TerrainAllocator());
        for (const usize index : order) {
            text.Append(text.View().IsEmpty() ? StringView() : StringView(" "))
                .Append(entries[index].name.View());
        }

        return text.Status() && text.View() == expected;
    }

    SystemAllocator allocator;
    NamePool names{allocator};
    Array<TerrainLayerEntry> entries{TerrainAllocator()};
    TerrainTargetLayerOrdering ordering;
};

} // namespace

// 차례마다의 규칙이다. 방식은 묶음, 정규화, None, layer info 없음의 차례다.
TEST(TerrainLayerList_Sorts) {
    OrderScene scene;
    CHECK(scene.Shows(""));
    scene.Add("rock", true, TerrainLayerBlendMethod::FinalWeightBlending);
    scene.Add("Moss");
    scene.Add("Grass", true, TerrainLayerBlendMethod::PremultipliedAlphaBlending, "ground");
    scene.Add("Sand", true, TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    scene.Add("Clay", true, TerrainLayerBlendMethod::PremultipliedAlphaBlending, "Base");
    scene.Add("Ash", true);
    scene.Add("Dirt", true, TerrainLayerBlendMethod::FinalWeightBlending);
    scene.Add("Birch", true, TerrainLayerBlendMethod::PremultipliedAlphaBlending, "ground");

    CHECK(scene.Shows("rock Moss Grass Sand Clay Ash Dirt Birch"));
    scene.ordering.isDescending = true;
    CHECK(scene.Shows("Birch Dirt Ash Clay Sand Grass Moss rock"));
    scene.ordering.order = TerrainTargetLayerOrder::Alphabetical;
    CHECK(scene.Shows("Sand rock Moss Grass Dirt Clay Birch Ash"));
    scene.ordering.isDescending = false;
    CHECK(scene.Shows("Ash Birch Clay Dirt Grass Moss rock Sand"));
    scene.ordering.order = TerrainTargetLayerOrder::BlendMethod;
    CHECK(scene.Shows("Sand Clay Birch Grass Dirt rock Ash Moss"));

    // 정한 차례에 없는 layer는 뒤에, 사라졌거나 겹친 이름은 건너뛴다. 거꾸로는 듣지 않는다.
    scene.ordering.order = TerrainTargetLayerOrder::Custom;
    scene.ordering.isDescending = true;
    CHECK(scene.Shows("rock Moss Grass Sand Clay Ash Dirt Birch"));
    for (const StringView name : {StringView("Ash"), StringView("Gone"), StringView("Moss"),
                                  StringView("Ash"), StringView("Grass")}) {
        REQUIRE(scene.ordering.names.TryPushBack(scene.Layer(name)));
    }

    CHECK(scene.Shows("Ash Moss Grass rock Sand Clay Dirt Birch"));
}

// 낱말이 모두 들어 있어야 맞는다.
TEST(TerrainLayerList_Matches) {
    CHECK(TerrainLayerOrdering::Matches("Wet Grass", ""));
    CHECK(TerrainLayerOrdering::Matches("Wet Grass", "   "));
    CHECK(TerrainLayerOrdering::Matches("Wet Grass", "gras"));
    CHECK(TerrainLayerOrdering::Matches("Wet Grass", " grass  WET "));
    CHECK(TerrainLayerOrdering::Matches("바위 언덕", "언덕"));
    CHECK(!TerrainLayerOrdering::Matches("Wet Grass", "grass dry"));
    CHECK(!TerrainLayerOrdering::Matches("Wet", "Wet Grass"));
    CHECK(!TerrainLayerOrdering::Matches("", "a"));
}

// 아래로 옮기면 놓은 자리의 뒤, 위로 옮기면 앞이다.
TEST(TerrainLayerList_Moves) {
    OrderScene scene;
    const Name a = scene.Layer("A");
    const Name b = scene.Layer("B");
    const Name c = scene.Layer("C");
    const Name d = scene.Layer("D");
    const Name shown[] = {a, b, c, d};
    Array<Name> moved(TerrainAllocator());
    const auto isMoved = [&](Name layer, Name target, Name first, Name second, Name third,
                             Name fourth) noexcept {
        return TerrainLayerOrdering::Move(shown, layer, target, moved) && moved.Size() == 4 &&
               moved[0] == first && moved[1] == second && moved[2] == third && moved[3] == fourth;
    };
    CHECK(isMoved(a, c, b, c, a, d));
    CHECK(isMoved(d, b, a, d, b, c));
    CHECK(isMoved(a, d, b, c, d, a));
    CHECK(isMoved(c, c, a, b, c, d));
    CHECK(TerrainLayerOrdering::Move(shown, scene.Layer("E"), a, moved).Error() ==
          ErrorCode::NotFound);
    CHECK(TerrainLayerOrdering::Move(shown, a, scene.Layer("E"), moved).Error() ==
          ErrorCode::NotFound);
}

// 줄의 값: layer info, 섞기 방식, 머티리얼이 쓰는지, 안내에 쓰는 값들.
TEST(TerrainLayerList_ReadsEntries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainLayerList& list = scene.Mode()->LayerList();
    REQUIRE(list.Refresh(true));
    REQUIRE(list.Entries().Size() == 3 && list.Order().Size() == 3);
    CHECK(list.ShownCount() == 3 && list.HasMissingInfo() && !list.HasUnlisted());
    const TerrainLayerEntry* grass = list.Find(scene.Layer("Grass"));
    const TerrainLayerEntry* rock = list.Find(scene.Layer("Rock"));
    const TerrainLayerEntry* bare = list.Find(scene.Layer("Bare"));
    REQUIRE(grass != nullptr && rock != nullptr && bare != nullptr);
    CHECK(grass->name.View() == "Grass" && grass->layerInfo == OpsGrass && grass->hasLayerInfo);
    CHECK(grass->blendMethod == TerrainLayerBlendMethod::FinalWeightBlending);
    CHECK(rock->blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    CHECK(rock->blendGroup.IsEmpty() && !rock->isSubtractive && !rock->isInMaterial);
    CHECK(!bare->hasLayerInfo && bare->layerInfo.IsNull());
    CHECK(list.Find(scene.Layer("Missing")) == nullptr);

    REQUIRE(list.SetFilter("ra"));
    REQUIRE(list.Refresh(true));
    CHECK(list.ShownCount() == 1 && list.Entries().Size() == 3);
    CHECK(list.Find(scene.Layer("Grass"))->isShown);
    REQUIRE(list.SetFilter(""));

    // 머티리얼이 쓰는 이름과, 목록에 없는 이름이다. 머티리얼을 고치면 다시 읽는다.
    ServiceTerrainScene& setup = scene.tools.setup;
    REQUIRE(MakeHoleMaterial(setup, HoleMaskedPath, HoleMaskedId, true));
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 1, "Rock"));
    REQUIRE(SetGroundMaterial(setup, scene.Info().Owner(), HoleMaskedId));
    REQUIRE(list.Refresh(true));
    CHECK(list.Find(scene.Layer("Rock"))->isInMaterial);
    CHECK(list.Find(scene.Layer("Rock"))->material == HoleMaskedId);
    CHECK(!list.Find(scene.Layer("Grass"))->isInMaterial && !list.HasUnlisted());
    CHECK(list.Find(scene.Layer("Grass"))->material.IsNull());
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 2, "Snow"));
    REQUIRE(list.Refresh(true));
    CHECK(!list.HasUnlisted()); // 바뀌었다는 알림이 아직 없다
    setup.services.NotifyPackagesChanged(Span<const AssetId>(&HoleMaskedId, 1));
    REQUIRE(list.Refresh(true));
    CHECK(list.HasUnlisted());

    // 지워진 layer info는 없는 것으로 보인다.
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.Session().Delete(ServiceRockPath, editor::AssetDeleteMode::Force, report));
    REQUIRE(list.Refresh(true));
    rock = list.Find(scene.Layer("Rock"));
    REQUIRE(rock != nullptr);
    CHECK(rock->layerInfo == OpsRock && !rock->hasLayerInfo);
    // 채울 수는 없고, 남은 칠은 지울 수 있다.
    TerrainPaintLayerEditing& layers = scene.Layers();
    CHECK(layers.FillBlock(rock->layer) == TerrainEditBlock::NoLayerInfo);
    CHECK(layers.ClearBlock(rock->layer) == TerrainEditBlock::None);
    CHECK(!layers.Fill(scene.Layer("Rock")) && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(!layers.SetSubtractive(scene.Layer("Rock"), true));
    CHECK(scene.HasNotice(ui::NoticeKind::Warning));
}

// 읽지 못한 머티리얼은 다음에 다시 읽는다.
TEST(TerrainLayerList_ReadsMaterialAgain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    ServiceTerrainScene& setup = scene.tools.setup;
    TerrainLayerList& list = scene.Mode()->LayerList();
    // 아직 없는 에셋이다.
    REQUIRE(SetGroundMaterial(setup, scene.Info().Owner(), HoleMaskedId));
    REQUIRE(list.Refresh(true));
    CHECK(!list.Find(scene.Layer("Rock"))->isInMaterial);
    REQUIRE(MakeHoleMaterial(setup, HoleMaskedPath, HoleMaskedId, true));
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 1, "Rock"));
    REQUIRE(list.Refresh(true));
    CHECK(list.Find(scene.Layer("Rock"))->isInMaterial);
}

// 높이와 구멍 지우기는 고른 edit layer에서 자기 것만 지우고, 잠근 edit layer는 거부한다.
TEST(TerrainLayerList_ClearsHeightsAndHoles) {
    constexpr uint16 RaisedHeight = 40000;
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    ServiceTerrainScene& setup = scene.tools.setup;
    const Guid editLayer = scene.tools.target->EditLayer();
    const TerrainVertexRect vertex{SculptTestVertex, SculptTestVertex};
    const auto edit = [&](auto&& change) noexcept {
        TerrainDiscardChangeSink discard;
        auto opened = TerrainWorldEdit::Open(setup.GetWorld(), scene.tools.guid, vertex, discard);
        return opened && change(opened.Value().Data());
    };
    const auto height = [&]() noexcept {
        uint16 value = 0;
        CHECK(edit([&](TerrainEditData& data) noexcept {
            return data.ReadHeights(editLayer, vertex, Span<uint16>(&value, 1)).IsOk();
        }));
        return value;
    };
    {
        const auto unrecorded = setup.History().BeginUnrecorded();
        const uint8 hole = 255;
        REQUIRE(edit([&](TerrainEditData& data) noexcept {
            return data.WriteHeights(editLayer, vertex, Span<const uint16>(&RaisedHeight, 1)) &&
                   data.WriteWeights(editLayer, EngineTerrainHoleLayerId, vertex,
                                     Span<const uint8>(&hole, 1));
        }));
    }
    REQUIRE(scene.Settle());

    TerrainPaintLayerEditing& layers = scene.Layers();
    CHECK(layers.ClearHeights() && height() != RaisedHeight);
    CHECK(scene.Weight(EngineTerrainHoleLayerId) == 255);
    REQUIRE(scene.Level().Undo());
    CHECK(height() == RaisedHeight);
    CHECK(layers.ClearHoles() && scene.Weight(EngineTerrainHoleLayerId) == 0);
    CHECK(height() == RaisedHeight && !layers.ClearHoles() && !layers.Notice());

    {
        const auto unrecorded = setup.History().BeginUnrecorded();
        REQUIRE(SetTerrainEditLayerLocked(setup.GetWorld(), scene.Info().Owner(), editLayer, true));
    }
    CHECK(!layers.ClearHeights() && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(layers.ClearBlock(Name{}) != TerrainEditBlock::None && height() == RaisedHeight);
}

// 쓰지 않는 layer를 숨기면 병합 결과에 칠이 있는 것만 보인다.
TEST(TerrainLayerList_HidesUnused) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainLayerList& list = scene.Mode()->LayerList();
    REQUIRE(scene.Layers().Clear(scene.Layer("Grass")) || !scene.Layers().Notice());
    REQUIRE(scene.Layers().Clear(scene.Layer("Rock")) || !scene.Layers().Notice());
    REQUIRE(scene.Settle());
    REQUIRE(list.Refresh(false));
    CHECK(list.ShownCount() == 0 && list.Entries().Size() == 3);
    REQUIRE(scene.Layers().Fill(scene.Layer("Rock")));
    REQUIRE(scene.Settle());
    REQUIRE(list.Refresh(false));
    CHECK(list.ShownCount() == 1 && list.Find(scene.Layer("Rock"))->isShown);
    REQUIRE(list.Refresh(true));
    CHECK(list.ShownCount() == 3);
}

// 차례 바꾸기, 끌어 옮기기, 빼기 표시는 undo 하나씩이다.
TEST(TerrainLayerList_EditsOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainLayerList& list = scene.Mode()->LayerList();
    TerrainPaintLayerEditing& layers = scene.Layers();
    const Name grass = scene.Layer("Grass");
    const Name rock = scene.Layer("Rock");
    const Name bare = scene.Layer("Bare");
    const usize undo = scene.Level().UndoCount();
    const auto isOrder = [&](Name first, Name second, Name third) noexcept {
        return list.Refresh(true) && list.Order().Size() == 3 && list.Order()[0] == first &&
               list.Order()[1] == second && list.Order()[2] == third;
    };
    CHECK(isOrder(grass, rock, bare));
    CHECK(layers.SetOrder(TerrainTargetLayerOrder::Alphabetical, false, list.Order()));
    CHECK(isOrder(bare, grass, rock));
    CHECK(!layers.SetOrder(TerrainTargetLayerOrder::Alphabetical, false, list.Order()));
    // 보이는 차례에서 옮긴다.
    CHECK(layers.MoveLayer(bare, grass, list.Order()));
    CHECK(isOrder(grass, bare, rock));
    CHECK(list.Ordering().order == TerrainTargetLayerOrder::Custom);
    CHECK(scene.Level().UndoCount() == undo + 2);
    CHECK(!layers.MoveLayer(bare, bare, list.Order()) && !layers.Notice());
    CHECK(scene.Level().UndoCount() == undo + 2);
    CHECK(!layers.MoveLayer(scene.Layer("Missing"), grass, list.Order()));
    CHECK(scene.HasNotice(ui::NoticeKind::Error));

    // 다른 차례를 골랐다가 돌아와도 정한 차례가 남아 있다.
    CHECK(layers.SetOrder(TerrainTargetLayerOrder::Default, true, list.Order()));
    CHECK(isOrder(bare, rock, grass));
    CHECK(layers.SetOrder(TerrainTargetLayerOrder::Custom, false, list.Order()));
    CHECK(isOrder(grass, bare, rock));
    CHECK(layers.Rename(bare, "Mud") && isOrder(grass, scene.Layer("Mud"), rock));
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Level().Undo());
    CHECK(isOrder(grass, bare, rock));

    // 지우면 차례에서도 빠지고, 되돌리면 제자리에 돌아온다.
    CHECK(layers.Remove(bare) && list.Refresh(true) && list.Order().Size() == 2);
    CHECK(list.Ordering().names.Size() == 2);
    REQUIRE(scene.Level().Undo());
    CHECK(isOrder(grass, bare, rock));
    REQUIRE(scene.Level().Undo() && scene.Level().Undo());
    CHECK(isOrder(grass, rock, bare));

    CHECK(layers.SetSubtractive(rock, true) && !layers.SetSubtractive(rock, true));
    REQUIRE(list.Refresh(true));
    CHECK(list.Find(rock)->isSubtractive && !list.Find(grass)->isSubtractive);
    CHECK(!layers.SetSubtractive(bare, true) && scene.HasNotice(ui::NoticeKind::Warning));
    CHECK(layers.FillBlock(bare) == TerrainEditBlock::NoLayerInfo);
    CHECK(layers.ClearBlock(bare) == TerrainEditBlock::NoLayerInfo);
    CHECK(layers.FillBlock(rock) == TerrainEditBlock::None);
    CHECK(layers.ClearBlock(rock) == TerrainEditBlock::None);
    CHECK(layers.ClearBlock(Name{}) == TerrainEditBlock::None);
    CHECK(layers.FillBlock(scene.Layer("Missing")) == TerrainEditBlock::NoPaintLayer);
    REQUIRE(scene.Level().Undo());
    REQUIRE(list.Refresh(true));
    CHECK(!list.Find(rock)->isSubtractive);
}

// 고른 경로에 layer info를 만든다.
TEST(TerrainLayerList_CreatesInfoAt) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayersScene scene(env);
    REQUIRE(scene.StartLayers(env));
    TerrainPaintLayerEditing& layers = scene.Layers();
    const Name bare = scene.Layer("Bare");
    CHECK(layers.CreateLayerInfoAt(bare, ServiceGrassPath).IsNull());
    CHECK(scene.HasNotice(ui::NoticeKind::Error) && scene.InfoOf("Bare").IsNull());
    const AssetId made = layers.CreateLayerInfoAt(bare, "/Game/Layers/BareGround");
    REQUIRE(!made.IsNull());
    CHECK(scene.InfoOf("Bare") == made && scene.PathOf(made) == "/Game/Layers/BareGround");
    auto named = TerrainLayerInfoAssets(scene.Session(), nullptr).IsNamed(made, "Bare");
    REQUIRE(named);
    CHECK(named.Value());
}

} // namespace rocks::test::terrain_editor::layer_list_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
