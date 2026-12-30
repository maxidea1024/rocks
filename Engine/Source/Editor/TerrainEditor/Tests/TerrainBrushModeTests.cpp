// 지형 편집 모드의 붓 종류 시험이다(Docs/Design/Terrain 8.9.4절 — 에디터 데이터 빌드): 도구마다의
// 붓 기억, 그림 붓의 표시와 적용, 따라 돌기, 그림이 없거나 바뀐 때, 회전 명령, Component 붓.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <Input/InputEvent.h>
#include <TerrainEditor/TerrainEditorBrushImages.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/Brush/TerrainImagePlacement.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::brush_mode_tests_file {

using namespace sculpt_mode_support;

namespace {

constexpr StringView BrushTestStampPath = "/Game/Terrain/Stamp";
constexpr AssetId BrushTestStampId{Guid{0x62727573687374ull, 1}};
constexpr IntVec2 BrushTestSize{4, 4};
constexpr uint8 BrushTestWhite[] = {255, 255, 255, 255, 255, 255, 255, 255,
                                    255, 255, 255, 255, 255, 255, 255, 255};
constexpr uint8 BrushTestBlack[16] = {};
// 붓 반경의 정점 수다(300 cm / 100 cm).
constexpr double BrushTestRadius = 3.0;

struct BrushScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    // 흰 그림을 설정하고 kind 붓을 켠다.
    bool StartImage(AssetEnv& env, TerrainBrushKind kind) noexcept {
        return StartSculpt(env) &&
               tools.setup.MakeTexture(BrushTestStampPath, BrushTestStampId, BrushTestSize,
                                       BrushTestWhite) &&
               SetTexture(BrushTestStampId) && Mode()->SetBrushKind(kind) && Settle();
    }

    // 원형 붓으로 보이는 것이다. 없으면 빈 값과 시험 실패다.
    TerrainBrushDisplay Round() noexcept {
        CHECK(Shown().circle);
        return Shown().circle ? *Shown().circle : TerrainBrushDisplay{};
    }

    // 지금 보이는 그림이 붓 가운데에 angle로 찍은 자리인지다.
    bool IsTurned(double angle) noexcept {
        const TerrainBrushDisplay shown = Round();
        const TerrainImagePlacement expected = TerrainImagePlacement::Stamp(
            BrushTestSize, shown.placement.center, BrushTestRadius, angle);
        const Vec2d missX = shown.placement.axisX - expected.axisX;
        const Vec2d missY = shown.placement.axisY - expected.axisY;
        constexpr double Tolerance = 1.0e-4;
        return math::Abs(missX.x) < Tolerance && math::Abs(missX.y) < Tolerance &&
               math::Abs(missY.x) < Tolerance && math::Abs(missY.y) < Tolerance;
    }

    void HoverAfter(IntVec2 key, double seconds) noexcept {
        clock.Advance(seconds);
        Hover(At(key));
    }
};

} // namespace

// 도구마다 마지막 붓을 기억하고, 모드를 껐다 켜도 남는다. 쓸 수 없는 붓은 받지 않는다.
TEST(TerrainBrushMode_ToolsRememberBrushes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(mode.BrushKind() == TerrainBrushKind::Circle);
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Component));
    REQUIRE(mode.SetTool(TerrainToolKind::Erase));
    CHECK(mode.BrushKind() == TerrainBrushKind::Circle);
    CHECK(!mode.SetBrushKind(TerrainBrushKind::Alpha));
    CHECK(mode.SetBrushKind(TerrainBrushKind::Circle));
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    CHECK(!mode.SetBrushKind(TerrainBrushKind::Component));
    CHECK(mode.BrushKind() == TerrainBrushKind::Circle);
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Pattern));
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    CHECK(!mode.SetBrushKind(TerrainBrushKind::Circle));

    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    REQUIRE(scene.Settle());
    REQUIRE(mode.SetTool(TerrainToolKind::Sculpt));
    CHECK(mode.BrushKind() == TerrainBrushKind::Component);
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    CHECK(mode.BrushKind() == TerrainBrushKind::Pattern);
    CHECK(scene.HasNoLogs());
}

// 누르는 동안 붓을 바꾸면 그때까지의 것이 undo 하나로 남는다.
TEST(TerrainBrushMode_ChangeEndsPress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    const int32 pressed = scene.Height();
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    CHECK(!scene.Level().IsOpen() && scene.Level().UndoCount() == undo + 1);
    scene.Drag(scene.At(IntVec2(1, 0)));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.Height() == pressed && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.HasNoLogs());
}

TEST(TerrainBrushMode_AlphaStamps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Alpha));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    scene.Hover(scene.At(IntVec2(0, 0)));
    const TerrainBrushDisplay shown = scene.Round();
    CHECK(shown.canPaint && shown.image && shown.falloff == 0.0f);
    CHECK(shown.placement.size == BrushTestSize && !shown.placement.repeats);
    CHECK(scene.IsTurned(0.0));

    // 그림 객체가 같아야 화면이 텍스처를 다시 올리지 않는다.
    scene.Hover(scene.At(IntVec2(1, 0)));
    CHECK(scene.Round().image == shown.image);

    const int32 before = scene.Height();
    const int32 outside = scene.Height(IntVec2(9, 3));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Height() > before);
    CHECK(scene.Height(IntVec2(9, 3)) == outside);
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Height() == before);

    // 검은 그림은 아무것도 올리지 않는다. 바뀐 패키지는 알림 뒤 다시 읽는다.
    REQUIRE(scene.Settle());
    REQUIRE(scene.tools.setup.WriteTexture(BrushTestStampId, BrushTestSize, BrushTestBlack));
    scene.tools.setup.services.NotifyPackagesChanged(Span<const AssetId>(&BrushTestStampId, 1));
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    CHECK(!(scene.Round().image == shown.image));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Height() == before);
    CHECK(scene.HasNoLogs());
}

// 0.5정점 넘게 움직일 때마다 움직인 방향으로 돈다. 지나가는 동안에도 돌고, 10분의 1초면 다 돈다.
TEST(TerrainBrushMode_AlphaFollowsPointer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Alpha));
    constexpr double Quarter = 0.5 * math::Pi<double>;
    scene.HoverAfter(IntVec2(0, 0), 1.0);
    scene.HoverAfter(IntVec2(1, 0), 1.0);
    CHECK(scene.IsTurned(0.0));
    scene.HoverAfter(IntVec2(1, 1), 0.05);
    CHECK(scene.IsTurned(-0.5 * Quarter));
    scene.HoverAfter(IntVec2(1, 0), 1.0);
    CHECK(scene.IsTurned(Quarter));

    // 누른 자리는 각도를 바꾸지 않고, 끌면 이어서 돈다.
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    CHECK(scene.IsTurned(Quarter));
    scene.clock.Advance(1.0);
    scene.Drag(scene.At(IntVec2(0, 0)));
    scene.Tick(0.01);
    CHECK(scene.IsTurned(math::Pi<double>));
    scene.Release(scene.At(IntVec2(0, 0)));

    // 화면을 나갔다 온 자리는 방향이 아니다.
    scene.Hover({});
    scene.HoverAfter(IntVec2(0, 1), 1.0);
    CHECK(scene.IsTurned(math::Pi<double>));

    // 따라 돌지 않으면 설정한 각도다.
    REQUIRE(scene.SetImage([](TerrainBrushImageValues& values) noexcept {
        values.followsStroke = false;
        values.rotation = 90.0f;
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.IsTurned(Quarter));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainBrushMode_PatternDisplay) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Pattern));
    // Circle의 모양 단추는 Pattern에 듣지 않는다.
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept {
        values.brushShape = TerrainBrushShape::Tip;
        values.brushFalloff = 0.25f;
    }));
    REQUIRE(scene.Settle());
    scene.Hover(scene.At(IntVec2(0, 0)));
    const TerrainBrushDisplay shown = scene.Round();
    CHECK(shown.image && shown.placement.repeats);
    CHECK(shown.shape == TerrainBrushShape::Smooth && shown.falloff == 0.25f);
    // scale 0.5면 정점 하나에 texel 둘이다.
    CHECK(math::Abs(shown.placement.axisX.x - 2.0) < 1.0e-6);
    const int32 before = scene.Height();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.Height() > before);
    CHECK(scene.HasNoLogs());
}

// 그림이 없으면 까닭을 알리고 붓은 칠할 수 없는 색이다. 읽지 못한 까닭은 한 번만 남긴다.
TEST(TerrainBrushMode_NeedsImage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    // 시험 프로젝트에는 엔진의 기본 붓 텍스처가 없다. Circle은 텍스처를 읽지 않는다.
    CHECK(mode.Block() == TerrainEditBlock::None && scene.HasNoLogs());
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Alpha));
    CHECK(mode.Block() == TerrainEditBlock::NoBrushImage);
    scene.Hover(scene.At(IntVec2(0, 0)));
    CHECK(!scene.Round().canPaint && !scene.Round().image);
    const int32 before = scene.Height();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::NoBrushImage);
    CHECK(scene.Height() == before);
    CHECK(scene.tools.setup.EditorErrors() == 1);

    // 텍스처를 고르면 바로 쓴다. 비우면 오류가 아니라 고르지 않은 것이다.
    REQUIRE(scene.tools.setup.MakeTexture(BrushTestStampPath, BrushTestStampId, BrushTestSize,
                                          BrushTestWhite));
    REQUIRE(scene.SetTexture(BrushTestStampId) && scene.Settle());
    CHECK(mode.Block() == TerrainEditBlock::None && scene.Round().canPaint);
    REQUIRE(scene.SetTexture(AssetId{}) && scene.Settle());
    CHECK(mode.Block() == TerrainEditBlock::NoBrushImage && !scene.Round().canPaint);
    CHECK(scene.tools.setup.EditorErrors() == 1);

    // 그림을 쓰지 않는 붓과 도구는 막히지 않는다. layer의 까닭이 그림보다 앞선다.
    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), true));
    CHECK(mode.Block() == TerrainEditBlock::LayerLocked);
    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), false));
    REQUIRE(mode.SetTool(TerrainToolKind::Erase));
    CHECK(mode.Block() == TerrainEditBlock::None);
}

// 붓 텍스처가 바뀌면 포인터가 멈춰 있어도 보이는 그림을 다시 읽는다.
TEST(TerrainBrushMode_TextureChangeRefreshes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Alpha));
    scene.Hover(scene.At(IntVec2(0, 0)));
    const SharedPtr<const TerrainBrushImage> first = scene.Round().image;
    REQUIRE(first);
    REQUIRE(scene.Settle());
    CHECK(scene.Round().image == first);
    scene.tools.setup.service.BrushImages().PackagesChanged(
        Span<const AssetId>(&BrushTestStampId, 1));
    REQUIRE(scene.Settle());
    CHECK(scene.Round().image && !(scene.Round().image == first));
}

// 서비스는 마지막 그림을 기억하고, 그 패키지가 바뀌거나 무엇이 바뀌었는지 모르면 다시 읽는다.
TEST(TerrainBrushMode_ImagesAreRemembered) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Alpha));
    TerrainEditorBrushImages& images = scene.tools.setup.service.BrushImages();
    const auto find = [&](TerrainImageChannel channel) noexcept {
        return images.Find(BrushTestStampId, channel);
    };
    const SharedPtr<const TerrainBrushImage> first = find(TerrainImageChannel::Red);
    REQUIRE(first);
    CHECK(find(TerrainImageChannel::Red) == first);
    const AssetId other{Guid{0x6f74686572ull, 1}};
    images.PackagesChanged(Span<const AssetId>(&other, 1));
    CHECK(find(TerrainImageChannel::Red) == first);
    images.PackagesChanged(Span<const AssetId>(&BrushTestStampId, 1));
    const SharedPtr<const TerrainBrushImage> second = find(TerrainImageChannel::Red);
    CHECK(second && !(second == first));
    images.PackagesChanged({});
    CHECK(!(find(TerrainImageChannel::Red) == second));
    CHECK(find(TerrainImageChannel::Alpha));
    CHECK(!images.Find(AssetId{}, TerrainImageChannel::Red));
    CHECK(scene.HasNoLogs());

    // 텍스처가 아닌 에셋은 한 번만 알린다.
    REQUIRE(
        scene.tools.setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    CHECK(!images.Find(OpsGrass, TerrainImageChannel::Red));
    CHECK(!images.Find(OpsGrass, TerrainImageChannel::Red));
    CHECK(scene.tools.setup.EditorErrors() == 1);
}

TEST(TerrainBrushMode_RotationCommands) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartImage(env, TerrainBrushKind::Alpha));
    const SharedPtr<const ui::CommandList> list = scene.Mode()->Commands();
    REQUIRE(list);
    const auto canRotate = [&]() noexcept {
        return list->IsEnabled(TerrainIncreaseBrushRotationCommand) &&
               list->IsEnabled(TerrainDecreaseBrushRotationCommand);
    };
    // 따라 도는 동안에는 이 각도를 쓰지 않는다.
    CHECK(!canRotate());
    REQUIRE(scene.SetImage(
        [](TerrainBrushImageValues& values) noexcept { values.followsStroke = false; }));
    CHECK(canRotate());
    const usize undo = scene.Settings().UndoCount();
    CHECK(list->Execute(TerrainIncreaseBrushRotationCommand));
    CHECK(scene.ImageValues().rotation == 10.0f);
    CHECK(list->Execute(TerrainDecreaseBrushRotationCommand));
    CHECK(list->Execute(TerrainDecreaseBrushRotationCommand));
    CHECK(scene.ImageValues().rotation == -10.0f);
    CHECK(scene.Settings().UndoCount() == undo + 3);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Brush Rotation"));

    // 끝에 닿은 뒤에는 기록이 없다.
    REQUIRE(
        scene.SetImage([](TerrainBrushImageValues& values) noexcept { values.rotation = 180.0f; }));
    const usize full = scene.Settings().UndoCount();
    CHECK(list->Execute(TerrainIncreaseBrushRotationCommand));
    CHECK(scene.ImageValues().rotation == 180.0f && scene.Settings().UndoCount() == full);

    // World 자리의 Pattern과 그림 없는 붓에는 이 각도가 없다.
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Pattern));
    CHECK(canRotate());
    REQUIRE(scene.SetImage(
        [](TerrainBrushImageValues& values) noexcept { values.usesWorldSpace = true; }));
    CHECK(!canRotate());
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Circle));
    CHECK(!canRotate());
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    CHECK(!canRotate());
}

TEST(TerrainBrushMode_ComponentBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    scene.Hover(scene.At(IntVec2(1, 0)));
    CHECK(!scene.Shown().circle && scene.Shown().brushComponents.Count() == 1);
    CHECK(scene.Shown().brushComponents.Contains(scene.tools.Component(IntVec2(1, 0))));
    CHECK(scene.Shown().canPaintComponents);

    // 칸 안의 모든 정점이 같은 만큼 오른다. 나누어 가진 줄은 설정을 따른다.
    const int32 inside = scene.Height(IntVec2(10, 3));
    const int32 corner = scene.Height(IntVec2(8, 1));
    const int32 border = scene.Height(IntVec2(7, 3));
    const int32 outside = scene.Height(IntVec2(5, 3));
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    const int32 raised = scene.Height(IntVec2(10, 3)) - inside;
    CHECK(raised > 0 && scene.Height(IntVec2(8, 1)) - corner == raised);
    CHECK(scene.Height(IntVec2(7, 3)) - border == raised);
    CHECK(scene.Height(IntVec2(5, 3)) == outside);
    REQUIRE(scene.Level().Undo());
    REQUIRE(scene.SetIncludesBorder(false) && scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.Height(IntVec2(8, 1)) - corner == raised);
    CHECK(scene.Height(IntVec2(7, 3)) == border);

    // 고칠 수 없으면 표시도 알린다.
    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), true));
    scene.Hover(scene.At(IntVec2(1, 0)));
    CHECK(!scene.Shown().canPaintComponents);
    CHECK(scene.HasNoLogs());
}

// 크기 키와 끌기는 칸 수를 바꾼다. 감쇠는 보이지 않으므로 바뀌지 않는다.
TEST(TerrainBrushMode_ComponentBrushSize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BrushScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Component));
    const SharedPtr<const ui::CommandList> list = scene.Mode()->Commands();
    REQUIRE(list);
    scene.Hover(scene.At(IntVec2(1, 0)));
    CHECK(list->Process({.key = input::Key::RightBracket}, false));
    CHECK(scene.ComponentBrush() == 2 && scene.Values().brushRadius == SculptTestRadius);
    CHECK(scene.Shown().brushComponents.Count() > 1);
    CHECK(!list->Process({.key = input::Key::RightBracket, .shift = true, .control = true}, false));
    // 세기는 어느 붓에나 있다.
    CHECK(list->Process({.key = input::Key::RightBracket, .control = true}, false));

    REQUIRE(scene.Settle());
    REQUIRE(scene.Press(scene.SizingAt()));
    scene.Drag(scene.SizingAt(Vec2d(5.0, 0.0)));
    scene.Drag(scene.SizingAt(Vec2d(5.0, -9.0)));
    scene.Release(scene.SizingAt(Vec2d(5.0, -9.0)));
    CHECK(scene.ComponentBrush() == 3 && scene.Values().brushFalloff == 0.5f);

    // Alpha에도 감쇠가 없지만 반경은 있다.
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Alpha));
    CHECK(!list->Process({.key = input::Key::RightBracket, .shift = true, .control = true}, false));
    CHECK(list->Process({.key = input::Key::RightBracket}, false));
    CHECK(scene.Values().brushRadius > SculptTestRadius && scene.ComponentBrush() == 3);
}

} // namespace rocks::test::terrain_editor::brush_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
