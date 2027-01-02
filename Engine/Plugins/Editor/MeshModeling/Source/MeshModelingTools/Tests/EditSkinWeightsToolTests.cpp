#include "EditSkinWeightsTestHost.h"

#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/ViewDesc.h>

// Edit Skin Weights의 붓 시험이다(Docs/Design/MeshModeling 6.8절). 누르고, 획과 키가 남기는 것을
// 본다.
namespace edit_skin_weights_tool_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::edit_skin_weights_test;

// 획 하나가 되돌리기 하나이고, 칠한 것이 있어야 수락한다.
TEST(EditSkinWeightsTool_AStrokeIsOneUndo) {
    PaintHost host;
    REQUIRE(host.Start());
    CHECK(host.hasNotice && host.preview != nullptr && !host.session.CanAccept());
    TransactionHistory& history = host.History();
    const usize before = history.UndoCount();

    REQUIRE(host.session.OnPress(host.At(MiddlePlace)));
    CHECK(host.WeightOf(Arm) == 1.0f && history.UndoCount() == before);
    // 끄는 것은 프레임마다 한 번 찍고, 밀린 것은 뗄 때 찍는다.
    host.session.OnDrag(host.At({2.0, 2.0, 0.0}));
    CHECK(host.WeightOf(Arm, 2 * (GridSize + 1) + 2) == 0.0f && host.session.NeedsTick());
    host.session.OnDrag(host.At({8.0, 2.0, 0.0}));
    host.session.Tick(0.0);
    CHECK(host.WeightOf(Arm, 2 * (GridSize + 1) + 2) == 0.0f &&
          host.WeightOf(Arm, 2 * (GridSize + 1) + 8) == 1.0f && !host.session.NeedsTick());
    host.session.OnDrag(host.At({2.0, 8.0, 0.0}));
    host.session.OnRelease(host.At({2.0, 8.0, 0.0}));
    CHECK(host.WeightOf(Arm, 8 * (GridSize + 1) + 2) == 1.0f);
    CHECK(history.UndoCount() == before + 1 && host.session.CanAccept());

    REQUIRE(history.Undo());
    CHECK(host.WeightOf(Arm) == 0.0f && host.WeightOf(Root) == 1.0f && !host.session.CanAccept() &&
          host.session.IsActive());
    REQUIRE(history.Redo());
    CHECK(host.WeightOf(Arm) == 1.0f && host.session.CanAccept());
}

TEST(EditSkinWeightsTool_Accepts) {
    PaintHost host;
    REQUIRE(host.Start());
    host.Click(MiddlePlace);
    host.commitError = ErrorCode::OutOfMemory;
    CHECK(!host.session.End(MeshToolEnd::Accept));
    // 넘기지 못해도 칠한 것이 남고 이어서 칠한다.
    REQUIRE(host.session.IsActive() && host.preview != nullptr);
    CHECK(host.WeightOf(Arm) == 1.0f && host.session.CanAccept() && !host.colors.IsEmpty());
    host.Click({2.0, 2.0, 0.0});

    host.commitError = ErrorCode::None;
    REQUIRE(host.session.End(MeshToolEnd::Accept));
    CHECK(host.commits == 1u && host.preview == nullptr && !host.session.IsActive());
    CHECK(PaintHost::WeightIn(host.mesh, Arm, Middle) == 1.0f &&
          PaintHost::WeightIn(host.mesh, Arm, 2 * (GridSize + 1) + 2) == 1.0f &&
          PaintHost::WeightIn(host.mesh, Arm, GridSize) == 0.0f);

    // 취소하면 메시가 그대로다.
    REQUIRE(host.session.Start("EditSkinWeights"));
    host.Click({8.0, 8.0, 0.0});
    REQUIRE(host.session.End(MeshToolEnd::Cancel));
    CHECK(host.commits == 1u &&
          PaintHost::WeightIn(host.mesh, Arm, 8 * (GridSize + 1) + 8) == 0.0f);
}

// 첫 획을 끄는 중에 수락해도 그 획이 남는다.
TEST(EditSkinWeightsTool_AcceptKeepsTheStrokeInProgress) {
    PaintHost host;
    REQUIRE(host.Start());
    REQUIRE(host.session.OnPress(host.At(MiddlePlace)));
    REQUIRE(host.session.AcceptOrComplete());
    CHECK(!host.session.IsActive() && host.commits == 1u &&
          PaintHost::WeightIn(host.mesh, Arm, Middle) == 1.0f && host.History().CheckIdle());
}

TEST(EditSkinWeightsTool_PressesOffTheMesh) {
    PaintHost host;
    REQUIRE(host.Start());
    const usize before = host.History().UndoCount();
    // 빈 곳의 누름도 도구가 먹지만 남는 것은 없다.
    host.Click(EmptyPlace);
    CHECK(!host.session.CanAccept() && host.History().UndoCount() == before);

    // 끌다가 들어오면 그때부터 칠한다.
    REQUIRE(host.session.OnPress(host.At(EmptyPlace)));
    host.session.OnDrag(host.At(MiddlePlace));
    host.session.Tick(0.0);
    CHECK(host.WeightOf(Arm) == 1.0f);
    host.session.OnDrag(host.At(EmptyPlace));
    host.session.OnRelease(host.At(EmptyPlace));
    CHECK(host.History().UndoCount() == before + 1);

    // 카메라의 누름은 먹지 않는다.
    CHECK(!host.session.OnPress(host.At(MiddlePlace, {.alt = true})));
    EditorViewportPointer right = host.At(MiddlePlace);
    right.button = EditorViewportButton::Right;
    CHECK(!host.session.OnPress(right));
}

// 그리기 전에는 맞는 것이 없고, 자세가 바뀌면 보이는 자리를 맞힌다.
TEST(EditSkinWeightsTool_PaintsTheShownPose) {
    PaintHost host;
    host.isDrawn = false;
    REQUIRE(host.Start());
    host.Click(MiddlePlace);
    CHECK(!host.session.CanAccept());
    host.isDrawn = true;
    host.Click(MiddlePlace);
    CHECK(host.WeightOf(Arm) == 1.0f);

    host.pose = {-20.0, 0.0, 0.0};
    ++host.shownRevision;
    host.Click({-18.0, 2.0, 0.0});
    CHECK(host.WeightOf(Arm, 2 * (GridSize + 1) + 2) == 1.0f);
}

TEST(EditSkinWeightsTool_ModifierKeys) {
    PaintHost host;
    REQUIRE(host.Start());
    host.Click(MiddlePlace);
    // Ctrl은 누를 때의 것이 획의 끝까지 간다.
    REQUIRE(host.session.OnPress(host.At(MiddlePlace, {.control = true})));
    host.session.OnDrag(host.At({5.0, 6.0, 0.0}));
    host.session.OnRelease(host.At({5.0, 6.0, 0.0}));
    CHECK(host.WeightOf(Arm) == 0.0f && host.WeightOf(Arm, Middle + GridSize + 1) == 0.0f);

    // Shift는 설정의 방식을 건드리지 않고, 초점을 잃으면 뗀 것이다.
    const EditSkinWeightsToolSettings& settings = host.Settings();
    CHECK(host.Key(input::Key::LeftShift, true, {.shift = true}));
    CHECK(settings.shownMode == EditSkinWeightsMode::Relax &&
          settings.mode == EditSkinWeightsMode::Add);
    CHECK(host.Key(input::Key::LeftShift, false));
    CHECK(settings.shownMode == EditSkinWeightsMode::Add);
    host.session.OnHover(host.At(MiddlePlace, {.shift = true}));
    CHECK(settings.shownMode == EditSkinWeightsMode::Relax);
    host.session.OnViewFocusLost();
    CHECK(settings.shownMode == EditSkinWeightsMode::Add);

    // Shift 획은 Relax다. 고르게 칠한 곳의 가장자리가 번진다.
    host.Click(MiddlePlace);
    CHECK(host.WeightOf(Arm, Middle + 1) == 1.0f);
    host.Click({6.0, 5.0, 0.0}, {.shift = true});
    const float relaxed = host.WeightOf(Arm, Middle + 1);
    CHECK(relaxed < 1.0f && relaxed > 0.0f);
}

TEST(EditSkinWeightsTool_BrushKeys) {
    PaintHost host;
    REQUIRE(host.Start());
    REQUIRE(host.Set("add.strength", 0.5f));
    REQUIRE(host.Set("add.falloff", 0.5f));
    REQUIRE(host.Set("relax.falloff", 0.5f));
    TransactionHistory& history = host.History();
    const EditSkinWeightsToolSettings& settings = host.Settings();
    const usize before = history.UndoCount();

    // 누르고 있는 동안의 되풀이가 되돌리기 하나다.
    CHECK(host.Key(input::Key::RightBracket, true));
    CHECK(host.Key(input::Key::RightBracket, true, {}, true));
    CHECK(host.Key(input::Key::RightBracket, false));
    CHECK(IsClose(settings.radius, 1.5 * 1.1 * 1.1) && history.UndoCount() == before + 1);
    REQUIRE(history.Undo());
    CHECK(settings.radius == 1.5f);

    const auto press = [&host](input::Key key, EditorViewportModifiers held) noexcept {
        CHECK(host.Key(key, true, held));
        CHECK(host.Key(key, false, held));
    };
    press(input::Key::RightBracket, {.control = true});
    CHECK(IsClose(settings.add.strength, 0.52));
    press(input::Key::LeftBracket, {.control = true});
    CHECK(IsClose(settings.add.strength, 0.5));

    // Shift는 키의 일부라 Falloff는 고른 방식의 것이다.
    CHECK(host.Key(input::Key::LeftShift, true, {.shift = true}));
    press(input::Key::RightBracket, {.control = true, .shift = true});
    CHECK(IsClose(settings.add.falloff, 0.52) && settings.relax.falloff == 0.5f);
    CHECK(host.Key(input::Key::LeftShift, false));
    CHECK(!host.Key(input::Key::RightBracket, true, {.alt = true}));

    // 범위의 끝이다. 이미 넘은 것은 늘리지도 줄여 자르지도 않는다.
    REQUIRE(host.Set("radius", 0.01f));
    press(input::Key::LeftBracket, {});
    CHECK(settings.radius == 0.01f);
    REQUIRE(host.Set("radius", 999.0f));
    press(input::Key::RightBracket, {});
    CHECK(settings.radius == 1000.0f);
    REQUIRE(host.Set("radius", 2000.0f));
    press(input::Key::RightBracket, {});
    CHECK(settings.radius == 2000.0f);
}

// B를 누르고 끌면 가로는 Radius, 세로는 Strength이고 되돌리기 하나다.
TEST(EditSkinWeightsTool_AdjustDrag) {
    PaintHost host;
    REQUIRE(host.Start());
    REQUIRE(host.Set("add.strength", 0.5f));
    const EditSkinWeightsToolSettings& settings = host.Settings();
    const usize before = host.History().UndoCount();
    CHECK(host.Key(input::Key::B, true));
    const EditorViewportPointer start = host.At(MiddlePlace);
    REQUIRE(host.session.OnPress(start));
    CHECK(host.hasPointerText && host.pointerPlace.x == start.pixel.x);

    EditorViewportPointer pointer = start;
    pointer.pixel.x += 20.0;
    host.session.OnDrag(pointer);
    // 픽셀마다 맞은 거리의 0.001배다.
    CHECK(IsClose(settings.radius, 1.5 + 20.0 * 0.001 * ViewHeight, 0.01) &&
          settings.add.strength == 0.5f);
    // 세로로 더 움직이면 그 자리부터 Strength를 센다.
    pointer.pixel.y -= 30.0;
    host.session.OnDrag(pointer);
    CHECK(settings.add.strength == 0.5f);
    pointer.pixel.y -= 20.0;
    host.session.OnDrag(pointer);
    CHECK(IsClose(settings.add.strength, 0.6));
    host.session.OnRelease(pointer);
    CHECK(!host.hasPointerText && host.History().UndoCount() == before + 1);
    REQUIRE(host.History().Undo());
    CHECK(settings.radius == 1.5f && settings.add.strength == 0.5f);

    // 빈 곳에서는 시작하지 않고 칠하지도 않는다.
    host.Click(EmptyPlace);
    CHECK(!host.hasPointerText && host.History().UndoCount() == before);
    CHECK(host.Key(input::Key::B, false));
    CHECK(!host.session.CanAccept());
}

// 고른 본이 없으면 알리고 Relax만 칠한다.
TEST(EditSkinWeightsTool_WithoutABone) {
    PaintHost host;
    REQUIRE(host.Start());
    host.Click(MiddlePlace);
    const uint32 told = host.notices;
    host.bone = {};
    host.session.NoteCurrentBone();
    CHECK(host.notices == told + 1);
    host.Click({2.0, 2.0, 0.0});
    CHECK(host.WeightOf(Root, 2 * (GridSize + 1) + 2) == 1.0f);
    host.Click({6.0, 5.0, 0.0}, {.shift = true});
    CHECK(host.WeightOf(Arm, Middle + 1) < 1.0f);
}

TEST(EditSkinWeightsTool_Colors) {
    PaintHost host;
    REQUIRE(host.Start());
    REQUIRE(host.colors.Size() == host.mesh.VertexIdLimit());
    CHECK(host.colors[Middle].r == 0.0f);
    host.Click(MiddlePlace);
    CHECK(host.weightNotes > 0u && host.colors[Middle].r == 1.0f && host.colors[0].r == 0.0f);

    // 본을 바꾸면 그 본의 것을 보인다.
    host.bone = Root;
    host.session.NoteCurrentBone();
    CHECK(host.colors[Middle].r == 0.0f && host.colors[0].r == 1.0f);
    REQUIRE(host.SetEnum("colorMode", EditSkinWeightsColor::Ramp));
    CHECK(host.colors[Middle].r == 0.8f && host.colors[0].g == 0.0f);
    REQUIRE(host.SetEnum("colorMode", EditSkinWeightsColor::FullMaterial));
    CHECK(host.colors.IsEmpty());
    host.Click({2.0, 2.0, 0.0});
    REQUIRE(host.SetEnum("colorMode", EditSkinWeightsColor::BoneColors));
    CHECK(host.colors.Size() == host.mesh.VertexIdLimit());
}

// 붓은 바깥 원, 안쪽 원, 법선을 그린다. 메시를 벗어나면 마지막 자리에 남는다.
TEST(EditSkinWeightsTool_DrawsTheBrush) {
    PaintHost host;
    REQUIRE(host.Start());
    const auto count = [&host]() noexcept {
        SceneViewElements elements(host.allocator);
        CHECK(host.session.DrawElements(render::ViewDesc{}, elements));
        return elements.Lines(render::RenderDepthGroup::Foreground).Size();
    };
    CHECK(count() == 0u);
    host.session.OnHover(host.At(MiddlePlace));
    const usize drawn = count();
    CHECK(drawn > 32u);
    host.session.OnHover(host.At(EmptyPlace));
    CHECK(count() == drawn);
}

// 고리를 풀면 모두 같은 반지름에서 시작하고, 이으면 보이던 방식의 것이 남는다.
TEST(EditSkinWeightsTool_LinkedRadius) {
    SystemAllocator allocator;
    EditSkinWeightsToolSettings settings(allocator);
    settings.radius = 3.0f;
    settings.SetRadiusLinked(false);
    CHECK(settings.RadiusOf(EditSkinWeightsMode::Add) == 3.0f &&
          settings.RadiusOf(EditSkinWeightsMode::Relax) == 3.0f);
    settings.relax.radius = 7.0f;
    CHECK(settings.RadiusOf(EditSkinWeightsMode::Add) == 3.0f);
    settings.shownMode = EditSkinWeightsMode::Relax;
    settings.SetRadiusLinked(true);
    CHECK(settings.radius == 7.0f && settings.RadiusOf(EditSkinWeightsMode::Add) == 7.0f);
}

} // namespace edit_skin_weights_tool_tests_file
