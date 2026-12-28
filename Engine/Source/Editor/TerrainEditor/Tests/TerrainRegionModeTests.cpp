// 선택 영역의 도구(Mask)와 undo의 시험이다(Docs/Design/Terrain 8.9.6절 — 에디터 데이터 빌드):
// 칠하기와 빼기, 누름 하나의 undo, 여러 칸을 지나는 끌기, 취소, 잠긴 layer, 비우기, component를
// 지울 때의 영역, 사라진 지형.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Terrain/World/TerrainSelection.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainDeleteTool.h"
#include "../Private/Tools/TerrainRegionRecord.h"
#include "../Private/Tools/TerrainRegionStep.h"
#include "../Private/Tools/TerrainToolStroke.h"
#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::region_mode_tests_file {

using namespace sculpt_mode_support;

namespace {

// 시험 지형의 끝 정점이다.
constexpr IntVec2 RegionLast{ToolSceneCountX * PartsQuads, ToolSceneCountY* PartsQuads};
constexpr usize RegionVertexCount =
    static_cast<usize>(RegionLast.x + 1) * static_cast<usize>(RegionLast.y + 1);

struct RegionValues {
    float values[RegionVertexCount] = {};

    float At(int32 x, int32 y) const noexcept {
        return values[static_cast<usize>(y) * static_cast<usize>(RegionLast.x + 1) +
                      static_cast<usize>(x)];
    }

    bool operator==(const RegionValues&) const noexcept = default;
};

RegionValues ReadRegionValues(const TerrainSelection& selection) noexcept {
    RegionValues read;
    CHECK(selection.ReadRegion(IntVec2(0, 0), RegionLast,
                               Span<float>(read.values, RegionVertexCount)));
    return read;
}

struct RegionModeScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    bool StartRegion(AssetEnv& env) noexcept {
        return StartSculpt(env) && Mode()->SetTool(TerrainToolKind::Mask) && Settle();
    }

    RegionValues Region() noexcept {
        return ReadRegionValues(tools.Selection());
    }
};

// 도구 하나로 key 칸을 누르고 놓는다.
bool ClickCell(ToolScene& scene, TerrainTool& tool, IntVec2 key) noexcept {
    TerrainToolStroke stroke(*scene.target);
    const Optional<TerrainToolHit> hit = tool.Locate(*scene.target, ToolScene::CellRay(key));
    if (!hit || !stroke.Begin(tool, *hit, 1)) {
        return false;
    }

    stroke.End();
    return true;
}

} // namespace

// 영역은 레벨의 내용이 아니다. undo는 레벨 기록부에 남지만 레벨은 바뀌지 않는다.
TEST(TerrainRegionMode_PaintsAndUndoes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionModeScene scene(env);
    REQUIRE(scene.StartRegion(env));
    REQUIRE(scene.SetWithoutMoving(false) && scene.Settle());
    // 지형을 놓아 수정된 레벨을 저장하고 시작한다.
    REQUIRE(scene.tools.setup.level.SaveSettled() && !scene.tools.setup.LevelDirty());
    const RegionValues empty = scene.Region();
    const int32 height = scene.Height();
    const usize undo = scene.Level().UndoCount();
    const uint64 revision = scene.tools.setup.Revision();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    const RegionValues first = scene.Region();
    const float strength = scene.Values().strength;
    CHECK(math::Abs(first.At(3, 3) - strength) < 1.0e-5f && first.At(10, 3) == 0.0f);
    CHECK(scene.Mode()->HasSelectedRegion() && scene.Height() == height);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Mask"));
    CHECK(scene.tools.setup.Revision() == revision && !scene.tools.setup.LevelDirty());

    // 같은 자리를 또 칠하면 더해지고, Shift는 뺀다.
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    const RegionValues second = scene.Region();
    CHECK(math::Abs(second.At(3, 3) - 2.0f * strength) < 1.0e-5f);
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(0, 0))));
    scene.Release(scene.ShiftAt(IntVec2(0, 0)));
    CHECK(math::Abs(scene.Region().At(3, 3) - strength) < 1.0e-5f);

    REQUIRE(scene.Level().Undo());
    CHECK(scene.Region() == second);
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Level().Undo());
        CHECK(scene.Region() == first);
        REQUIRE(scene.Level().Undo());
        CHECK(scene.Region() == empty && !scene.Mode()->HasSelectedRegion());
        REQUIRE(scene.Level().Redo());
        CHECK(scene.Region() == first);
        REQUIRE(scene.Level().Redo());
        CHECK(scene.Region() == second);
    }

    // 빈 자리에서 빼는 누름은 기록을 남기지 않는다.
    const usize painted = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(2, 1))));
    scene.Release(scene.ShiftAt(IntVec2(2, 1)));
    CHECK(scene.Level().UndoCount() == painted);
    CHECK(scene.tools.setup.Revision() == revision && scene.HasNoLogs());
}

// 같은 칸을 여러 번 지나도 undo는 누르기 전으로 간다.
TEST(TerrainRegionMode_LongDragIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionModeScene scene(env);
    REQUIRE(scene.StartRegion(env));
    const float seed[] = {0.25f, 0.5f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(6, 3), IntVec2(7, 3), seed));
    const RegionValues before = scene.Region();
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    const IntVec2 path[] = {IntVec2(1, 0), IntVec2(2, 0), IntVec2(2, 1), IntVec2(1, 1),
                            IntVec2(0, 1), IntVec2(0, 0), IntVec2(1, 0)};
    for (const IntVec2 key : path) {
        scene.Drag(scene.At(key));
        scene.Tick(0.01);
    }

    scene.Release(scene.At(IntVec2(1, 0)));
    const RegionValues after = scene.Region();
    CHECK(after.At(3, 3) > 0.0f && after.At(17, 10) > 0.0f && after.At(10, 10) > 0.0f);
    CHECK(scene.Level().UndoCount() == undo + 1);
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Level().Undo());
        CHECK(scene.Region() == before);
        REQUIRE(scene.Level().Redo());
        CHECK(scene.Region() == after);
    }

    // Esc는 누름이 바꾼 것만 되돌린다.
    REQUIRE(scene.Press(scene.ShiftAt(IntVec2(0, 0))));
    scene.Drag(scene.ShiftAt(IntVec2(1, 0)));
    scene.Tick(0.01);
    CHECK(!(scene.Region() == after));
    CHECK(scene.Mode()->CancelCurrent());
    scene.Release(scene.At(IntVec2(1, 0)));
    CHECK(scene.Region() == after && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.HasNoLogs());
}

// 잠긴 layer에서도 칠한다. mask로 쓰는 설정을 꺼도 영역이 보인다.
TEST(TerrainRegionMode_IgnoresLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionModeScene scene(env);
    REQUIRE(scene.StartRegion(env));
    REQUIRE(SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(),
                                      scene.tools.target->EditLayer(), true));
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.usesRegion = false; }));
    REQUIRE(scene.Settle());
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    scene.Hover(scene.At(IntVec2(0, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->canPaint);
    CHECK(scene.Shown().tool.showRegion && !scene.Shown().tool.useMask);
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    // 멈춰 있으면 이어서 더한다.
    const float pressed = scene.Region().At(3, 3);
    CHECK(pressed > 0.0f && scene.Mode()->NeedsTick());
    scene.Tick(0.25);
    scene.Tick(0.25);
    CHECK(scene.Region().At(3, 3) > pressed);
    scene.Release(scene.At(IntVec2(0, 0)));
    CHECK(scene.blocks.IsEmpty());

    // 그림이 없는 붓은 막는다.
    REQUIRE(scene.Mode()->SetBrushKind(TerrainBrushKind::Alpha));
    REQUIRE(scene.SetTexture({}));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::NoBrushImage);
}

TEST(TerrainRegionMode_ClearIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionModeScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Level().UndoCount();
    mode.ClearSelectedRegion();
    CHECK(scene.Level().UndoCount() == undo);

    const float seed[] = {0.25f, 0.5f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(6, 3), IntVec2(7, 3), seed));
    const RegionValues before = scene.Region();
    mode.ClearSelectedRegion();
    CHECK(!mode.HasSelectedRegion());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Clearing Region Selection"));
    REQUIRE(scene.Level().Undo());
    CHECK(scene.Region() == before);

    // 다른 편집이 열려 있으면 그대로 둔다.
    {
        editor::TransactionScope other(scene.Level(), "Other Edit");
        REQUIRE(other.IsOpen());
        mode.ClearSelectedRegion();
        CHECK(scene.Region() == before && scene.Level().IsOpen());
    }

    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() > 0);
    scene.block = EditorModeBlock::Tryout;
    mode.ClearSelectedRegion();
    CHECK(scene.Region() == before);
}

// 다른 편집이 열려 있으면 붓은 경고만 남기고 아무것도 바꾸지 않는다.
TEST(TerrainRegionMode_BusyHistoryRefuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionModeScene scene(env);
    REQUIRE(scene.StartRegion(env));
    {
        editor::TransactionScope other(scene.Level(), "Other Edit");
        REQUIRE(other.IsOpen());
        REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
        scene.Release(scene.At(IntVec2(0, 0)));
        CHECK(scene.Level().IsOpen());
    }

    CHECK(!scene.Mode()->HasSelectedRegion());
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 1);
}

// 지운 칸의 영역도 비우고, undo는 component와 영역을 함께 되돌린다. 남은 칸의 영역은 그대로다.
TEST(TerrainEditorTools_DeleteClearsRegion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    TerrainSelection& selection = scene.Selection();
    const float seed[] = {0.25f, 0.5f};
    REQUIRE(selection.WriteRegion(IntVec2(6, 3), IntVec2(7, 3), seed));
    const RegionValues before = ReadRegionValues(selection);
    const auto check = [&](TerrainTool& tool, IntVec2 pressed) noexcept {
        REQUIRE(ClickCell(scene, tool, pressed));
        CHECK(scene.ComponentCount() == ToolSceneCount - 1);
        CHECK(scene.Component(IntVec2(0, 0)).IsNull());
        const RegionValues cleared = ReadRegionValues(selection);
        CHECK(cleared.At(6, 3) == 0.0f && cleared.At(7, 3) == 0.5f);
        REQUIRE(history.Undo());
        CHECK(scene.ComponentCount() == ToolSceneCount && ReadRegionValues(selection) == before);
        REQUIRE(history.Redo());
        CHECK(ReadRegionValues(selection) == cleared);
        REQUIRE(history.Undo());
    };

    TerrainDeleteTool tool;
    check(tool, IntVec2(0, 0));
    const ObjectHandle chosen[] = {scene.Component(IntVec2(0, 0))};
    REQUIRE(selection.SetComponents(chosen));
    check(tool, IntVec2(2, 1));
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

TEST(TerrainRegionStep_TerrainGone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    const float seed[] = {0.5f};
    REQUIRE(scene.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), seed));
    REQUIRE(TerrainRegionStep::Clear(*scene.target));
    const usize undo = history.UndoCount();
    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(scene.setup.GetWorld().DestroyActor(
            PartsInfo(scene.setup.GetWorld(), scene.guid)->Owner()));
    }

    REQUIRE(history.Undo());
    CHECK(history.UndoCount() == undo - 1);
    REQUIRE(history.Redo());
    CHECK(scene.setup.EditorErrors() == 0);
}

// 칸마다 지금 어느 쪽인지 안다. 같은 쪽을 또 부르면 그대로고, 크기가 달라진 선택은 건드리지 않는다.
TEST(TerrainRegionStep_RecordSides) {
    constexpr int32 Quads = 2;
    TerrainSelection selection(TerrainAllocator());
    selection.Reset(Quads);
    const float seed[] = {0.25f};
    REQUIRE(selection.WriteRegion(IntVec2(0, 0), IntVec2(0, 0), seed));
    TerrainRegionRecord record(Quads);
    REQUIRE(record.CaptureTile(selection, IntVec2(0, 0)));
    const float next[] = {0.5f, 0.75f, 1.0f};
    // 이미 담은 칸은 앞 값을 지킨다.
    REQUIRE(selection.WriteRegion(IntVec2(-1, 0), IntVec2(-1, 0), Span<const float>(next, 1)));
    REQUIRE(selection.WriteRegion(IntVec2(0, 0), IntVec2(0, 0), Span<const float>(next + 1, 1)));
    REQUIRE(record.CaptureRect(selection, IntVec2(-1, 0), IntVec2(2, 0)));
    REQUIRE(selection.WriteRegion(IntVec2(0, 0), IntVec2(2, 0), next));

    const auto at = [&selection](int32 x) noexcept {
        float value = -1.0f;
        CHECK(selection.ReadRegion(IntVec2(x, 0), IntVec2(x, 0), Span<float>(&value, 1)));
        return value;
    };
    const auto moves = [&](TerrainSelection& target, bool isUndone) noexcept {
        auto moved = record.Apply(target, isUndone);
        CHECK(moved);
        return moved ? moved.Value() : 0;
    };
    CHECK(moves(selection, false) == 0);
    CHECK(moves(selection, true) == 3);
    CHECK(at(-1) == 0.5f && at(0) == 0.25f && at(1) == 0.0f && at(2) == 0.0f);
    CHECK(moves(selection, true) == 0);
    CHECK(moves(selection, false) == 3);
    CHECK(at(-1) == 0.5f && at(0) == 0.5f && at(1) == 0.75f && at(2) == 1.0f);

    TerrainSelection other(TerrainAllocator());
    other.Reset(Quads + 1);
    CHECK(moves(other, true) == 0 && !other.HasAnyRegion());
    CHECK(moves(selection, true) == 3);
}

} // namespace rocks::test::terrain_editor::region_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
