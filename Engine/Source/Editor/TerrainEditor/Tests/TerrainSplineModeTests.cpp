// Splines 도구의 누름과 키의 시험이다(Docs/Design/Terrain 8.12.5절, 8.12.8절 TN10a4 — 에디터 데이터
// 빌드): 점 더하기, 고르기와 놓기, 잇기와 나누기, 키, 쓸 수 없는 때, 지우기와 물음, 도구와 대상
// 바꾸기, Inspector, 그림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/Mode/TerrainEditText.h"
#include "TerrainSplineModeTestSupport.h"

namespace rocks::test::terrain_editor::spline_mode_tests_file {

using namespace spline_mode_support;
using editor::EditorModeEdit;
using editor::EditorModeEditState;
using Answer = TerrainSplineJoinAnswer;

namespace {

// 땅에서 띄우는 높이(cm)다.
constexpr double SplineTestLift = 500.0;

struct SplineInputScene : SplineModeScene {
    using SplineModeScene::SplineModeScene;

    bool AddSplineLayer() noexcept {
        layer = Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>());
        return !(layer == Guid{}) && Settle();
    }

    bool SetLocked(bool isLocked) noexcept {
        const editor::TransactionScope scope(Level(), "Lock");
        return SetTerrainEditLayerLocked(tools.setup.GetWorld(), Owner(), layer, isLocked).IsOk();
    }

    bool SetVisible(bool isVisible) noexcept {
        const editor::TransactionScope scope(Level(), "Show");
        return SetTerrainEditLayerVisible(tools.setup.GetWorld(), Owner(), layer, isVisible).IsOk();
    }

    EditorModeEditState DeleteState() noexcept {
        return Mode()->EditCommandState(EditorModeEdit::Delete);
    }

    void Delete() noexcept {
        {
            EditorModeCall call(modes);
            call.Mode()->RunEditCommand(EditorModeEdit::Delete, *view);
        }

        CHECK(Settle());
    }

    void Reply(Answer answer) noexcept {
        const Delegate<void(Answer)> answered = Move(splineQuestion.answered);
        answered.ExecuteIfBound(answer);
        CHECK(Settle());
    }

    usize LineCount() noexcept {
        editor::SceneViewElements elements(TerrainAllocator());
        CHECK(Mode()->AppendElements(*view, elements));
        return elements.Lines(render::RenderDepthGroup::Foreground).Size();
    }

    // To 칸의 점 하나를 가진 다른 지형을 만들고 그 지형을 돌려준다. hasRoad면 Corner까지 이은
    // segment도 있다.
    Guid AddOtherTerrain(bool hasRoad = false) noexcept {
        const Guid other = tools.AddTerrain();
        const TerrainInfo* info = PartsInfo(tools.setup.GetWorld(), other);
        if (info == nullptr) {
            return Guid{};
        }

        const auto add = [hasRoad](TerrainSplineEdit& edit) noexcept {
            const auto toLocal = edit.ComponentToWorld().TryInverse();
            if (!toLocal) {
                return false;
            }

            TerrainSplinePointValues values;
            values.location = toLocal.Value().TransformPoint(ToolScene::CellPoint(SplineTestTo));
            values.width = SplineTestWidth;
            values.sideFalloff = 0.0f;
            if (!edit.AddPoint(values)) {
                return false;
            }

            values.location =
                toLocal.Value().TransformPoint(ToolScene::CellPoint(SplineTestCorner));
            return !hasRoad || (edit.AddPoint(values) && edit.Join(0, 1));
        };
        return Edit(add, info->Owner()) && Settle() ? other : Guid{};
    }

    Guid layer{};
};

} // namespace

TEST(TerrainSplineMode_AddsPoints) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env));
    CHECK(scene.Mode()->Tool() == TerrainToolKind::Splines && scene.Splines().IsNull());
    const usize undo = scene.Level().UndoCount();

    // 지형 밖을 누르면 아무 일도 없지만 누름은 먹는다.
    CHECK(scene.Click(scene.At(SplineTestOutside), SplineTestControl));
    CHECK(scene.Level().UndoCount() == undo && scene.Splines().IsNull());

    REQUIRE(scene.Click(scene.At(SplineTestFrom), SplineTestControl));
    REQUIRE(scene.HasCounts(1, 0));
    const Vec3d first = scene.WorldOf(0);
    const Vec3d wanted = ToolScene::CellPoint(SplineTestFrom);
    CHECK(math::Abs(first.x - wanted.x) <= SplineTestTolerance);
    CHECK(math::Abs(first.y - wanted.y) <= SplineTestTolerance);
    const Optional<double> ground =
        scene.tools.setup.Subsystem().HeightAtLocation(scene.tools.guid, first);
    REQUIRE(ground);
    CHECK(math::Abs(first.z - *ground) <= SplineTestTolerance);
    const ObjectHandle start = scene.Point(0);
    CHECK(scene.Shows({start}));
    CHECK(scene.Level().UndoCount() == undo + 1);

    // 고른 점에서 잇고 새 점만 고른다.
    REQUIRE(scene.Click(scene.At(SplineTestTo), SplineTestControl));
    REQUIRE(scene.HasCounts(2, 1));
    CHECK(scene.Shows({scene.Point(1)}));
    CHECK(scene.Level().UndoCount() == undo + 2);
    const TerrainSplineNetwork road = scene.Network();
    CHECK(road.segments[0].startPoint == 0 && road.segments[0].endPoint == 1);
    const Vec3d along = road.points[1].location - road.points[0].location;
    CHECK(math::Abs(road.segments[0].startTangentLength - along.Length()) <= SplineTestTolerance);

    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(1, 0) && scene.Shows({start}));
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(0, 0));
    REQUIRE(scene.Redo() && scene.Redo());
    REQUIRE(scene.HasCounts(2, 1));
    CHECK(scene.Shows({scene.Point(1)}));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineMode_ClickSelects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    const ObjectHandle start = scene.Point(0);
    const ObjectHandle end = scene.Point(1);
    const ObjectHandle segment = scene.Segment(0);
    scene.gizmo.takes = 0;
    scene.gizmo.returns = 0;
    const usize undo = scene.Level().UndoCount();

    // 누름은 넘기고(카메라가 끌 수 있다) 클릭이 고른다.
    CHECK(!scene.Press(scene.AtPoint(0)));
    REQUIRE(scene.Click(scene.AtPoint(0)));
    CHECK(scene.Shows({start}) && scene.Level().UndoCount() == undo + 1);
    // 같은 것을 다시 고르면 기록이 없다.
    CHECK(scene.Click(scene.AtPoint(0)) && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Click(scene.AtPoint(1), SplineTestShift) && scene.Shows({start, end}));
    CHECK(scene.Click(scene.AtPoint(0), SplineTestShift) && scene.Shows({end}));
    CHECK(scene.gizmo.takes == 0);

    // segment를 고르면 접선 손잡이가 있는 Scale이고, 점을 고르면 돌아간다. 비우기만 하면 그대로다.
    CHECK(scene.Click(scene.AtSegment(0)) && scene.Shows({segment}));
    CHECK(scene.gizmo.takes == 1 && scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    CHECK(scene.Click(scene.At(SplineTestEmpty)) && scene.ShowsNone());
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    CHECK(scene.Click(scene.AtPoint(1)) && scene.Shows({end}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);

    // Shift로 빈 곳을 누르면 그대로다.
    CHECK(scene.Click(scene.At(SplineTestEmpty), SplineTestShift) && scene.Shows({end}));
    REQUIRE(scene.Undo());
    CHECK(scene.ShowsNone());
    REQUIRE(scene.Undo());
    CHECK(scene.Shows({segment}));

    // 알트와 다른 단추는 카메라와 메뉴의 것이다.
    CHECK(!scene.Click(scene.AtPoint(0), {.alt = true}) && scene.Shows({segment}));
    EditorViewportPointer right = scene.AtPoint(0);
    right.button = EditorViewportButton::Right;
    CHECK(!scene.Press(right));
    // Actor는 고르지 않는다.
    CHECK(!scene.Mode()->AllowsSelection(scene.Owner()));
    CHECK(scene.HasNoLogs());
}

// 점, 선, 면의 차례로 고르고, 지형에 가린 면은 고르지 않는다.
TEST(TerrainSplineMode_ClickPicksFaces) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    constexpr float FaceWidth = 250.0f;
    constexpr double FacePixels = 12.0;
    const auto raise = [&](double height) noexcept {
        return scene.Edit([&](TerrainSplineEdit& edit) noexcept {
            bool isSet = true;
            for (const uint32 point : {0u, 1u}) {
                TerrainSplinePointValues values = edit.Network().points[point];
                values.width = FaceWidth;
                values.location.z += height;
                isSet = isSet && edit.SetPoint(point, values).IsOk();
            }

            return isSet;
        }) && scene.Settle();
    };
    REQUIRE(raise(SplineTestLift) && scene.Click(scene.At(SplineTestEmpty)));
    // 가운데 선과 가장자리의 사이다.
    EditorViewportPointer face = scene.AtSegment(0);
    face.pixel.x += FacePixels; // 길은 화면의 세로로 간다
    REQUIRE(scene.Click(face));
    CHECK(scene.Shows({scene.Segment(0)}));

    REQUIRE(raise(-2.0 * SplineTestLift) && scene.Click(face));
    CHECK(scene.ShowsNone());
    // 선은 가려도 고른다.
    REQUIRE(scene.Click(scene.AtSegment(0)));
    CHECK(scene.Shows({scene.Segment(0)}));
}

TEST(TerrainSplineMode_JoinsAndSplits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    // 고른 것이 없으면 잇지 않고 더한다.
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    REQUIRE(scene.Click(scene.At(SplineTestCorner), SplineTestControl));
    REQUIRE(scene.HasCounts(3, 1) && scene.Narrow());

    REQUIRE(scene.Click(scene.AtPoint(1)));
    const ObjectHandle chosen = scene.Point(1);
    usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Click(scene.AtPoint(2), SplineTestControl));
    CHECK(scene.HasCounts(3, 2) && scene.Shows({chosen}));
    CHECK(scene.Level().UndoCount() == undo + 1);
    const TerrainSplineNetwork joined = scene.Network();
    CHECK(joined.segments[1].startPoint == 1 && joined.segments[1].endPoint == 2);
    // 이미 이어졌거나 자기 자신이면 아무 일도 없다.
    CHECK(scene.Click(scene.AtPoint(2), SplineTestControl));
    CHECK(scene.Click(scene.AtPoint(1), SplineTestControl));
    CHECK(scene.HasCounts(3, 2) && scene.Level().UndoCount() == undo + 1);

    // 고른 점이 없을 때 segment 위면 나눈다. 고른 것을 모두 놓는다.
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    undo = scene.Level().UndoCount();
    REQUIRE(scene.Click(scene.AtSegment(0), SplineTestControl));
    CHECK(scene.HasCounts(4, 3) && scene.ShowsNone());
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(3, 2));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineMode_Keys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));

    // 고른 것이 없으면 key를 넘긴다. gizmo 방식과 보기 맞춤의 key다.
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    for (const input::Key key :
         {input::Key::R, input::Key::F, input::Key::T, input::Key::End, input::Key::F4}) {
        CHECK(!scene.Key(key));
    }

    CHECK(!scene.Key(input::Key::A, SplineTestControl));

    // F는 segment만 받는다.
    REQUIRE(scene.Click(scene.AtPoint(1)));
    CHECK(!scene.Key(input::Key::F) && !scene.Key(input::Key::A));
    requests.count = 0;
    CHECK(scene.Key(input::Key::F4) && requests.count == 1);
    const ObjectHandle middle = scene.Point(1);
    CHECK(requests.Has(Span<const ObjectHandle>(&middle, 1)));

    // R: 비튼 회전이 이웃을 따른다. 되풀이는 먹기만 한다.
    const double turned = scene.Network().points[1].rotation.yaw;
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        TerrainSplinePointValues values = edit.Network().points[1];
        values.rotation.yaw += 40.0;
        return edit.SetPoint(1, values).IsOk();
    }));
    usize undo = scene.Level().UndoCount();
    CHECK(scene.Key(input::Key::R, {}, true) && scene.Level().UndoCount() == undo);
    CHECK(scene.Key(input::Key::R) && scene.Level().UndoCount() == undo + 1);
    CHECK(math::Abs(scene.Network().points[1].rotation.yaw - turned) < 40.0);

    // End: 띄운 점이 땅에 붙는다.
    const Vec3d ground = scene.WorldOf(1);
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        TerrainSplinePointValues values = edit.Network().points[1];
        values.location.z += SplineTestLift;
        return edit.SetPoint(1, values).IsOk();
    }));
    CHECK(scene.Key(input::Key::End) && IsSplineAt(scene.WorldOf(1), ground));

    // Ctrl + A: 이어진 점 모두다.
    CHECK(scene.Key(input::Key::A, SplineTestControl));
    CHECK(scene.Shows({scene.Point(0), scene.Point(1), scene.Point(2)}));

    // T: 뒤집힌 접선이 앞을 본다. F: 시작과 끝이 바뀐다.
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        TerrainSplineSegmentValues values = edit.Network().segments[0];
        values.startTangentLength = -values.startTangentLength;
        return edit.SetSegment(0, values).IsOk();
    }));
    CHECK(scene.Network().segments[0].startTangentLength < 0.0f);
    CHECK(scene.Key(input::Key::T) && scene.Network().segments[0].startTangentLength > 0.0f);
    REQUIRE(scene.Click(scene.AtSegment(0)));
    undo = scene.Level().UndoCount();
    CHECK(scene.Key(input::Key::F) && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Network().segments[0].startPoint == 1);
    CHECK(scene.HasNoLogs());
    levels.RemoveListener(requests);
}

// spline layer가 숨었거나 잠겼으면 고칠 수 없고 까닭을 알린다. 고르기는 된다.
TEST(TerrainSplineMode_BlockedByLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None);
    REQUIRE(scene.AddSplineLayer());
    // 고른 layer가 무엇이든 spline layer만 본다.
    CHECK(scene.Mode()->Block() == TerrainEditBlock::None && scene.SplineDrag() != nullptr);
    REQUIRE(scene.SetLocked(true) && scene.Settle());
    CHECK(scene.Mode()->Block() == TerrainEditBlock::SplinesLocked);
    CHECK(scene.SplineDrag() == nullptr);

    REQUIRE(scene.Click(scene.AtPoint(0)));
    CHECK(scene.Shows({scene.Point(0)}) && scene.blocks.IsEmpty());
    REQUIRE(scene.Click(scene.At(SplineTestEmpty), SplineTestControl));
    CHECK(scene.HasCounts(2, 1));
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::SplinesLocked);
    // 지형 밖을 누르면 알릴 것이 없다.
    CHECK(scene.Click(scene.At(SplineTestOutside), SplineTestControl));
    CHECK(scene.blocks.Size() == 1);

    CHECK(scene.Key(input::Key::A, SplineTestControl) && scene.blocks.Size() == 1);
    CHECK(scene.Key(input::Key::R) && scene.blocks.Size() == 2);
    scene.Delete();
    CHECK(scene.HasCounts(2, 1) && scene.blocks.Size() == 3);

    REQUIRE(scene.SetLocked(false) && scene.SetVisible(false) && scene.Settle());
    CHECK(scene.Mode()->Block() == TerrainEditBlock::SplinesHidden);
    REQUIRE(scene.SetVisible(true) && scene.Settle());
    CHECK(scene.Click(scene.At(SplineTestEmpty), SplineTestControl) && scene.HasCounts(3, 3));
}

TEST(TerrainSplineMode_DeletesSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    CHECK(scene.DeleteState() == EditorModeEditState::Skip);

    // 끝의 점은 묻지 않는다.
    REQUIRE(scene.Click(scene.AtPoint(2)));
    CHECK(scene.DeleteState() == EditorModeEditState::Process);
    usize undo = scene.Level().UndoCount();
    const ObjectHandle corner = scene.Point(2);
    scene.Delete();
    CHECK(scene.splineQuestion.count == 0 && scene.HasCounts(2, 1) && scene.ShowsNone());
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(3, 2) && scene.Shows({scene.Point(2)}));
    CHECK(scene.Point(2) == corner);

    // 두 이웃을 이을 수 있으면 묻는다. 답하기 전에는 그대로다.
    REQUIRE(scene.Click(scene.AtPoint(1)));
    undo = scene.Level().UndoCount();
    scene.Delete();
    CHECK(scene.splineQuestion.count == 1 && scene.HasCounts(3, 2));
    // 아무것도 지우지 않았으면 고른 것도 그대로고 기록이 없다.
    scene.Reply(Answer::Keep);
    CHECK(scene.HasCounts(3, 2) && scene.Shows({scene.Point(1)}));
    CHECK(scene.Level().UndoCount() == undo);
    scene.Delete();
    scene.Reply(Answer::Join);
    CHECK(scene.HasCounts(2, 1));
    REQUIRE(scene.Undo());
    REQUIRE(scene.HasCounts(3, 2) && scene.Click(scene.AtPoint(1)));
    scene.Delete();
    scene.Reply(Answer::Delete);
    CHECK(scene.HasCounts(2, 0));
    REQUIRE(scene.Undo());

    // segment를 지워도 점은 남는다.
    REQUIRE(scene.Click(scene.AtSegment(0)));
    scene.Delete();
    CHECK(scene.HasCounts(3, 1) && scene.splineQuestion.count == 3);
    CHECK(scene.HasNoLogs());
}

// 여러 점을 지우면 점마다 묻고, 마지막 답 뒤에 undo 하나로 지운다.
TEST(TerrainSplineMode_DeletionAsksEachPoint) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    constexpr IntVec2 Last{1, 1};
    REQUIRE(scene.Click(scene.At(Last), SplineTestControl) && scene.HasCounts(4, 3));
    REQUIRE(scene.Click(scene.AtPoint(1)));
    REQUIRE(scene.Click(scene.AtPoint(2), SplineTestShift));
    const usize undo = scene.Level().UndoCount();
    scene.Delete();
    CHECK(scene.splineQuestion.count == 1);
    scene.Reply(Answer::Join);
    CHECK(scene.splineQuestion.count == 2 && scene.HasCounts(4, 3));
    CHECK(scene.Level().UndoCount() == undo);
    scene.Reply(Answer::Join);
    CHECK(scene.HasCounts(2, 1) && scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(4, 3) && scene.Shows({scene.Point(1), scene.Point(2)}));

    // 창을 열지 못하면 아무것도 지우지 않는다.
    scene.splineQuestion.opens = false;
    scene.Delete();
    CHECK(scene.HasCounts(4, 3) && scene.splineQuestion.count == 3);
    scene.splineQuestion.opens = true;

    // 묻는 동안 spline layer가 잠기면 답해도 지우지 않고 까닭을 알린다.
    REQUIRE(scene.AddSplineLayer());
    scene.Delete();
    CHECK(scene.splineQuestion.count == 4 && scene.SetLocked(true));
    scene.Reply(Answer::Join);
    CHECK(scene.HasCounts(4, 3) && scene.splineQuestion.count == 4);
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::SplinesLocked);
    REQUIRE(scene.SetLocked(false) && scene.Settle());

    // 묻는 동안 도구를 바꾸면 늦은 답은 쓰지 않는다.
    scene.Delete();
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Settle());
    scene.Reply(Answer::Delete);
    CHECK(scene.HasCounts(4, 3));
}

TEST(TerrainSplineMode_LeavesTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));
    REQUIRE(scene.Click(scene.AtSegment(0)));
    CHECK(requests.count == 1 && requests.last.Size() == 1);
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    const auto isShown = [&]() noexcept {
        return scene
            .WithSplines([](TerrainSplinesComponent& component) noexcept {
                return component.IsShownForTool();
            })
            .Value();
    };
    CHECK(isShown());

    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(!isShown() && requests.count == 2 && requests.last.IsEmpty());
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);
    CHECK(scene.DeleteState() == EditorModeEditState::Skip);
    // 다른 도구에서는 클릭을 받지 않는다.
    CHECK(!scene.Key(input::Key::R));

    // 다시 들어오면 고른 것이 없고, 고른 Actor도 놓는다.
    const ObjectHandle owner = scene.Owner();
    REQUIRE(scene.Select(Span<const ObjectHandle>(&owner, 1)));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Splines) && scene.Settle());
    CHECK(isShown() && scene.ShowsNone());
    CHECK(levels.Document()->Selection().Elements().IsEmpty());

    // 모드가 끝나도 그림을 거둔다.
    REQUIRE(scene.Click(scene.AtPoint(0)));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!isShown());
    CHECK(scene.HasNoLogs());
    levels.RemoveListener(requests);
}

// 다른 지형의 spline을 누르면 그 지형이 대상이 된다. undo는 대상도 돌려놓는다.
TEST(TerrainSplineMode_FollowsOtherTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env));
    REQUIRE(scene.Click(scene.At(SplineTestFrom), SplineTestControl) && scene.Narrow());
    const ObjectHandle mine = scene.Point(0);
    const Guid other = scene.AddOtherTerrain();
    REQUIRE(!(other == Guid{}));
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));

    REQUIRE(scene.Click(scene.At(SplineTestTo)));
    CHECK(scene.Mode()->TerrainGuid() == other);
    REQUIRE(requests.last.Size() == 1);
    const ObjectHandle theirs = requests.last[0];
    CHECK(!(theirs == mine));
    REQUIRE(scene.Undo());
    CHECK(scene.Mode()->TerrainGuid() == scene.tools.guid && scene.Shows({mine}));
    CHECK(requests.Has(Span<const ObjectHandle>(&mine, 1)));

    // 대상을 바꾸면 앞 지형에서 고른 것은 놓는다.
    REQUIRE(scene.Mode()->SetTerrain(other) && scene.Settle());
    CHECK(scene.ShowsNone() && requests.last.IsEmpty());
    CHECK(scene.HasNoLogs());
    levels.RemoveListener(requests);
}

// Shift로 눌러도 다른 지형의 것만 남고, 고른 점 없이 Ctrl로 누르면 그 지형에서 나눈다.
TEST(TerrainSplineMode_EditsOtherTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env));
    REQUIRE(scene.Click(scene.At(SplineTestFrom), SplineTestControl) && scene.Narrow());
    const Guid mine = scene.tools.guid;
    const Guid other = scene.AddOtherTerrain(true);
    REQUIRE(!(other == Guid{}));
    REQUIRE(scene.Click(scene.At(SplineTestTo), SplineTestShift));
    CHECK(scene.Mode()->TerrainGuid() == other);
    scene.tools.guid = other;
    CHECK(scene.Shows({scene.Point(0)}));
    const EditorViewportPointer middle = scene.AtSegment(0);

    REQUIRE(scene.Mode()->SetTerrain(mine) && scene.Settle());
    CHECK(scene.ShowsNone());
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Click(middle, SplineTestControl));
    CHECK(scene.Mode()->TerrainGuid() == other && scene.HasCounts(3, 2));
    CHECK(scene.Level().UndoCount() > undo && scene.ShowsNone());
    scene.tools.guid = mine;
    CHECK(scene.HasCounts(1, 0) && scene.HasNoLogs());
}

// 자동 회전을 끄면 있던 점은 그대로고 새 점만 돈다.
TEST(TerrainSplineMode_KeepsRotationWhenOff) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env));
    scene.Mode()->SetSplineOptions({.autoRotates = false});
    REQUIRE(scene.PlaceRoad());
    TerrainSplineNetwork road = scene.Network();
    CHECK(road.points[0].rotation == Rotator<double>());
    const double last = road.points[1].rotation.yaw;
    REQUIRE(scene.Click(scene.At(SplineTestCorner), SplineTestControl) && scene.HasCounts(3, 2));
    road = scene.Network();
    CHECK(road.points[1].rotation.yaw == last);
    CHECK(math::Abs(road.points[2].rotation.yaw) > 1.0);

    // R은 설정과 상관없이 돌린다. 앞을 보게 하면 앞뒤 방향의 가운데다.
    REQUIRE(scene.Click(scene.AtPoint(1)));
    REQUIRE(scene.Key(input::Key::R));
    CHECK(math::Abs(scene.Network().points[1].rotation.yaw - last) > 1.0);
    scene.Mode()->SetSplineOptions({.autoRotates = true, .rotatesForward = true});
    REQUIRE(scene.Key(input::Key::R));
    const Vec3d forward = scene.Network().points[1].rotation.Vector();
    const Vec3d along = scene.WorldOf(2) - scene.WorldOf(0);
    CHECK(Dot(forward, along) > 0.0);
    CHECK(scene.HasNoLogs());
}

// 점, 선, 면에 맞지 않은 클릭은 화면이 찾은 메시로 고른다: 만든 점이나 segment다. 만든 메시가
// 아니거나 만든 것이 없어졌으면 빈 곳을 누른 것과 같다.
TEST(TerrainSplineMode_PicksMadeMeshes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    World& world = scene.tools.setup.GetWorld();
    const ObjectHandle point = scene.Point(1);
    const ObjectHandle segment = scene.Segment(1);
    ObjectHandle ofPoint;
    ObjectHandle ofSegment;
    ObjectHandle ofGone;
    ObjectHandle other;
    {
        auto unrecorded = scene.Level().BeginUnrecorded();
        REQUIRE(unrecorded);
        auto holder = world.SpawnActor<TerrainSplineMeshesActor>(SpawnParams{});
        REQUIRE(holder);
        const auto add = [&](StringView source) noexcept {
            auto name = world.Objects().Names()->TryIntern(source);
            auto made = world.AddComponent<StaticMeshComponent>(holder.Value());
            CHECK((name && made));
            CHECK(world.With<TerrainSplineMeshesActor>(
                holder.Value(), [&](TerrainSplineMeshesActor& meshes) noexcept {
                    TerrainSplineMeshRecord record;
                    record.component = WeakObjectRef<StaticMeshComponent>(made.Value());
                    record.source = name.Value();
                    meshes.terrainGuid = scene.tools.guid;
                    return meshes.meshes.TryPushBack(record);
                }));
            return made ? made.Value() : ObjectHandle{};
        };
        const auto nameOf = [&](ObjectHandle object) noexcept {
            String name(env.allocator);
            CHECK(world.Objects().GetName(world.Access(), object, name));
            return name;
        };
        ofPoint = add(nameOf(point).View());
        ofSegment = add(nameOf(segment).View());
        ofGone = add("GoneSplineSegment");
        REQUIRE(world.With<TerrainSplineMeshesActor>(
            holder.Value(),
            [&](TerrainSplineMeshesActor& meshes) noexcept { other = meshes.SceneRootHandle(); }));
    }

    REQUIRE(scene.Settle());
    scene.gizmo.takes = 0;
    const auto click = [&](ObjectHandle picked, const EditorViewportModifiers& held = {}) noexcept {
        scene.picked = picked;
        return scene.Click(scene.At(SplineTestEmpty), held);
    };
    CHECK(click(ofSegment) && scene.Shows({segment}));
    CHECK(scene.gizmo.takes == 1 && scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    CHECK(click(ofPoint) && scene.Shows({point}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);
    CHECK(click(ofSegment, SplineTestShift) && scene.Shows({point, segment}));
    CHECK(click(ofPoint, SplineTestShift) && scene.Shows({segment}));

    // Shift로 다른 것을 누르면 그대로고, 그냥 누르면 놓는다.
    for (const ObjectHandle nothing : {ofGone, other, ObjectHandle{}}) {
        REQUIRE(click(ofSegment));
        CHECK(click(nothing, SplineTestShift) && scene.Shows({segment}));
        CHECK(click(nothing) && scene.ShowsNone());
    }

    // 점과 선이 먼저다. Alt는 카메라의 것이다.
    CHECK(scene.Click(scene.AtPoint(0)) && scene.Shows({scene.Point(0)}));
    CHECK(!click(ofSegment, {.alt = true}) && scene.Shows({scene.Point(0)}));
    scene.picked = ofSegment;
    CHECK(scene.Click(scene.AtPoint(0)) && scene.Shows({scene.Point(0)}));

    // 다른 도구에서는 받지 않는다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Settle());
    {
        EditorModeCall call(scene.modes);
        CHECK(!call.Mode()->OnPicked(*scene.view, {}, {ofSegment}));
    }

    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineMode_DrawsForwardLines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineInputScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    CHECK(scene.LineCount() > 0);
    // segment만 고르면 앞쪽 선이 없고, 위에서 본 화면이라 접선 손잡이도 없다.
    REQUIRE(scene.Click(scene.AtSegment(0)));
    CHECK(scene.LineCount() == 0);
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    CHECK(scene.LineCount() == 0);
}

} // namespace rocks::test::terrain_editor::spline_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
