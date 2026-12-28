// Copy/Paste 도구의 시험이다(Docs/Design/Terrain 8.9.7절 TN7f3 — 에디터 데이터 빌드): 상자의 처음
// 자리와 다시 놓는 때, gizmo, 복사와 붙이기의 명령과 붓, 다른 창의 복사본, 막는 까닭, 그림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Input/InputEvent.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionText.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainRegionGizmo.h"
#include "../Private/Tools/TerrainRegionPreview.h"
#include "../Private/Tools/TerrainRegionToolState.h"
#include "TerrainSculptModeTestSupport.h"

namespace rocks::test::terrain_editor::region_copy_mode_tests_file {

using namespace sculpt_mode_support;
using editor::EditorModeEdit;
using editor::EditorModeEditState;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSpace;

namespace {

constexpr double CopyTestTolerance = 1.0e-4;
// 시험 지형(정점 0–21 × 0–14) 가운데의 component 하나, 정점 7–14 × 4–11이다.
constexpr Vec2d CopyTestDefaultPlace(0.0, 50.0);
constexpr double CopyTestSide = 800.0;
// 상자를 -X로 이만큼 옮기면 정점 2–9 × 4–11이다.
constexpr double CopyTestMove = -500.0;
constexpr int32 CopyTestMoveQuads = 5;
// 옮긴 상자의 안쪽 정점이다.
constexpr IntVec2 CopyTestVertex(3, 6);
constexpr editor::EditorViewportKey CopyTestEscape{.key = input::Key::Escape, .down = true};
// TerrainToolSettings::region과 TerrainRegionToolValues::smoothsEdge(TerrainEditor.rocksids.json)의
// id다.
constexpr Guid CopyTestValuesField{0x2bd899e777214c52ull, 0xb22b8a147f7defccull};
constexpr Guid CopyTestSmoothField{0xa8bac4104f304ba2ull, 0xa09221a6b28bee52ull};

bool IsCopyNear(double left, double right) noexcept {
    return math::Abs(left - right) <= CopyTestTolerance;
}

bool IsCopyNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= CopyTestTolerance;
}

IntVec2 CopySource(IntVec2 vertex) noexcept {
    return IntVec2(vertex.x + CopyTestMoveQuads, vertex.y);
}

struct CopyScene : SculptModeScene {
    using SculptModeScene::SculptModeScene;

    // 붓의 감쇠가 없어 상자 안이 그대로 붙는다.
    bool StartCopy(AssetEnv& env) noexcept {
        return StartSculpt(env) && Set([](TerrainSculptValues& values) noexcept {
                   values.brushFalloff = 0.0f;
                   values.strength = 1.0f;
               }) &&
               Mode()->SetTool(TerrainToolKind::CopyPaste) && Settle();
    }

    TerrainRegionToolState State() noexcept {
        const Optional<TerrainRegionToolState> state =
            TerrainRegionToolState::Read(Mode()->Settings());
        CHECK(state);
        return state ? *state : TerrainRegionToolState{};
    }

    TerrainRegionBox Box() noexcept {
        CHECK(State().isPlaced);
        return State().box;
    }

    bool SetBox(const TerrainRegionBox& box) noexcept {
        return Mode()->Settings().SetRegionBox(box, "Test").IsOk();
    }

    bool MoveBox(double x, double y = 0.0) noexcept {
        TerrainRegionBox box = Box();
        box.location = box.location + Vec3d(x, y, 0.0);
        return SetBox(box);
    }

    // Copy/Paste 도구가 아니면 null이다.
    TerrainRegionGizmo* Gizmo() noexcept {
        return Mode()->Tool() == TerrainToolKind::CopyPaste
                   ? static_cast<TerrainRegionGizmo*>(Mode()->GizmoTarget())
                   : nullptr;
    }

    // 레벨의 편집 명령이 모드에게 시키는 것과 같다.
    bool Run(EditorModeEdit edit) noexcept {
        EditorModeCall call(modes);
        if (call.Mode()->EditCommandState(edit) != EditorModeEditState::Process) {
            return false;
        }

        call.Mode()->RunEditCommand(edit, *host);
        return true;
    }

    bool Key(const editor::EditorViewportKey& key) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, key);
    }

    bool SetSmoothsEdge(bool smooths) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Bool;
        value.boolean = smooths;
        const PathStep steps[] = {PathStep{CopyTestValuesField}, PathStep{CopyTestSmoothField}};
        return SetField(Span<const PathStep>(steps), value);
    }

    // 다른 창이 복사한 것처럼 클립보드에 2 × 2 높이를 넣는다.
    bool PutClip(const Guid& id, const Vec3d& size, float low, float high) noexcept {
        TerrainRegionClip clip;
        clip.id = id;
        clip.samples = IntVec2(2, 2);
        clip.size = size;
        for (const float height : {low, low, high, high}) {
            if (!clip.heights.TryPushBack(height)) {
                return false;
            }
        }

        const auto text = TerrainRegionText::Write(clip);
        return text && WriteModeTestClipboard(text.Value().View());
    }

    usize Lines(render::RenderDepthGroup group) noexcept {
        editor::SceneViewElements elements(TerrainAllocator());
        EditorModeCall call(modes);
        CHECK(call.Mode()->AppendElements(*view, elements));
        return elements.Lines(group).Size();
    }
};

} // namespace

// 도구를 켜면 상자가 지형 가운데의 component 하나를 덮는다. 놓는 것은 undo에 남지 않고, 옮긴 자리는
// 도구를 바꿔도 남는다.
TEST(TerrainRegionCopyMode_PlacesBox) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Settings().UndoCount();
    CHECK(!scene.State().isPlaced);
    REQUIRE(mode.SetTool(TerrainToolKind::CopyPaste) && scene.Settle());
    const TerrainRegionBox first = scene.Box();
    CHECK(IsCopyNear(first.location.x, CopyTestDefaultPlace.x));
    CHECK(IsCopyNear(first.location.y, CopyTestDefaultPlace.y));
    CHECK(IsCopyNear(first.size.x, CopyTestSide) && IsCopyNear(first.size.y, CopyTestSide));
    CHECK(first.yaw == 0.0 && first.size.z > TerrainRegionToolState::MinSize);
    CHECK(scene.Settings().UndoCount() == undo);
    CHECK(!mode.HasCopiedRegion() && !mode.CanFitRegion());

    REQUIRE(scene.MoveBox(CopyTestMove));
    const TerrainRegionBox moved = scene.Box();
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth) && mode.SetTool(TerrainToolKind::CopyPaste));
    CHECK(scene.Box() == moved);

    // 복사본이 없으면 모드를 다시 켤 때 처음 자리다.
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->Tool() == TerrainToolKind::CopyPaste);
    CHECK(scene.Box() == first);

    // 복사본이 있으면 상자도 함께 남는다. 지형에 닿지 않는 자리면 처음 자리로 돌아온다.
    REQUIRE(scene.MoveBox(CopyTestMove));
    scene.Mode()->CopyRegion(false);
    REQUIRE(scene.Mode()->HasCopiedRegion());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->HasCopiedRegion() && scene.Box() == moved);
    REQUIRE(scene.MoveBox(1.0e6));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(IsCopyNear(scene.Box().location, first.location));
    CHECK(scene.HasNoLogs());
}

// 대상 지형이 바뀌면 상자를 다시 놓는다. 복사본이 있으면 붙이려는 것이라 그대로 둔다.
TEST(TerrainRegionCopyMode_NewTargetPlaces) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    const Guid first = scene.tools.guid;
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Settle());
    const TerrainRegionBox start = scene.Box();
    REQUIRE(scene.MoveBox(CopyTestMove));
    REQUIRE(mode.SetTerrain(second));
    CHECK(IsCopyNear(scene.Box().size.x, CopyTestSide));
    CHECK(!IsCopyNear(scene.Box().location, start.location + Vec3d(CopyTestMove, 0.0, 0.0)));

    REQUIRE(mode.SetTerrain(first) && scene.Settle());
    REQUIRE(scene.MoveBox(CopyTestMove));
    const TerrainRegionBox moved = scene.Box();
    mode.CopyRegion(false);
    REQUIRE(mode.HasCopiedRegion());
    REQUIRE(mode.SetTerrain(second));
    CHECK(mode.HasCopiedRegion() && scene.Box() == moved);
}

// 복사한 것을 옮긴 상자에 붙인다. 붙이기 하나가 레벨의 undo 하나고, 복사는 undo에 남지 않는다.
TEST(TerrainRegionCopyMode_CopyThenPaste) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    const int32 before = scene.Height(CopyTestVertex);
    const int32 source = scene.Height(CopySource(CopyTestVertex));
    REQUIRE(before != source);
    const usize undo = scene.Level().UndoCount();
    const usize settings = scene.Settings().UndoCount();
    mode.CopyRegion(false);
    REQUIRE(mode.HasCopiedRegion());
    CHECK(TerrainRegionText::FindId(ModeTestClipboard().View()).HasValue());
    CHECK(scene.Settings().UndoCount() == settings && scene.Level().UndoCount() == undo);

    REQUIRE(scene.MoveBox(CopyTestMove));
    REQUIRE(scene.Run(EditorModeEdit::Paste) && scene.Settle());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Terrain Editing: Region Copy/Paste"));
    CHECK(math::Abs(scene.Height(CopyTestVertex) - source) <= 1);
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(scene.Height(CopyTestVertex) == before);
    CHECK(scene.blocks.IsEmpty() && scene.HasNoLogs());
}

// Select와 Mask에서는 고른 곳에 상자를 맞추어 복사한다. 다른 도구의 복사는 레벨의 것이다.
TEST(TerrainRegionCopyMode_Commands) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    for (const TerrainToolKind kind :
         {TerrainToolKind::Select, TerrainToolKind::Mask, TerrainToolKind::CopyPaste,
          TerrainToolKind::Sculpt, TerrainToolKind::Mirror, TerrainToolKind::Add}) {
        REQUIRE(mode.SetTool(kind));
        const bool isUsed = kind == TerrainToolKind::Select || kind == TerrainToolKind::Mask ||
                            kind == TerrainToolKind::CopyPaste;
        const EditorModeEditState state =
            isUsed ? EditorModeEditState::Process : EditorModeEditState::Skip;
        CHECK(mode.EditCommandState(EditorModeEdit::Copy) == state);
        CHECK(mode.EditCommandState(EditorModeEdit::Paste) == state);
        CHECK(mode.EditCommandState(EditorModeEdit::Cut) == EditorModeEditState::Halt);
        CHECK(mode.EditCommandState(EditorModeEdit::Duplicate) == EditorModeEditState::Skip);
    }

    REQUIRE(mode.SetTool(TerrainToolKind::Select) && scene.Settle());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(0, 0)));
    const usize settings = scene.Settings().UndoCount();
    REQUIRE(scene.Run(EditorModeEdit::Copy));
    CHECK(mode.Tool() == TerrainToolKind::CopyPaste && mode.HasCopiedRegion());
    // 정점 0–7 × 0–7이다.
    CHECK(IsCopyNear(scene.Box().location.x, -700.0));
    CHECK(IsCopyNear(scene.Box().location.y, -350.0));
    CHECK(IsCopyNear(scene.Box().size.x, CopyTestSide));
    CHECK(scene.Settings().UndoCount() == settings + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Fit Gizmo to Selected Regions"));

    // 선택 영역이 있으면 그것이 먼저다. 정점 9–12 × 5–6이다.
    const float chosen[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(9, 5), IntVec2(12, 6), chosen));
    REQUIRE(mode.SetTool(TerrainToolKind::Mask) && scene.Run(EditorModeEdit::Copy));
    CHECK(IsCopyNear(scene.Box().size.x, 400.0) && IsCopyNear(scene.Box().size.y, 200.0));
    CHECK(IsCopyNear(scene.Box().location.x, 0.0) && IsCopyNear(scene.Box().location.y, -150.0));

    // Mask에서 붙여도 Copy/Paste 도구가 된다.
    const usize undo = scene.Level().UndoCount();
    REQUIRE(mode.SetTool(TerrainToolKind::Mask) && scene.MoveBox(CopyTestMove, 300.0));
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(mode.Tool() == TerrainToolKind::CopyPaste);
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.HasNoLogs());
}

// 맞추기 단추는 상자만 바꾼다.
TEST(TerrainRegionCopyMode_FitsSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainRegionBox before = scene.Box();
    mode.FitRegion();
    CHECK(scene.Box() == before);
    const float chosen[] = {1.0f, 1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(2, 3), IntVec2(3, 3), chosen));
    CHECK(mode.CanFitRegion());
    const usize settings = scene.Settings().UndoCount();
    mode.FitRegion();
    CHECK(IsCopyNear(scene.Box().size.x, 200.0) && IsCopyNear(scene.Box().size.y, 100.0));
    CHECK(scene.Settings().UndoCount() == settings + 1 && !mode.HasCopiedRegion());
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Box() == before);
    REQUIRE(mode.SetTool(TerrainToolKind::Sculpt));
    CHECK(!mode.CanFitRegion());
}

TEST(TerrainRegionCopyMode_NeedsCopiedRegion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    World& world = scene.tools.setup.GetWorld();
    const Guid layer = scene.tools.target->EditLayer();
    const usize undo = scene.Level().UndoCount();
    scene.Hover(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(!scene.Shown().circle->canPaint);
    REQUIRE(scene.Press(scene.At(IntVec2(1, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    REQUIRE(scene.blocks.Size() == 2);
    CHECK(scene.blocks[0] == TerrainEditBlock::NoCopiedRegion);
    CHECK(scene.blocks[1] == TerrainEditBlock::NoCopiedRegion);

    // layer가 먼저다. 복사는 잠근 layer에서도 된다.
    scene.blocks.Clear();
    REQUIRE(SetTerrainEditLayerLocked(world, scene.Owner(), layer, true));
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    scene.Mode()->CopyRegion(false);
    CHECK(scene.Mode()->HasCopiedRegion());
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    REQUIRE(scene.blocks.Size() == 2);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked);
    CHECK(scene.blocks[1] == TerrainEditBlock::LayerLocked);
    CHECK(scene.Level().UndoCount() == undo);

    // 실행 중에는 아무것도 바뀌지 않는다.
    scene.block = EditorModeBlock::Tryout;
    const TerrainRegionBox box = scene.Box();
    scene.Mode()->ClearCopiedRegion();
    scene.Mode()->FitRegionHeights();
    scene.Mode()->SetRegionSnap(TerrainRegionSnap::Component);
    CHECK(scene.Mode()->HasCopiedRegion() && scene.Box() == box);
    CHECK(scene.Mode()->GizmoTarget() == nullptr);
    CHECK(scene.State().values.snap == TerrainRegionSnap::None);
}

// 지형이 없는 자리를 복사하면 경고만 남고 앞의 복사본과 도구가 그대로다.
TEST(TerrainRegionCopyMode_CopiesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    scene.Mode()->CopyRegion(false);
    const Optional<Guid> held = TerrainRegionText::FindId(ModeTestClipboard().View());
    REQUIRE(held && scene.HasNoLogs());
    REQUIRE(scene.MoveBox(1.0e6) && scene.Mode()->SetTool(TerrainToolKind::Mask));
    REQUIRE(scene.Run(EditorModeEdit::Copy));
    CHECK(scene.tools.setup.EditorWarnings() == 1 && scene.tools.setup.EditorErrors() == 0);
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Mask && scene.Mode()->HasCopiedRegion());
    CHECK(TerrainRegionText::FindId(ModeTestClipboard().View()) == held);
}

// 다른 창의 복사본은 붙이기 전에 받고, 상자가 그 크기가 된다. 비우면 클립보드도 비운다.
TEST(TerrainRegionCopyMode_ImportsClipboard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.PutClip(Guid{1, 2}, Vec3d(600.0, 400.0, 200.0), 0.25f, 0.75f));
    const Vec3d place = scene.Box().location;
    const usize settings = scene.Settings().UndoCount();
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(mode.HasCopiedRegion() && scene.blocks.IsEmpty());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK((scene.Box() == TerrainRegionBox{place, 0.0, Vec3d(600.0, 400.0, 200.0)}));
    CHECK(scene.Settings().UndoCount() == settings);

    // 복사한 높이의 최소와 최대가 바닥과 천장이 된다. 새 복사본은 이 값을 처음으로 되돌린다.
    mode.FitRegionHeights();
    CHECK((scene.State().heights == TerrainRegionHeightFit{0.25, 2.0}));
    CHECK(scene.Settings().UndoCount() == settings + 1);
    REQUIRE(scene.PutClip(Guid{1, 3}, Vec3d(500.0, 500.0, 100.0), 0.5f, 0.5f));
    REQUIRE(scene.Press(scene.At(IntVec2(1, 1))));
    scene.Release(scene.At(IntVec2(1, 1)));
    CHECK(IsCopyNear(scene.Box().size, Vec3d(500.0, 500.0, 100.0)));
    CHECK((scene.State().heights == TerrainRegionHeightFit{}));
    CHECK(scene.HasNoLogs());

    // 높이가 모두 같으면 맞출 것이 없다.
    mode.FitRegionHeights();
    CHECK(scene.tools.setup.EditorWarnings() == 1);
    CHECK((scene.State().heights == TerrainRegionHeightFit{}));

    mode.ClearCopiedRegion();
    CHECK(!mode.HasCopiedRegion() && ModeTestClipboard().IsEmpty());
    // 지형 영역이 아닌 글자는 건드리지 않는다.
    REQUIRE(WriteModeTestClipboard("plain text"));
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(!mode.HasCopiedRegion() && scene.blocks.Size() == 1);
    mode.CopyRegion(false);
    REQUIRE(WriteModeTestClipboard("plain text"));
    mode.ClearCopiedRegion();
    CHECK(ModeTestClipboard().View() == StringView("plain text"));
}

// 모드가 꺼진 동안 다른 창이 복사했으면 켤 때 받는다.
TEST(TerrainRegionCopyMode_ImportsOnEnter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    scene.Mode()->CopyRegion(false);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    const Vec3d size(300.0, 700.0, 50.0);
    REQUIRE(scene.PutClip(Guid{4, 5}, size, 0.0f, 1.0f));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(scene.Mode()->HasCopiedRegion() && IsCopyNear(scene.Box().size, size));
    CHECK(scene.HasNoLogs());
}

// 클립보드에 쓰지 못하면 거기 남은 옛 복사본이 새 복사본을 밀어내지 않는다.
TEST(TerrainRegionCopyMode_BusyClipboard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    const Vec3d size = scene.Box().size;
    const Vec3d old(600.0, 400.0, 200.0);
    REQUIRE(scene.PutClip(Guid{1, 2}, old, 0.25f, 0.75f));
    IsModeTestClipboardBusy() = true;
    mode.CopyRegion(false);
    CHECK(scene.tools.setup.EditorWarnings() == 1);
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(mode.HasCopiedRegion() && IsCopyNear(scene.Box().size, size));

    // 비우지 못한 것도 되살아나지 않는다.
    mode.ClearCopiedRegion();
    CHECK(scene.tools.setup.EditorWarnings() == 2);
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(!mode.HasCopiedRegion() && scene.blocks.Size() == 1);

    // 다른 창이 새로 복사한 것은 받는다.
    IsModeTestClipboardBusy() = false;
    REQUIRE(scene.PutClip(Guid{1, 3}, old, 0.25f, 0.75f));
    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(mode.HasCopiedRegion() && IsCopyNear(scene.Box().size, old));
}

// 상자를 고칠 수 없는 동안에는 받지 않고, 고칠 수 있게 되면 받는다.
TEST(TerrainRegionCopyMode_ImportWaitsForDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    const Vec3d before = scene.Box().size;
    const Vec3d size(600.0, 400.0, 200.0);
    REQUIRE(scene.PutClip(Guid{1, 2}, size, 0.25f, 0.75f));
    {
        editor::TransactionScope drag(scene.Settings(), "Drag");
        REQUIRE(drag.IsOpen());
        REQUIRE(scene.Run(EditorModeEdit::Paste));
        CHECK(!scene.Mode()->HasCopiedRegion() && scene.Box().size == before);
        CHECK(scene.tools.setup.EditorWarnings() == 1);
        CHECK(drag.Cancel());
    }

    REQUIRE(scene.Run(EditorModeEdit::Paste));
    CHECK(scene.Mode()->HasCopiedRegion() && IsCopyNear(scene.Box().size, size));
}

// 상자를 놓을 수 없어 복사하지 못한 것도 알린다.
TEST(TerrainRegionCopyMode_CopyNeedsPlace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartSculpt(env));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Mask) && scene.Settle());
    REQUIRE(!scene.State().isPlaced && scene.HasNoLogs());
    editor::TransactionScope drag(scene.Settings(), "Drag");
    REQUIRE(drag.IsOpen());
    REQUIRE(scene.Run(EditorModeEdit::Copy));
    CHECK(scene.tools.setup.EditorWarnings() > 0 && !scene.Mode()->HasCopiedRegion());
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Mask && ModeTestClipboard().IsEmpty());
    CHECK(drag.Cancel());
}

// 읽지 못하는 복사본은 한 번만 알린다.
TEST(TerrainRegionCopyMode_DamagedClipboard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    REQUIRE(scene.PutClip(Guid{6, 7}, Vec3d(100.0, 100.0, 100.0), 0.0f, 1.0f));
    String text(TerrainAllocator());
    REQUIRE(text.TryAssign(ModeTestClipboard().View()));
    REQUIRE(WriteModeTestClipboard(text.View().SliceBytes(0, text.ByteCount() - 8)));
    for (int32 count = 0; count < 2; ++count) {
        REQUIRE(scene.Run(EditorModeEdit::Paste));
        CHECK(scene.tools.setup.EditorWarnings() == 1);
        CHECK(!scene.Mode()->HasCopiedRegion());
    }

    CHECK(scene.blocks.Size() == 2);
}

TEST(TerrainRegionCopyMode_GizmoFrame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainRegionGizmo& gizmo = *scene.Gizmo();
    TerrainRegionBox box = scene.Box();
    box.yaw = 90.0;
    REQUIRE(scene.SetBox(box));
    // 고른 좌표계와 상관없이 상자의 축이고, 천장의 가운데다.
    for (const EditorViewportGizmoSpace space :
         {EditorViewportGizmoSpace::World, EditorViewportGizmoSpace::Local}) {
        const auto frame = gizmo.Frame(space);
        REQUIRE(frame);
        CHECK(IsCopyNear(frame->origin, box.location + Vec3d(0.0, 0.0, box.size.z)));
        CHECK(IsCopyNear(frame->axisX, Vec3d(0.0, 1.0, 0.0)));
        CHECK(IsCopyNear(frame->axisY, Vec3d(-1.0, 0.0, 0.0)));
        CHECK(IsCopyNear(frame->axisZ, Vec3d(0.0, 0.0, 1.0)));
    }

    for (const EditorViewportGizmoPart part :
         {EditorViewportGizmoPart::TranslateX, EditorViewportGizmoPart::TranslateZ,
          EditorViewportGizmoPart::TranslateXY, EditorViewportGizmoPart::RotateZ,
          EditorViewportGizmoPart::ScaleX, EditorViewportGizmoPart::ScaleUniform}) {
        CHECK(gizmo.AllowsPart(part));
    }

    for (const EditorViewportGizmoPart part :
         {EditorViewportGizmoPart::RotateX, EditorViewportGizmoPart::RotateY,
          EditorViewportGizmoPart::RotateScreen, EditorViewportGizmoPart::RotateArcball}) {
        CHECK(!gizmo.AllowsPart(part));
    }
}

// 끌기 하나가 도구 문서의 undo 하나다. 값은 시작한 상자에서 잰다.
TEST(TerrainRegionCopyMode_GizmoDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainRegionGizmo& gizmo = *scene.Gizmo();
    const TerrainRegionBox start = scene.Box();
    const usize undo = scene.Settings().UndoCount();
    const EditorViewportGizmoDelta moved{.translation = Vec3d(130.0, -40.0, 25.0)};
    CHECK(!gizmo.Apply(moved));
    gizmo.Cancel();
    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(!gizmo.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(gizmo.Apply(moved) && gizmo.Apply(moved));
    CHECK(scene.Box().location == start.location + moved.translation);
    // 끄는 동안에는 복사도 맞추기도 하지 않는다.
    scene.Mode()->CopyRegion(false);
    scene.Mode()->SetRegionSnap(TerrainRegionSnap::Vertex);
    CHECK(!scene.Mode()->HasCopiedRegion());
    CHECK(scene.State().values.snap == TerrainRegionSnap::None);
    gizmo.End();
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Region Gizmo"));
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.Box() == start);

    // X와 Y는 뒤집힌다. 높이는 뒤집히지 않고 0이 되지 않는다. 바닥 가운데는 제자리다.
    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::ScaleX, {}));
    CHECK(gizmo.Apply({.scale = Vec3d(-2.0, 0.5, 1.0)}));
    CHECK(IsCopyNear(scene.Box().size, Vec3d(-1600.0, 400.0, start.size.z)));
    CHECK(scene.Box().location == start.location);
    CHECK(gizmo.Apply({.scale = Vec3d(0.0, 1.0, 0.0)}));
    CHECK(IsCopyNear(scene.Box().size, Vec3d(TerrainRegionToolState::MinSize, CopyTestSide,
                                             TerrainRegionToolState::MinSize)));
    CHECK(gizmo.Apply({.scale = Vec3d(1.0, 1.0, -3.0)}));
    CHECK(IsCopyNear(scene.Box().size.z, start.size.z * 3.0));
    CHECK(scene.Key(CopyTestEscape));
    CHECK(!gizmo.IsDragging() && scene.Box() == start);
    CHECK(!scene.Key(CopyTestEscape));

    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::RotateZ, {}));
    CHECK(gizmo.Apply({.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0),
                                                            math::DegreesToRadians(30.0))}));
    CHECK(IsCopyNear(scene.Box().yaw, 30.0));
    // 끄는 동안 도구를 바꾸면 거기까지 확정한다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Sculpt));
    CHECK(!scene.Settings().IsOpen() && IsCopyNear(scene.Box().yaw, 30.0));
    CHECK(scene.HasNoLogs());
}

// 간격을 바꾸면 상자를 바로 맞춘다. 둘이 undo 하나다.
TEST(TerrainRegionCopyMode_Snap) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    const TerrainRegionBox start = scene.Box();
    const usize undo = scene.Settings().UndoCount();
    // 정점 4에서 시작하는 Y가 component 경계 7로 간다.
    scene.Mode()->SetRegionSnap(TerrainRegionSnap::Component);
    CHECK(scene.State().values.snap == TerrainRegionSnap::Component);
    CHECK(IsCopyNear(scene.Box().location, start.location + Vec3d(0.0, 300.0, 0.0)));
    CHECK(scene.Settings().UndoCount() == undo + 1);
    REQUIRE(scene.Settings().Undo());
    CHECK(scene.State().values.snap == TerrainRegionSnap::None && scene.Box() == start);

    scene.Mode()->SetRegionSnap(TerrainRegionSnap::Vertex);
    CHECK(IsCopyNear(scene.Box().location, start.location));
    TerrainRegionGizmo& gizmo = *scene.Gizmo();
    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::TranslateXY, {}));
    CHECK(gizmo.Apply({.translation = Vec3d(130.0, 170.0, 0.0)}));
    gizmo.End();
    CHECK(IsCopyNear(scene.Box().location, start.location + Vec3d(100.0, 200.0, 0.0)));
}

// Circle 붓은 붓 안에만 붙인다.
TEST(TerrainRegionCopyMode_CirclePastesInside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    scene.Mode()->CopyRegion(false);
    REQUIRE(scene.MoveBox(CopyTestMove));
    REQUIRE(scene.Set([](TerrainSculptValues& values) noexcept { values.brushRadius = 150.0f; }));
    // 붓의 가운데는 정점 (3.5, 10.5)고 상자는 정점 2–9 × 4–11이다.
    const IntVec2 inside(4, 10);
    const int32 source = scene.Height(CopySource(inside));
    const int32 outside = scene.Height(CopyTestVertex);
    REQUIRE(scene.Height(inside) != source);
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(0, 1))));
    scene.Release(scene.At(IntVec2(0, 1)));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(math::Abs(scene.Height(inside) - source) <= 1);
    CHECK(scene.Height(CopyTestVertex) == outside);
    CHECK(scene.HasNoLogs());
}

// Region 붓은 상자 전체를 누름 하나에 한 번 붙인다. 크기와 세기가 없고, 땅에 붓을 그리지 않는다.
TEST(TerrainRegionCopyMode_RegionBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    TerrainEditMode& mode = *scene.Mode();
    mode.CopyRegion(false);
    REQUIRE(scene.MoveBox(CopyTestMove) && scene.SetWithoutMoving(true));
    scene.Hover(scene.At(IntVec2(2, 0)));
    REQUIRE(scene.Shown().circle);
    CHECK(scene.Shown().circle->canPaint);
    REQUIRE(mode.SetBrushKind(TerrainBrushKind::Region));
    scene.Hover(scene.At(IntVec2(2, 0)));
    CHECK(!scene.Shown().circle && scene.Shown().brushComponents.IsEmpty());
    const TerrainSculptValues values = scene.Values();
    mode.StepBrushSize(1);
    mode.StepBrushStrength(-1);
    CHECK(scene.Values() == values);

    // 상자에서 떨어진 자리를 눌러도 상자에 붙는다.
    const int32 source = scene.Height(CopySource(CopyTestVertex));
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Press(scene.At(IntVec2(2, 0))));
    const int32 pasted = scene.Height(CopyTestVertex);
    CHECK(math::Abs(pasted - source) <= 1);
    scene.Tick(0.1);
    scene.Drag(scene.At(IntVec2(0, 1)));
    scene.Tick(0.1);
    scene.Release(scene.At(IntVec2(1, 1)));
    CHECK(scene.Height(CopyTestVertex) == pasted);
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Level().Undo() && scene.Settle());

    // 감쇠는 상자의 가장자리에서 줄어든다. 설정을 끄면 그대로 붙인다.
    const IntVec2 edge(2, 7);
    const int32 before = scene.Height(edge);
    const int32 target = scene.Height(CopySource(edge));
    REQUIRE(math::Abs(before - target) > 4);
    mode.StepBrushFalloff(1);
    REQUIRE(scene.Set([](TerrainSculptValues& next) noexcept { next.brushFalloff = 1.0f; }));
    REQUIRE(scene.Run(EditorModeEdit::Paste) && scene.Settle());
    const int32 soft = scene.Height(edge);
    CHECK(math::Abs(soft - before) < math::Abs(target - before));
    REQUIRE(scene.Level().Undo() && scene.SetSmoothsEdge(false));
    REQUIRE(scene.Run(EditorModeEdit::Paste) && scene.Settle());
    CHECK(math::Abs(scene.Height(edge) - target) <= 1);
    CHECK(scene.HasNoLogs());
}

// 영역이 없으면 고른 component를, 있으면 영역을 보인다. 상자는 늘, 높이는 복사본이 있을 때 그린다.
TEST(TerrainRegionCopyMode_Display) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene scene(env);
    REQUIRE(scene.StartCopy(env));
    CHECK(scene.Shown().tool.showComponents && !scene.Shown().tool.showRegion);
    constexpr usize BoxLines = 14;
    CHECK(scene.Lines(render::RenderDepthGroup::Foreground) == BoxLines);
    CHECK(scene.Lines(render::RenderDepthGroup::World) == 0);
    scene.Mode()->CopyRegion(false);
    // 8 × 8 샘플의 가로와 세로 칸이다.
    CHECK(scene.Lines(render::RenderDepthGroup::World) == 2 * 8 * 7);

    const float chosen[] = {1.0f};
    REQUIRE(scene.tools.Selection().WriteRegion(IntVec2(3, 3), IntVec2(3, 3), chosen));
    scene.Hover(scene.At(IntVec2(1, 1)));
    CHECK(scene.Shown().tool.showRegion && !scene.Shown().tool.showComponents);
    scene.block = EditorModeBlock::Tryout;
    CHECK(scene.Lines(render::RenderDepthGroup::Foreground) == 0);
}

TEST(TerrainRegionPreview_Lines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr int32 MaxPoints = TerrainRegionPreview::MaxCells + 1;
    CHECK(TerrainRegionPreview::GridPoints(IntVec2(1, 8)) == IntVec2(1, 8));
    CHECK(TerrainRegionPreview::GridPoints(IntVec2(MaxPoints, 5000)) ==
          IntVec2(MaxPoints, MaxPoints));

    TerrainRegionClip clip;
    clip.id = Guid{1, 1};
    clip.samples = IntVec2(2, 1);
    clip.size = Vec3d(200.0, 100.0, 100.0);
    REQUIRE(clip.heights.TryPushBack(0.0f) && clip.heights.TryPushBack(1.0f));
    TerrainRegionPreview::Desc desc;
    desc.frame.center = Vec2d(10.0, 5.0);
    desc.frame.axisX = Vec2d(1.0, 0.0);
    desc.frame.size = Vec2d(2.0, 1.0);
    desc.frame.baseHeight = 3.0;
    desc.frame.heightRange = 4.0;
    desc.clip = &clip;
    editor::SceneViewElements elements(env.allocator);
    REQUIRE(TerrainRegionPreview::Append(desc, elements));
    auto lines = elements.Lines(render::RenderDepthGroup::World);
    REQUIRE(lines.Size() == 1);
    CHECK(IsCopyNear(lines[0].start, Vec3d(9.5, 5.0, 3.0)));
    CHECK(IsCopyNear(lines[0].end, Vec3d(10.5, 5.0, 7.0)));

    // 뒤집은 상자는 붙을 모습으로 그리고, 높이 맞춤을 따른다.
    elements.Clear();
    desc.frame.flipsX = true;
    desc.heights = {.base = 0.5, .scale = 2.0};
    REQUIRE(TerrainRegionPreview::Append(desc, elements));
    lines = elements.Lines(render::RenderDepthGroup::World);
    REQUIRE(lines.Size() == 1);
    CHECK(IsCopyNear(lines[0].start, Vec3d(9.5, 5.0, 7.0)));
    CHECK(IsCopyNear(lines[0].end, Vec3d(10.5, 5.0, -1.0)));

    // 복사되지 않은 샘플에는 선이 없다.
    elements.Clear();
    REQUIRE(clip.ratios.TryPushBack(1.0f) && clip.ratios.TryPushBack(0.0f));
    REQUIRE(TerrainRegionPreview::Append(desc, elements));
    CHECK(elements.Lines(render::RenderDepthGroup::World).IsEmpty());
    CHECK(elements.Lines(render::RenderDepthGroup::Foreground).Size() == 14);
}

} // namespace rocks::test::terrain_editor::region_copy_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
