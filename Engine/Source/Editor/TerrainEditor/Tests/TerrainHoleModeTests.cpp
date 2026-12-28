// Visibility 도구의 시험이다(Docs/Design/Terrain 8.9.6절 — 에디터 데이터 빌드): 구멍 내기와 메우기,
// 구멍을 보일 수 없는 자리, 머티리얼의 차례와 바뀐 패키지, 잠긴 layer, 선택 영역, 표시와 세기 키.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainEditor/TerrainEditorHoleMasks.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

#include "TerrainHoleMaterialTestSupport.h"

namespace rocks::test::terrain_editor::hole_mode_tests_file {

using namespace sculpt_mode_support;
using namespace hole_material_support;

namespace {

constexpr int32 HoleOpen = 255;

struct HoleModeScene : SculptModeScene {
    explicit HoleModeScene(AssetEnv& env) noexcept : SculptModeScene(env) {
        tools.setup.level.extraTypes = &RegisterHoleTypes;
        tools.withHoleLayer = true;
    }

    // 두 머티리얼을 만들고 지형에 ground를 준 뒤 Visibility 도구를 켠다.
    bool StartHoles(AssetEnv& env, const AssetId& ground = HoleMaskedId) noexcept {
        return StartSculpt(env) &&
               MakeHoleMaterial(tools.setup, HoleMaskedPath, HoleMaskedId, true) &&
               MakeHoleMaterial(tools.setup, HoleSolidPath, HoleSolidId, false) &&
               SetGroundMaterial(tools.setup, Owner(), ground) &&
               Mode()->SetTool(TerrainToolKind::Visibility) && Settle();
    }

    // 정점의 병합된 구멍 weight다.
    int32 Hole(IntVec2 vertex = SculptTestVertex) noexcept {
        uint8 weight = 0;
        TerrainDiscardChangeSink discard;
        auto edit =
            TerrainWorldEdit::Open(tools.setup.GetWorld(), tools.guid, {vertex, vertex}, discard);
        CHECK(edit);
        if (edit) {
            CHECK(edit.Value().Data().ReadMergedWeights(EngineTerrainHoleLayerId, {vertex, vertex},
                                                        Span<uint8>(&weight, 1)));
        }

        return weight;
    }

    bool CanPaint() noexcept {
        CHECK(Shown().circle);
        return Shown().circle && Shown().circle->canPaint;
    }

    // key 칸의 component가 쓰는 덮어쓰기 머티리얼이다.
    bool Override(IntVec2 key, const AssetId& material, const AssetId& hole) noexcept {
        return tools.setup.GetWorld()
            .With<TerrainComponent>(tools.Component(key),
                                    [&](TerrainComponent& component) noexcept {
                                        component.overrideMaterial.asset = material;
                                        component.overrideHoleMaterial.asset = hole;
                                    })
            .IsOk();
    }

    bool CanShow(IntVec2 key) noexcept {
        const ObjectHandle component = tools.Component(key);
        return tools.setup.service.HoleMasks().CanShowHoles(
            tools.setup.GetWorld(), Span<const ObjectHandle>(&component, 1));
    }
};

} // namespace

// 구멍 위의 누름도 지형을 맞혀 다시 메운다. 멈춘 채로는 적용하지 않는다.
TEST(TerrainHoleMode_DigsAndFills) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HoleModeScene scene(env);
    REQUIRE(scene.StartHoles(env));
    CHECK(scene.Hole() == 0);
    const int32 height = scene.Height();
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(scene.Hole() == HoleOpen);
    CHECK(!scene.Mode()->NeedsTick());
    scene.Drag(scene.At(IntVec2(1, 0)));
    CHECK(scene.Mode()->NeedsTick());
    scene.Tick(0.01);
    CHECK(scene.Hole(IntVec2(10, 3)) == HoleOpen);
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Visibility"));
    CHECK(scene.Height() == height && scene.Hole(IntVec2(17, 3)) == 0);

    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(scene.CanPaint());
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(0, 0))));
    scene.Release(scene.ShiftAt(IntVec2(0, 0)));
    CHECK(scene.Hole() == 0 && scene.Hole(IntVec2(10, 3)) == HoleOpen);
    CHECK(scene.Level().UndoCount() == undo + 2);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Hole() == HoleOpen);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Hole() == 0 && scene.Hole(IntVec2(10, 3)) == 0);
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(scene.Hole() == HoleOpen);
    CHECK(scene.blocks.IsEmpty() && scene.HasNoLogs());
}

// 맞지 않는 자리에서 누르면 놓을 때 까닭을 보이고, 끄는 동안에는 그 자리만 건너뛴다.
TEST(TerrainHoleMode_NeedsMaskNode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HoleModeScene scene(env);
    REQUIRE(scene.StartHoles(env, HoleSolidId));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    CHECK(scene.Mode()->HasHolelessComponents());
    const usize undo = scene.Level().UndoCount();
    for (const bool isShift : {false, true}) {
        const EditorViewportPointer pointer =
            isShift ? scene.ShiftAt(IntVec2(0, 0)) : scene.At(IntVec2(0, 0));
        scene.Hover(pointer);
        CHECK(!scene.CanPaint());
        scene.blocks.Clear();
        REQUIRE(scene.Press(pointer));
        CHECK(scene.blocks.IsEmpty());
        scene.Release(pointer);
        REQUIRE(scene.blocks.Size() == 1);
        CHECK(scene.blocks[0] == TerrainEditBlock::NoHoleMaterial);
    }

    CHECK(scene.Level().UndoCount() == undo && scene.Hole() == 0);
    // 높이를 고치는 도구는 머티리얼을 보지 않는다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Sculpt));
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(scene.CanPaint() && !scene.Mode()->NeedsTick());

    // 가운데 칸만 맞지 않는다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility));
    REQUIRE(SetGroundMaterial(scene.tools.setup, scene.Owner(), HoleMaskedId));
    REQUIRE(scene.Override(IntVec2(1, 0), HoleSolidId, {}));
    CHECK(scene.Mode()->HasHolelessComponents());
    scene.blocks.Clear();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Tick(0.01);
    CHECK(!scene.CanPaint() && scene.Hole(IntVec2(10, 3)) == 0);
    scene.Drag(scene.At(IntVec2(2, 0)));
    scene.Tick(0.01);
    CHECK(scene.CanPaint());
    scene.Release(scene.At(IntVec2(2, 0)));
    CHECK(scene.Hole() == HoleOpen && scene.Hole(IntVec2(17, 3)) == HoleOpen);
    CHECK(scene.Hole(IntVec2(10, 3)) == 0);
    CHECK(scene.Level().UndoCount() == undo + 1 && scene.blocks.IsEmpty());
    CHECK(scene.HasNoLogs());
}

// 칠 제한이 막은 component에는 구멍을 내지 않고, 붓이 그것을 알린다.
TEST(TerrainHoleMode_PaintingRestriction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HoleModeScene scene(env);
    REQUIRE(scene.StartHoles(env));
    const auto restrict = [&](TerrainPaintingRestriction restriction) noexcept {
        return scene.SetPaint([restriction](TerrainPaintValues& values) noexcept {
            values.restriction = restriction;
        }) && scene.Settle();
    };
    REQUIRE(restrict(TerrainPaintingRestriction::ExistingOnly));
    const usize undo = scene.Level().UndoCount();
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(!scene.CanPaint());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Hole() == 0 && scene.Level().UndoCount() == undo && scene.blocks.IsEmpty());

    REQUIRE(restrict(TerrainPaintingRestriction::None));
    CHECK(scene.CanPaint());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Hole() == HoleOpen);
    REQUIRE(restrict(TerrainPaintingRestriction::ExistingOnly));
    CHECK(scene.CanPaint());
}

TEST(TerrainHoleMode_MaterialOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HoleModeScene scene(env);
    REQUIRE(scene.StartHoles(env));
    ServiceTerrainScene& setup = scene.tools.setup;
    const IntVec2 key(0, 0);
    CHECK(scene.CanShow(key));
    REQUIRE(scene.Override(key, HoleSolidId, {}));
    CHECK(!scene.CanShow(key) && scene.CanShow(IntVec2(1, 0)));
    const auto setProxyHole = [&](const AssetId& material) noexcept {
        return setup.GetWorld()
            .With<TerrainProxy>(
                scene.Owner(),
                [&](TerrainProxy& proxy) noexcept { proxy.terrainHoleMaterial.asset = material; })
            .IsOk();
    };
    REQUIRE(setProxyHole(HoleMaskedId));
    CHECK(scene.CanShow(key));
    REQUIRE(scene.Override(key, HoleMaskedId, HoleSolidId));
    CHECK(!scene.CanShow(key));

    // 비어 있으면 엔진 기본 머티리얼이라 맞지 않는다.
    REQUIRE(scene.Override(key, {}, {}) && setProxyHole({}));
    REQUIRE(SetGroundMaterial(setup, scene.Owner(), {}));
    CHECK(!scene.CanShow(key));
    CHECK(setup.service.HoleMasks().CanShowHoles(setup.GetWorld(), {}));
    const ObjectHandle nothing{};
    CHECK(!setup.service.HoleMasks().CanShowHoles(setup.GetWorld(),
                                                  Span<const ObjectHandle>(&nothing, 1)));

    // 답을 기억한다. 패키지가 바뀌었다는 알림이 오면 다시 보고, 모드도 붓과 패널을 다시 본다.
    REQUIRE(SetGroundMaterial(setup, scene.Owner(), HoleSolidId));
    CHECK(!scene.CanShow(key));
    REQUIRE(AddHoleNode(setup, HoleSolidId) && scene.Settle());
    CHECK(!scene.CanShow(key));
    setup.services.NotifyPackagesChanged({});
    CHECK(scene.Mode()->NeedsTick());
    REQUIRE(scene.Settle());
    CHECK(scene.CanShow(key) && !scene.Mode()->HasHolelessComponents());

    // 읽지 못한 머티리얼은 한 번만 알린다.
    CHECK(scene.HasNoLogs());
    REQUIRE(SetGroundMaterial(setup, scene.Owner(), HoleMissingId));
    CHECK(!scene.CanShow(key) && !scene.CanShow(key));
    CHECK(setup.EditorWarnings() == 1 && setup.EditorErrors() == 0);
    setup.services.NotifyPackagesChanged({});
    REQUIRE(scene.Settle());
    CHECK(!scene.CanShow(key));
    CHECK(setup.EditorWarnings() == 1 && setup.EditorErrors() == 0);
}

TEST(TerrainHoleMode_LayerRegionAndKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HoleModeScene scene(env);
    REQUIRE(scene.StartHoles(env));
    TerrainEditMode& mode = *scene.Mode();
    const SharedPtr<const ui::CommandList> list = mode.Commands();
    REQUIRE(list);
    // 세기는 쓰지 않고, 크기와 감쇠는 다른 붓과 같다.
    CHECK(!list->Process({.key = input::Key::RightBracket, .control = true}, false));
    CHECK(list->Process({.key = input::Key::RightBracket}, false));
    CHECK(scene.Values().brushRadius > SculptTestRadius);
    REQUIRE(scene.Settings().Undo() && scene.Settle());

    // 영역은 보이지 않지만 붓은 그 안만 뚫는다(UE).
    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.invertsRegion = false; }));
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(!scene.Shown().tool.showRegion && !scene.Shown().tool.useMask);
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Hole() == HoleOpen && scene.Hole(IntVec2(4, 3)) == 0);

    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), true));
    CHECK(mode.Block() == TerrainEditBlock::LayerLocked);
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(0, 0))));
    scene.Release(scene.ShiftAt(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked && scene.Hole() == HoleOpen);
}

} // namespace rocks::test::terrain_editor::hole_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
