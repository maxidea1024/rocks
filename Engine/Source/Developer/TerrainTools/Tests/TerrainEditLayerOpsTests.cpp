// edit layer 목록·속성 조작 시험이다(Docs/Design/Terrain 5.5절 TN2d2 세부·10장 TN2d2a2 — 에디터
// 데이터 빌드): 메뉴 거부 질의(로그 없음)와 조작 거부(Warning 하나·바뀐 것 없음), 입력 오류(Error),
// Reorder 원소 쓰기와 undo·redo(참조 기록), Rename 규칙(자기 이름·대소문자·None), alpha 경계, 빼기
// 마커 정렬 자리, 잠긴 layer가 섞인 Show Only·Show All, 병합 예약 종류, 조작 뒤 묶음 열기와 처리
// 결과 = 직접 병합, 진행 중 편집의 Busy, editLayers 불변식 위반(Error).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::ops_tests_file {

// 질의는 UE 메뉴 규칙의 거부 값을 순서대로 내고 로그를 남기지 않는다.
TEST(Terrain_EditLayerOpsQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto refusal = [](auto&& query) noexcept { return OpsRefusal(query); };

    CHECK(refusal([&] { return CanDeleteTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanReorderTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanSetTerrainEditLayerVisibility(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanCollapseAllTerrainEditLayers(world, terrain); }) ==
          TerrainEditLayerRefusal::None);

    // 이름: 다른 layer의 이름은 대소문자만 달라도 NameExists, 자기 이름과 새 이름은 None.
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper,
                                               scene.fixture.Intern("upper"));
          }) == TerrainEditLayerRefusal::None);
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("base"));
          }) == TerrainEditLayerRefusal::NameExists);
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper,
                                               scene.fixture.Intern("Hills"));
          }) == TerrainEditLayerRefusal::None);

    // alpha: spline은 지원하지 않고, Visibility 대상은 표준 layer도 지원하지 않는다.
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, splines,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Visibility);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Weightmap);
          }) == TerrainEditLayerRefusal::None);

    // Collapse: 첫 layer, 받는 spline이 합치기를 받지 않음, spline → Base는 된다.
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::FirstLayer);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, upper); }) ==
          TerrainEditLayerRefusal::CannotBeCollapsedAway);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::None);

    // 잠금: 위(지워질) layer, 아래(받는) layer, 그 밖의 잠금 거부.
    scene.SetLocked(OpsSplines, true);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::TopLocked);
    // alpha 미지원은 잠금보다 먼저다.
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, splines,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    scene.SetLocked(OpsSplines, false);
    scene.SetLocked(OpsBase, true);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::BottomLocked);
    CHECK(refusal([&] { return CanCollapseAllTerrainEditLayers(world, terrain); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanDeleteTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanReorderTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanSetTerrainEditLayerVisibility(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::Locked);
    // 잠금이 이름 겹침보다 먼저다.
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, base, scene.fixture.Intern("Upper"));
          }) == TerrainEditLayerRefusal::Locked);

    // 없는 GUID는 NotFound다.
    auto missing = CanDeleteTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(!scene.HasMerge());
}

// layer 하나뿐이면 지우기·합치기가 거부된다.
TEST(Terrain_EditLayerOpsSingleLayer) {
    OpsScene scene(1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    CHECK(OpsRefusal([&] { return CanDeleteTerrainEditLayer(world, scene.owner, base); }) ==
          TerrainEditLayerRefusal::LastLayer);
    CHECK(OpsRefusal([&] { return CanCollapseTerrainEditLayer(world, scene.owner, base); }) ==
          TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(OpsRefusal([&] { return CanCollapseAllTerrainEditLayers(world, scene.owner); }) ==
          TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 조작 거부는 InvalidArgument와 Warning 하나이고 아무것도 바꾸지 않는다. 거부 값이 없는 입력
// 오류는 Error 하나다.
TEST(Terrain_EditLayerOpsRefusals) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, splines, upper};
    uint32 warnings = 0;
    uint32 errors = 0;
    // reason이 있으면 거부(Warning — 이유 글이 그 글로 시작한다), 없으면 입력 오류(Error)다.
    const auto refused = [&](const Result<bool>& result, const char* reason) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        const bool warning = reason != nullptr;
        warnings += warning ? 1 : 0;
        errors += warning ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (warning) {
            CHECK(OpsWarned(scene.logs, reason));
        }
    };

    scene.SetLocked(OpsBase, true);
    scene.SetLocked(OpsSplines, true);
    refused(ReorderTerrainEditLayer(world, terrain, base, OpsUpper),
            "Cannot reorder a locked edit layer (terrain ");
    refused(RenameTerrainEditLayer(world, terrain, base, scene.fixture.Intern("Hills")),
            "Cannot rename a locked edit layer (terrain ");
    refused(SetTerrainEditLayerVisible(world, terrain, base, false),
            "Cannot change the visibility of a locked edit layer (terrain ");
    refused(SetTerrainEditLayerAlpha(world, terrain, base, TerrainToolTargetType::Heightmap,
                                     OpsHalfAlpha),
            "Cannot change the alpha of a locked edit layer (terrain ");
    // 잠긴 spline도 alpha 미지원 글이다(지원 검사가 잠금보다 먼저 — UE CanSetLayerAlpha).
    refused(SetTerrainEditLayerAlpha(world, terrain, splines, TerrainToolTargetType::Heightmap,
                                     OpsHalfAlpha),
            "Cannot change alpha : the type of layer Splines (");
    CHECK(scene.logs.LastToolWarning().Contains(StringView("doesn't support alpha (terrain "),
                                                StringComparison::CaseSensitive));
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Visibility,
                                     OpsHalfAlpha),
            "Cannot change alpha : the type of layer Upper (");
    refused(RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("Base")),
            "This edit layer name already exists (terrain ");

    // 입력 오류: 같은 자리·범위 밖 자리, 범위 밖·유한하지 않은 alpha, null 칠 layer.
    refused(ReorderTerrainEditLayer(world, terrain, upper, OpsUpper), nullptr);
    refused(ReorderTerrainEditLayer(world, terrain, upper, OpsLayerCount), nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     OpsOutsideAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     OpsBelowHeightAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     platform::PlatformMath::QuietNaN<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     platform::PlatformMath::Infinity<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     -platform::PlatformMath::Infinity<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap,
                                     OpsNegativeWeightAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap,
                                     OpsOutsideAlpha),
            nullptr);
    refused(SetTerrainEditLayerSubtractive(world, terrain, upper, AssetId{}, true), nullptr);

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    const Name baseName = scene.fixture.Intern("Base");
    const Name upperName = scene.fixture.Intern("Upper");
    scene.ReadLayer(OpsBase, [&](TerrainEditLayer& layer) noexcept {
        CHECK(layer.visible);
        CHECK(layer.heightAlpha == 1.0f);
        CHECK(layer.name == baseName);
    });
    scene.ReadLayer(OpsUpper, [&](TerrainEditLayer& layer) noexcept {
        CHECK(layer.heightAlpha == 1.0f);
        CHECK(layer.weightAlpha == 1.0f);
        CHECK(layer.subtractiveLayers.IsEmpty());
        CHECK(layer.name == upperName);
    });
    CHECK(!scene.HasMerge());

    // 없는 GUID는 NotFound, 주인이 아닌 handle은 읽기 오류다(로그 없음 — 입력 조회).
    auto missing = SetTerrainEditLayerVisible(world, terrain, OpsMissingGuid(), false);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    auto missingOnly = ShowOnlyTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missingOnly);
    CHECK(missingOnly.Error() == ErrorCode::NotFound);
    auto notOwner = SetTerrainEditLayerVisible(world, scene.component, upper, false);
    REQUIRE(!notOwner);
    CHECK(notOwner.Error() == ErrorCode::TypeMismatch);
    CHECK(scene.logs.ToolWarnings() == warnings);
    CHECK(scene.logs.ToolErrors() == errors);
}

// 거부가 없는 조작은 잠긴 layer에도 된다: 잠금 풀기, 빼기 마커(UE 체크 칸도 잠금을 보지 않는다),
// None 이름 질의. Reorder는 내려놓는 자리를 보지 않는다(잠긴 layer 자리로 옮길 수 있다).
TEST(Terrain_EditLayerOpsLockedPositive) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    scene.SetLocked(OpsUpper, true);

    auto subtractive = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true);
    REQUIRE(subtractive);
    CHECK(subtractive.Value());
    CHECK(scene.TakeFullMerge());
    CHECK(OpsRefusal([&] { return CanRenameTerrainEditLayer(world, terrain, base, Name{}); }) ==
          TerrainEditLayerRefusal::None);

    auto moved = ReorderTerrainEditLayer(world, terrain, base, OpsUpper);
    REQUIRE(moved);
    CHECK(moved.Value());
    CHECK(scene.TakeFullMerge());
    const Guid baseLast[OpsLayerCount] = {OpsLayerGuid(OpsSplines), upper, base};
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, baseLast));

    auto unlocked = SetTerrainEditLayerLocked(world, terrain, upper, false);
    REQUIRE(unlocked);
    CHECK(unlocked.Value());
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        CHECK(!layer.locked);
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
    });
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 진행 중 InteractiveEdit가 있으면 조작은 아무것도 바꾸기 전에 Busy다. 같은 값이라 쓰지 않을
// 조작(이미 그 상태인 빼기 마커)도 편집 진입을 본다.
TEST(Terrain_EditLayerOpsBusyDuringInteractiveEdit) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, OpsLayerGuid(OpsSplines), upper};
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});

    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    const auto busy = [](const Result<bool>& result) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::Busy);
    };
    busy(ReorderTerrainEditLayer(world, terrain, upper, 0));
    busy(RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("Hills")));
    busy(SetTerrainEditLayerVisible(world, terrain, base, false));
    busy(SetTerrainEditLayerVisible(world, terrain, base, true));
    busy(SetTerrainEditLayerLocked(world, terrain, base, true));
    busy(SetTerrainEditLayerAlpha(world, terrain, base, TerrainToolTargetType::Weightmap,
                                  OpsHalfAlpha));
    busy(SetTerrainEditLayerSubtractive(world, terrain, base, OpsRock, true));
    busy(SetTerrainEditLayerSubtractive(world, terrain, base, OpsRock, false));
    busy(ShowOnlyTerrainEditLayer(world, terrain, base));
    busy(ShowAllTerrainEditLayers(world, terrain));
    REQUIRE(edit.Value().Cancel());

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    scene.ReadLayer(OpsBase, [](TerrainEditLayer& layer) noexcept {
        CHECK(layer.visible);
        CHECK(!layer.locked);
        CHECK(layer.weightAlpha == 1.0f);
        CHECK(layer.subtractiveLayers.IsEmpty());
    });
    CHECK(!scene.HasMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// editLayers의 null 항목·파괴된 layer는 불변식 위반이라 질의와 조작 모두 Error 하나와 오류다.
TEST(Terrain_EditLayerOpsBrokenStack) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);

    // 파괴된 layer: 논리 접근이 바로 닫혀 읽을 수 없다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), scene.layers[OpsSplines]));
    auto destroyed = SetTerrainEditLayerVisible(world, terrain, base, false);
    REQUIRE(!destroyed);
    CHECK(destroyed.Error() != ErrorCode::NotFound);
    CHECK(scene.logs.ToolErrors() == 1);
    auto query = CanCollapseAllTerrainEditLayers(world, terrain);
    REQUIRE(!query);
    CHECK(scene.logs.ToolErrors() == 2);

    // 다른 형 항목은 참조 배열 형 검사가 막아 만들 수 없다(그래서 시험하지 않는다).
    CHECK(!world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        return world.Objects().SetReferenceAt(world.Access(), terrain, owner.editLayers, OpsSplines,
                                              scene.component);
    }));

    // null 항목: InvalidArgument.
    REQUIRE(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        return world.Objects().SetReferenceAt(world.Access(), terrain, owner.editLayers, OpsSplines,
                                              ObjectHandle{});
    }));
    auto empty = ShowAllTerrainEditLayers(world, terrain);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolErrors() == 3);
    scene.ReadLayer(OpsBase, [](TerrainEditLayer& layer) noexcept { CHECK(layer.visible); });
    CHECK(!scene.HasMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
}

// Reorder는 원소 쓰기로 순서만 바꾸고(편집 소스 그대로) 전체 병합을 예약한다. 참조 기록으로
// 되돌리고 다시 적용할 수 있다.
TEST(Terrain_EditLayerOpsReorder) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, splines, upper};
    const Guid upperFirst[OpsLayerCount] = {upper, base, splines};
    const Guid baseLast[OpsLayerCount] = {upper, splines, base};
    const Guid upperMiddle[OpsLayerCount] = {splines, upper, base};
    const Guid editLayersField = OpsEditLayersField();
    REQUIRE(editLayersField != Guid{});

    UndoReferenceValue record(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoReferences(world.Objects(), world.Access(), scene.owner, editLayersField,
                                  record));

    auto moved = ReorderTerrainEditLayer(world, scene.owner, upper, 0);
    REQUIRE(moved);
    CHECK(moved.Value());
    CHECK(scene.TakeFullMerge());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperFirst));

    // 편집 소스는 GUID로 이어 그대로다.
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        CHECK(value.EditData()->layers.Size() == OpsLayerCount);
        CHECK(value.EditData()->layers[0].layerGuid == base);
    }));

    // 묶음은 새 순서로 열린다.
    TerrainDiscardChangeSink sink;
    {
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().LayerCount() == OpsLayerCount);
        for (usize index = 0; index < OpsLayerCount; ++index) {
            CHECK(edit.Value().LayerAt(index).state.layerGuid == upperFirst[index]);
        }
    }

    // 참조 기록 undo는 이전 순서로, 같은 기록을 다시 적용하면 redo다.
    Guid fields[] = {editLayersField};
    UndoReferenceValue* references[] = {&record};
    const UndoTarget targets[] = {{.object = scene.owner,
                                   .referenceFields = Span<const Guid>(fields),
                                   .references = Span<UndoReferenceValue* const>(references)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperFirst));

    // 위쪽으로 옮기기도 한 칸씩 민다.
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, base, OpsUpper));
    scene.Order(order);
    CHECK(OpsSameOrder(order, baseLast));
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, upper, OpsSplines));
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperMiddle));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Rename·보이기·잠그기·alpha·빼기 마커: 같은 값이면 쓰지 않고 예약도 없다. 결과에 영향을 주는
// 속성만 전체 병합을 예약한다.
TEST(Terrain_EditLayerOpsProperties) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Name hills = scene.fixture.Intern("Hills");

    auto renamed = RenameTerrainEditLayer(world, terrain, upper, hills);
    REQUIRE(renamed);
    CHECK(renamed.Value());
    // 대소문자만 바꿔도 바뀐 것이다. 글자까지 같으면 아니다.
    const ObjectHandle renamedLayer = OpsFindLayer(world, terrain, upper);
    auto recased = RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("HILLS"));
    REQUIRE(recased);
    CHECK(recased.Value() && OpsLayerNameText(world, renamedLayer, "HILLS"));
    auto restored = RenameTerrainEditLayer(world, terrain, upper, hills);
    REQUIRE(restored);
    CHECK(restored.Value() && OpsLayerNameText(world, renamedLayer, "Hills"));
    CHECK(!scene.HasMerge());
    scene.ReadLayer(OpsUpper,
                    [&](TerrainEditLayer& layer) noexcept { CHECK(layer.name == hills); });
    // None 이름도 받는다(UE SetName).
    auto cleared = RenameTerrainEditLayer(world, terrain, upper, Name{});
    REQUIRE(cleared);
    CHECK(cleared.Value());

    auto hidden = SetTerrainEditLayerVisible(world, terrain, upper, false);
    REQUIRE(hidden);
    CHECK(hidden.Value());
    CHECK(scene.TakeFullMerge());
    auto hiddenAgain = SetTerrainEditLayerVisible(world, terrain, upper, false);
    REQUIRE(hiddenAgain);
    CHECK(!hiddenAgain.Value());
    CHECK(!scene.HasMerge());

    auto locked = SetTerrainEditLayerLocked(world, terrain, upper, true);
    REQUIRE(locked);
    CHECK(locked.Value());
    CHECK(!scene.HasMerge());
    auto unlocked = SetTerrainEditLayerLocked(world, terrain, upper, false);
    REQUIRE(unlocked);
    CHECK(unlocked.Value());

    // alpha 경계 −1·0·1은 받는다(높이), weight 0·1도 받는다.
    const float heightAlphas[] = {-1.0f, 0.0f, 1.0f};
    for (const float alpha : heightAlphas) {
        auto set = SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                            alpha);
        REQUIRE(set);
        CHECK(set.Value());
        CHECK(scene.TakeFullMerge());
        scene.ReadLayer(
            OpsUpper, [&](TerrainEditLayer& layer) noexcept { CHECK(layer.heightAlpha == alpha); });
    }

    auto sameAlpha =
        SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap, 1.0f);
    REQUIRE(sameAlpha);
    CHECK(!sameAlpha.Value());
    auto weight =
        SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap, 0.0f);
    REQUIRE(weight);
    CHECK(weight.Value());
    CHECK(scene.TakeFullMerge());
    scene.ReadLayer(OpsUpper,
                    [](TerrainEditLayer& layer) noexcept { CHECK(layer.weightAlpha == 0.0f); });

    // 빼기 마커는 asset id 정렬 자리에 넣고 뺀다. 이미 그 상태면 바뀌지 않는다.
    const AssetId inserts[] = {OpsSand, OpsRock, OpsGrass};
    for (const AssetId& paint : inserts) {
        auto set = SetTerrainEditLayerSubtractive(world, terrain, upper, paint, true);
        REQUIRE(set);
        CHECK(set.Value());
        CHECK(scene.TakeFullMerge());
    }

    auto again = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true);
    REQUIRE(again);
    CHECK(!again.Value());
    auto removed = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsGrass, false);
    REQUIRE(removed);
    CHECK(removed.Value());
    auto absent = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsGrass, false);
    REQUIRE(absent);
    CHECK(!absent.Value());
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        REQUIRE(layer.subtractiveLayers.Size() == 2);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
        CHECK(layer.subtractiveLayers[1].asset == OpsSand);
        CHECK(layer.Validate());
    });
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Show Only·Show All은 잠긴 layer도 바꾸고(UE) 바뀌는 layer만 쓴다.
TEST(Terrain_EditLayerOpsShowOnlyAndAll) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    scene.SetLocked(OpsUpper, true);
    scene.SetLocked(OpsSplines, true);

    auto only = ShowOnlyTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase));
    REQUIRE(only);
    CHECK(only.Value());
    CHECK(scene.TakeFullMerge());
    for (usize index = 0; index < OpsLayerCount; ++index) {
        scene.ReadLayer(index, [&](TerrainEditLayer& layer) noexcept {
            CHECK(layer.visible == (index == OpsBase));
        });
    }

    auto onlyAgain = ShowOnlyTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase));
    REQUIRE(onlyAgain);
    CHECK(!onlyAgain.Value());
    CHECK(!scene.HasMerge());

    auto all = ShowAllTerrainEditLayers(world, scene.owner);
    REQUIRE(all);
    CHECK(all.Value());
    CHECK(scene.TakeFullMerge());
    for (usize index = 0; index < OpsLayerCount; ++index) {
        scene.ReadLayer(index, [](TerrainEditLayer& layer) noexcept { CHECK(layer.visible); });
    }

    auto allAgain = ShowAllTerrainEditLayers(world, scene.owner);
    REQUIRE(allAgain);
    CHECK(!allAgain.Value());

    // 잠긴 layer만 숨기기를 조작 함수로 하면 거부한다(메뉴 규칙) — Show Only와 다르다.
    auto hide = SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false);
    REQUIRE(!hide);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 보이기를 바꾼 뒤 예약을 처리한 병합 결과는 같은 layer 상태의 직접 병합과 같다. spline layer는
// height alpha 평면이 없다(처리도 alpha 0 평면으로 읽는다 — 묶음 읽기와 같은 규칙).
TEST(Terrain_EditLayerOpsMergeMatchesDirect) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsNoPaintLayers paintLayers;
    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    const auto mergedMatchesDirect = [&](Array<uint16>& merged, const Guid& top) noexcept {
        REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers,
                                           TerrainTestCollision(), world.Access()));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        Array<uint16> direct(TerrainAllocator());
        REQUIRE(merged.TryResize(OpsVertices));
        REQUIRE(direct.TryResize(OpsVertices));
        REQUIRE(edit.Value().Data().ReadMergedHeights(whole, merged.View()));
        REQUIRE(edit.Value().Data().ReadCombinedHeights(top, whole, direct.View()));
        CHECK(OpsSameHeights(merged, direct));
    };

    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    Array<uint16> shown(TerrainAllocator());
    mergedMatchesDirect(shown, OpsLayerGuid(OpsUpper));

    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false));
    CHECK(scene.HasMerge());
    Array<uint16> hidden(TerrainAllocator());
    mergedMatchesDirect(hidden, OpsLayerGuid(OpsUpper));
    CHECK(!scene.HasMerge());
    REQUIRE(hidden.Size() == OpsVertices);
    CHECK(!OpsSameHeights(shown, hidden));
    CHECK(hidden[0] == OpsBaseHeight);

    // Reorder 뒤(spline layer가 맨 위 — alpha 0 평면)도 처리 결과가 직접 병합과 같다.
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), true));
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), 0));
    CHECK(scene.HasMerge());
    Array<uint16> reordered(TerrainAllocator());
    mergedMatchesDirect(reordered, OpsLayerGuid(OpsSplines));
    CHECK(!scene.HasMerge());
    CHECK(OpsSameHeights(shown, reordered));

    // Clear(높이) 뒤도 처리 결과가 직접 병합과 같다(Upper 높이가 빠진다).
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                  TerrainEditLayerClearTargets::Heightmap, discard));
    CHECK(scene.HasMerge());
    Array<uint16> cleared(TerrainAllocator());
    mergedMatchesDirect(cleared, OpsLayerGuid(OpsSplines));
    REQUIRE(cleared.Size() == OpsVertices);
    CHECK(cleared[0] == OpsBaseHeight);
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::ops_tests_file
#endif
