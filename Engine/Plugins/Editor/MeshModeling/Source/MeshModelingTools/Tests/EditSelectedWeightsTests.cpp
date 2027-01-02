#include "EditSkinWeightsTestHost.h"

#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/ViewDesc.h>

// 정점을 골라 가중치를 고치는 시험이다(Docs/Design/MeshModeling 7.11절).
namespace edit_selected_weights_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::edit_skin_weights_test;

namespace {

constexpr uint32 Left = 1;
constexpr uint32 Right = 2;

constexpr uint32 VertexAt(uint32 x, uint32 y) noexcept {
    return y * (GridSize + 1) + x;
}

Vec3d PlaceOf(uint32 x, uint32 y) noexcept {
    return Vec3d(static_cast<double>(x), static_cast<double>(y), 0.0);
}

// 정점을 고르는 방식으로 켠다.
bool StartSelecting(PaintHost& host) noexcept {
    return host.Start() && host.SetEnum("editingMode", EditSkinWeightsEditingMode::Mesh) &&
           host.SetEnum("element", EditSkinWeightsElement::Vertices);
}

template <usize Count>
bool Selects(const PaintHost& host, MeshElementKind kind, const uint32 (&ids)[Count]) noexcept {
    const MeshElementSelection& selection = host.Selection();
    if (selection.Ids().Size() != Count) {
        return false;
    }

    for (const uint32 id : ids) {
        if (!selection.Contains(kind, id)) {
            return false;
        }
    }

    return true;
}

template <usize Count>
bool SelectsVertices(const PaintHost& host, const uint32 (&ids)[Count]) noexcept {
    return Selects(host, MeshElementKind::Vertex, ids);
}

void Marquee(PaintHost& host, const Vec3d& from, const Vec3d& to,
             EditorViewportModifiers held = {}) noexcept {
    CHECK(host.session.OnPress(host.At(from, held)));
    host.session.OnDrag(host.At(to, held));
    host.session.Tick(0.0);
    host.session.OnRelease(host.At(to, held));
}

} // namespace

// 누름 하나가 되돌리기 하나다. 고르기만 해서는 수락할 수 없다.
TEST(EditSelectedWeights_Clicks) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    TransactionHistory& history = host.History();
    const usize before = history.UndoCount();
    host.Click(MiddlePlace);
    CHECK(SelectsVertices(host, {Middle}) && history.UndoCount() == before + 1);
    CHECK(host.Actions().HasSelection() && !host.session.CanAccept());

    host.Click(PlaceOf(2, 2), {.shift = true});
    CHECK(SelectsVertices(host, {Middle, VertexAt(2, 2)}));
    // 이미 고른 것을 더하면 남는 것이 없다.
    host.Click(PlaceOf(2, 2), {.shift = true});
    CHECK(history.UndoCount() == before + 2);
    host.Click(MiddlePlace, {.control = true});
    CHECK(SelectsVertices(host, {VertexAt(2, 2)}));
    host.Click(MiddlePlace, {.control = true, .shift = true});
    host.Click(PlaceOf(2, 2), {.control = true, .shift = true});
    CHECK(SelectsVertices(host, {Middle}));

    // 빈 곳은 그냥 누를 때만 푼다.
    host.Click(EmptyPlace, {.shift = true});
    CHECK(SelectsVertices(host, {Middle}));
    host.Click(EmptyPlace);
    CHECK(host.Selection().IsEmpty() && !host.Actions().HasSelection());
    REQUIRE(history.Undo());
    CHECK(SelectsVertices(host, {Middle}));
    REQUIRE(history.Redo());
    CHECK(host.Selection().IsEmpty());

    // 카메라의 누름은 먹지 않는다.
    CHECK(!host.session.OnPress(host.At(MiddlePlace, {.alt = true})));
}

// 더하거나 뺄 때는 단추가 아니라 고른 것의 종류가 잡힌다.
TEST(EditSelectedWeights_AddsTheSelectedKind) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    host.Click(MiddlePlace);
    REQUIRE(host.SetEnum("element", EditSkinWeightsElement::Faces));
    host.Click(PlaceOf(2, 2), {.shift = true});
    CHECK(SelectsVertices(host, {Middle, VertexAt(2, 2)}));
    host.Click({2.2, 2.2, 0.0});
    const uint32 face = 2 * (2 * GridSize + 2);
    CHECK(Selects(host, MeshElementKind::Triangle, {face}));
}

TEST(EditSelectedWeights_Marquee) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    TransactionHistory& history = host.History();
    const usize before = history.UndoCount();
    REQUIRE(host.session.OnPress(host.At({1.5, 1.5, 0.0})));
    host.session.OnDrag(host.At({3.5, 3.5, 0.0}));
    // 프레임마다 한 번 고르고, 끄는 동안 바로 보인다.
    CHECK(host.Selection().IsEmpty() && host.session.NeedsTick());
    host.session.Tick(0.0);
    const uint32 inside[] = {VertexAt(2, 2), VertexAt(3, 2), VertexAt(2, 3), VertexAt(3, 3)};
    CHECK(SelectsVertices(host, inside) && history.UndoCount() == before);
    CHECK(!history.Undo());
    host.session.OnRelease(host.At({3.5, 3.5, 0.0}));
    CHECK(SelectsVertices(host, inside) && history.UndoCount() == before + 1);

    // 좁히면 끌기 전에 고른 것으로 돌아간다.
    REQUIRE(host.session.OnPress(host.At({4.5, 1.5, 0.0}, {.shift = true})));
    host.session.OnDrag(host.At({8.5, 5.5, 0.0}, {.shift = true}));
    host.session.Tick(0.0);
    CHECK(host.Selection().Ids().Size() == 4u + 16u);
    host.session.OnDrag(host.At({5.5, 2.5, 0.0}, {.shift = true}));
    // 누름을 잃어도 고른 것은 남는다.
    host.session.OnPressLost();
    CHECK(host.Selection().Ids().Size() == 5u && history.UndoCount() == before + 2 &&
          history.CheckIdle());
    REQUIRE(history.Undo());
    CHECK(SelectsVertices(host, inside));

    // 문턱보다 적게 움직이면 클릭이다.
    REQUIRE(host.session.OnPress(host.At(MiddlePlace)));
    EditorViewportPointer near = host.At(MiddlePlace);
    near.pixel.x += 3.0;
    host.session.OnDrag(near);
    host.session.OnRelease(near);
    CHECK(SelectsVertices(host, {Middle}));
}

// Shift+두 번 누르기가 앞서 누른 정점에서 이어지는 경계를 모두 고른다.
TEST(EditSelectedWeights_Loop) {
    PaintHost host;
    host.groupSplit = 5;
    REQUIRE(StartSelecting(host));
    host.Click(PlaceOf(5, 2));
    host.Click(PlaceOf(5, 3), {.shift = true});
    EditorViewportPointer again = host.At(PlaceOf(5, 3), {.shift = true});
    again.clickCount = 2;
    REQUIRE(host.session.OnPress(again));
    host.session.OnRelease(again);
    CHECK(host.Selection().Ids().Size() == GridSize + 1);
    for (uint32 y = 0; y <= GridSize; ++y) {
        CHECK(host.Selection().Contains(MeshElementKind::Vertex, VertexAt(5, y)));
    }

    // 경계가 아닌 모서리는 그 정점만이다.
    host.Click(PlaceOf(2, 2));
    host.Click(PlaceOf(3, 2), {.shift = true});
    again = host.At(PlaceOf(3, 2), {.shift = true});
    again.clickCount = 2;
    REQUIRE(host.session.OnPress(again));
    host.session.OnRelease(again);
    CHECK(SelectsVertices(host, {VertexAt(2, 2), VertexAt(3, 2)}));
}

// 방식에 따라 누름과 키가 가는 곳이 다르다.
TEST(EditSelectedWeights_EditingModes) {
    PaintHost host;
    REQUIRE(host.Start());
    CHECK(host.session.BlocksPicking());
    CHECK(host.Key(input::Key::LeftShift, true, {.shift = true}));
    REQUIRE(host.SetEnum("editingMode", EditSkinWeightsEditingMode::Mesh));
    // 누르고 있던 Shift를 놓은 것으로 친다.
    CHECK(host.session.BlocksPicking() && host.Settings().shownMode == EditSkinWeightsMode::Add);
    CHECK(!host.Key(input::Key::RightBracket, true) && !host.Key(input::Key::B, true));
    host.Click(MiddlePlace);
    CHECK(host.Selection().Kind() == MeshElementKind::Triangle && host.WeightOf(Arm) == 0.0f);
    const usize count = host.Selection().Ids().Size();

    REQUIRE(host.SetEnum("editingMode", EditSkinWeightsEditingMode::Bones));
    CHECK(!host.session.BlocksPicking() && !host.session.OnPress(host.At(MiddlePlace)));
    // 고른 것은 방식을 바꿔도 남는다.
    REQUIRE(host.SetEnum("editingMode", EditSkinWeightsEditingMode::Brush));
    CHECK(host.Selection().Ids().Size() == count);
    host.Click(MiddlePlace);
    CHECK(host.WeightOf(Arm) == 1.0f);
}

TEST(EditSelectedWeights_SelectionCommands) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    host.Click(PlaceOf(0, 0));
    actions.Run(EditSkinWeightsCommand::GrowSelection);
    CHECK(SelectsVertices(host, {VertexAt(0, 0), VertexAt(1, 0), VertexAt(0, 1)}));
    actions.Run(EditSkinWeightsCommand::FloodSelection);
    CHECK(host.Selection().Ids().Size() == host.mesh.VertexCount());
    actions.Run(EditSkinWeightsCommand::SelectBorder);
    CHECK(host.Selection().Ids().Size() == 4u * GridSize);
    REQUIRE(host.History().Undo());
    actions.Run(EditSkinWeightsCommand::ShrinkSelection);
    CHECK(host.Selection().Ids().Size() == (GridSize - 1) * (GridSize - 1));

    // 본이 둘인 정점은 가운데뿐이다.
    host.Click(MiddlePlace);
    actions.SetBoneWeight(Left, 0.5f);
    host.Click(EmptyPlace);
    FieldValue two(host.allocator);
    two.kind = ValueKind::Int32;
    two.signedInteger = 2;
    REQUIRE(host.SetField("influenceCount", two));
    actions.Run(EditSkinWeightsCommand::SelectByInfluenceCount);
    CHECK(SelectsVertices(host, {Middle}));

    // 창에서 고른 본이 없으면 아무 일도 없다.
    host.Click(PlaceOf(1, 1));
    actions.SelectAffected(MeshSelectionAction::Replace);
    CHECK(SelectsVertices(host, {VertexAt(1, 1)}));
    REQUIRE(host.selectedBones.TryPushBack(Left));
    actions.SelectAffected(MeshSelectionAction::Add);
    CHECK(SelectsVertices(host, {VertexAt(1, 1), Middle}));
    // 모두 골라져 있으면 빼고, 아니면 더한다.
    actions.SelectAffected(MeshSelectionAction::Remove);
    CHECK(SelectsVertices(host, {VertexAt(1, 1)}));
    actions.SelectAffected(MeshSelectionAction::Remove);
    CHECK(SelectsVertices(host, {VertexAt(1, 1), Middle}));
}

// 단추와 고른 것이 되돌리기 하나로 함께 돌아간다.
TEST(EditSelectedWeights_ConvertsTheKind) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    Marquee(host, {1.5, 1.5, 0.0}, {3.5, 3.5, 0.0});
    const usize before = host.History().UndoCount();
    host.Actions().SetElement(EditSkinWeightsElement::Faces, true);
    CHECK(host.Settings().element == EditSkinWeightsElement::Faces &&
          host.Selection().Kind() == MeshElementKind::Triangle &&
          host.Selection().Ids().Size() == 2u && host.History().UndoCount() == before + 1);
    REQUIRE(host.History().Undo());
    CHECK(host.Settings().element == EditSkinWeightsElement::Vertices &&
          host.Selection().Ids().Size() == 4u);
    // 그냥 누르면 푼다.
    host.Actions().SetElement(EditSkinWeightsElement::Edges, false);
    CHECK(host.Selection().IsEmpty() && host.Settings().element == EditSkinWeightsElement::Edges);
}

TEST(EditSelectedWeights_Commands) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    TransactionHistory& history = host.History();
    // 고른 것이 없으면 아무 일도 없다.
    const usize empty = history.UndoCount();
    actions.Run(EditSkinWeightsCommand::Replace);
    CHECK(history.UndoCount() == empty);

    host.Click(MiddlePlace);
    REQUIRE(host.Set("replaceValue", 0.25f));
    const usize before = history.UndoCount();
    actions.Run(EditSkinWeightsCommand::Replace);
    CHECK(IsClose(host.WeightOf(Left), 0.25) && IsClose(host.WeightOf(Root), 0.75) &&
          history.UndoCount() == before + 1 && host.session.CanAccept());
    // 같은 값을 또 넣으면 남는 것이 없다.
    actions.Run(EditSkinWeightsCommand::Replace);
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(host.Set("addValue", 0.5f));
    actions.Run(EditSkinWeightsCommand::Add);
    CHECK(IsClose(host.WeightOf(Left), 0.75));

    // 둘의 평균으로 모인다.
    host.Click(PlaceOf(6, 5), {.shift = true});
    actions.Run(EditSkinWeightsCommand::Average);
    CHECK(IsClose(host.WeightOf(Left), 0.375) && IsClose(host.WeightOf(Left, Middle + 1), 0.375));
    actions.Run(EditSkinWeightsCommand::Relax);
    CHECK(host.WeightOf(Left) < 0.375f && host.WeightOf(Left) > 0.0f);
    REQUIRE(history.Undo());

    // 합이 늘 1이라 바뀌는 것이 없다.
    const usize normalized = history.UndoCount();
    const uint32 told = host.notices;
    actions.Run(EditSkinWeightsCommand::Normalize);
    CHECK(history.UndoCount() == normalized && host.notices > told);

    REQUIRE(host.Set("pruneThreshold", 0.5f));
    actions.Run(EditSkinWeightsCommand::Prune);
    CHECK(host.WeightOf(Left) == 0.0f && host.WeightOf(Root) == 1.0f);
    REQUIRE(history.Undo());
    // 바로 바깥의 정점은 모두 루트다.
    actions.Run(EditSkinWeightsCommand::Hammer);
    CHECK(host.WeightOf(Left) == 0.0f);
    REQUIRE(history.Undo());
    CHECK(IsClose(host.WeightOf(Left), 0.375));
    FieldValue one(host.allocator);
    one.kind = ValueKind::Int32;
    one.signedInteger = 1;
    REQUIRE(host.SetField("clampCount", one));
    actions.Run(EditSkinWeightsCommand::Clamp);
    CHECK(host.WeightOf(Root) == 1.0f);

    // 지금 본이 없으면 알리기만 한다.
    host.bone = {};
    host.session.NoteCurrentBone();
    const usize last = history.UndoCount();
    actions.Run(EditSkinWeightsCommand::Replace);
    CHECK(history.UndoCount() == last && !actions.BeginSlide(EditSkinWeightsSlide::Add));
}

// 숫자를 끄는 동안 바로 바뀌고, 끌기 하나가 되돌리기 하나다.
TEST(EditSelectedWeights_Slides) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    TransactionHistory& history = host.History();
    CHECK(!actions.BeginSlide(EditSkinWeightsSlide::Add));
    host.Click(MiddlePlace);
    const usize before = history.UndoCount();
    REQUIRE(actions.BeginSlide(EditSkinWeightsSlide::Add));
    actions.Slide(0.8f);
    host.session.Tick(0.0);
    CHECK(IsClose(host.WeightOf(Left), 0.8));
    CHECK(history.Undo().Error() == ErrorCode::Busy);
    // 끄는 동안의 다른 명령은 하지 않는다.
    actions.Run(EditSkinWeightsCommand::Prune);
    actions.Run(EditSkinWeightsCommand::GrowSelection);
    CHECK(SelectsVertices(host, {Middle}));
    // 시작한 값에서 센다.
    actions.Slide(0.4f);
    actions.EndSlide();
    CHECK(IsClose(host.WeightOf(Left), 0.4) && history.UndoCount() == before + 1);
    REQUIRE(actions.BeginSlide(EditSkinWeightsSlide::Multiply));
    actions.Slide(0.5f);
    actions.EndSlide();
    CHECK(IsClose(host.WeightOf(Left), 0.2));
    // 제자리로 돌아온 끌기는 남지 않는다.
    REQUIRE(actions.BeginSlide(EditSkinWeightsSlide::Add));
    actions.Slide(0.5f);
    host.session.Tick(0.0);
    actions.Slide(0.0f);
    actions.EndSlide();
    CHECK(history.UndoCount() == before + 2);

    // 끌던 중에 수락하면 끈 값까지 든다.
    REQUIRE(actions.BeginSlide(EditSkinWeightsSlide::Add));
    actions.Slide(0.3f);
    REQUIRE(host.session.AcceptOrComplete());
    CHECK(history.CheckIdle() && IsClose(PaintHost::WeightIn(host.mesh, Left, Middle), 0.5));
}

// 평균을 끌면 정점 사이의 차이가 비율대로 남는다.
TEST(EditSelectedWeights_BoneTable) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    host.Click(MiddlePlace);
    actions.SetBoneWeight(Left, 0.2f);
    host.Click(PlaceOf(6, 5));
    actions.SetBoneWeight(Left, 0.6f);
    host.Click(MiddlePlace, {.shift = true});

    Array<EditSkinWeightsBoneAverage> averages(host.allocator);
    REQUIRE(actions.ReadBoneAverages(averages));
    REQUIRE(averages.Size() == 2u);
    CHECK(averages[0].bone == Root && IsClose(averages[0].weight, 0.6));
    CHECK(averages[1].bone == Left && IsClose(averages[1].weight, 0.4));
    String name(host.allocator);
    REQUIRE(actions.ReadBoneName(Left, name));
    CHECK(name.View() == "arm_l" && actions.ReadBoneName(7, name).Error() == ErrorCode::NotFound);

    REQUIRE(actions.BeginSlide(EditSkinWeightsSlide::Scale, Left));
    actions.Slide(0.7f);
    host.session.Tick(0.0);
    CHECK(IsClose(host.WeightOf(Left), 0.2 + 0.8 * 0.5) &&
          IsClose(host.WeightOf(Left, Middle + 1), 0.6 + 0.4 * 0.5));
    actions.Slide(0.2f);
    actions.EndSlide();
    CHECK(IsClose(host.WeightOf(Left), 0.1) && IsClose(host.WeightOf(Left, Middle + 1), 0.3));

    // 0으로 끈 본은 표에 남고, 빼면 사라진다.
    actions.SetBoneWeight(Left, 0.0f);
    REQUIRE(actions.ReadBoneAverages(averages));
    CHECK(averages.Size() == 2u && averages[1].weight == 0.0f);
    actions.PruneBone(Left);
    REQUIRE(actions.ReadBoneAverages(averages));
    CHECK(averages.Size() == 1u && averages[0].bone == Root);
    REQUIRE(host.History().Undo());
    REQUIRE(actions.ReadBoneAverages(averages));
    CHECK(averages.Size() == 2u);

    const uint64 revision = actions.Revision();
    actions.SelectBone(Right);
    CHECK(actions.CurrentBone() == Optional<uint32>(Right) && actions.Revision() > revision);
}

// 왼쪽을 고치고 오른쪽으로 옮긴다. 어느 쪽을 골라도 된다.
TEST(EditSelectedWeights_Mirrors) {
    PaintHost host;
    host.shift = {-5.0, 0.0, 0.0};
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    host.Click(PlaceOf(7, 5) + host.shift);
    actions.SetBoneWeight(Left, 0.75f);
    actions.Run(EditSkinWeightsCommand::Mirror);
    CHECK(IsClose(host.WeightOf(Right, VertexAt(3, 5)), 0.75) &&
          host.WeightOf(Left, VertexAt(3, 5)) == 0.0f &&
          IsClose(host.WeightOf(Left, VertexAt(7, 5)), 0.75));
    REQUIRE(host.History().Undo());
    CHECK(host.WeightOf(Right, VertexAt(3, 5)) == 0.0f);

    // 방향을 바꾸면 고른 것이 받는 쪽이고, 건너편은 루트다.
    REQUIRE(host.SetEnum("mirrorDirection", EditSkinWeightsMirrorDirection::NegativeToPositive));
    actions.Run(EditSkinWeightsCommand::Mirror);
    CHECK(host.WeightOf(Root, VertexAt(7, 5)) == 1.0f);
}

// 짝이 없는 정점은 그대로이고 알린다.
TEST(EditSelectedWeights_MirrorsWithoutAPartner) {
    PaintHost host;
    host.shift = {20.0, 0.0, 0.0};
    REQUIRE(StartSelecting(host));
    REQUIRE(host.selectedBones.TryPushBack(Root));
    host.Actions().SelectAffected(MeshSelectionAction::Replace);
    REQUIRE(host.SetEnum("mirrorDirection", EditSkinWeightsMirrorDirection::NegativeToPositive));
    const usize before = host.History().UndoCount();
    const uint32 told = host.notices;
    host.Actions().Run(EditSkinWeightsCommand::Mirror);
    CHECK(host.History().UndoCount() == before && host.notices > told);
}

TEST(EditSelectedWeights_Clipboard) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    EditSkinWeightsActions& actions = host.Actions();
    TransactionHistory& history = host.History();
    host.Click(MiddlePlace);
    actions.SetBoneWeight(Left, 0.25f);
    actions.Run(EditSkinWeightsCommand::Copy);
    CHECK(host.clipboard.View().StartsWith("ROCKS_VERTEX_WEIGHTS:"));
    host.Click(PlaceOf(2, 2));
    actions.Run(EditSkinWeightsCommand::Paste);
    CHECK(IsClose(host.WeightOf(Left, VertexAt(2, 2)), 0.25) &&
          IsClose(host.WeightOf(Root, VertexAt(2, 2)), 0.75));

    // 없는 본은 빼고 나머지를 1로 맞춘다. 같은 본이 또 나오면 뒤의 것이다.
    REQUIRE(host.clipboard.TryAssign(
        R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":"tail","Weight":0.5},{"BoneName":"arm_r","Weight":9},)"
        R"({"BoneName":"arm_r","Weight":0.1},{"BoneName":"root","Weight":0.3}])"));
    actions.Run(EditSkinWeightsCommand::Paste);
    CHECK(IsClose(host.WeightOf(Right, VertexAt(2, 2)), 0.25) &&
          host.WeightOf(Left, VertexAt(2, 2)) == 0.0f);

    constexpr StringView Broken[] = {"",
                                     "hello",
                                     "ROCKS_VERTEX_WEIGHTS:",
                                     "ROCKS_VERTEX_WEIGHTS:{}",
                                     R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":"root"}])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":"root","Weight":-1}])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":3,"Weight":1}])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[3])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":"tail","Weight":1}])",
                                     R"(ROCKS_VERTEX_WEIGHTS:[{"BoneName":"root","Weight":0}])"};
    const usize before = history.UndoCount();
    for (const StringView text : Broken) {
        REQUIRE(host.clipboard.TryAssign(text));
        const uint32 told = host.notices;
        actions.Run(EditSkinWeightsCommand::Paste);
        CHECK(history.UndoCount() == before && host.notices > told);
    }
}

// 획이 이어지는 동안의 명령은 아무 일도 하지 않는다.
TEST(EditSelectedWeights_CommandsDuringAPress) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    host.Click(MiddlePlace);
    REQUIRE(host.SetEnum("editingMode", EditSkinWeightsEditingMode::Brush));
    REQUIRE(host.session.OnPress(host.At(PlaceOf(2, 2))));
    host.Actions().Run(EditSkinWeightsCommand::Replace);
    host.Actions().Run(EditSkinWeightsCommand::GrowSelection);
    host.Actions().SetElement(EditSkinWeightsElement::Edges, false);
    CHECK(SelectsVertices(host, {Middle}) && host.WeightOf(Left) == 0.0f &&
          host.Settings().element == EditSkinWeightsElement::Vertices);
    host.session.OnRelease(host.At(PlaceOf(2, 2)));
    host.Actions().Run(EditSkinWeightsCommand::Replace);
    CHECK(host.WeightOf(Left) == 1.0f);

    // 도구가 끝나면 패널의 연결이 끊긴다.
    EditSkinWeightsToolSettings& settings = host.Settings();
    CHECK(settings.actions != nullptr);
    REQUIRE(host.session.CancelOrComplete());
    CHECK(!host.session.IsActive());
}

TEST(EditSelectedWeights_Draws) {
    PaintHost host;
    host.groupSplit = 5;
    REQUIRE(StartSelecting(host));
    REQUIRE(host.SetEnum("element", EditSkinWeightsElement::Faces));
    const auto draw = [&host](SceneViewElements& elements) noexcept {
        elements.Clear();
        CHECK(host.session.DrawElements(render::ViewDesc{}, elements));
    };
    using render::RenderDepthGroup;
    SceneViewElements elements(host.allocator);
    draw(elements);
    // 두 묶음 사이의 모서리다.
    CHECK(elements.Lines(RenderDepthGroup::World).Size() == GridSize &&
          elements.Triangles(RenderDepthGroup::World).IsEmpty());
    host.Click({2.2, 2.2, 0.0});
    draw(elements);
    CHECK(elements.Triangles(RenderDepthGroup::World).Size() == 1u);
    // 올린 면은 이미 고른 것이 아닐 때만 보인다.
    host.session.OnHover(host.At({2.2, 2.2, 0.0}));
    host.session.Tick(0.0);
    draw(elements);
    CHECK(elements.Triangles(RenderDepthGroup::World).Size() == 1u);
    host.session.OnHover(host.At({6.2, 6.2, 0.0}));
    host.session.Tick(0.0);
    draw(elements);
    CHECK(elements.Triangles(RenderDepthGroup::World).Size() == 2u);

    host.Actions().SetElement(EditSkinWeightsElement::Edges, false);
    draw(elements);
    CHECK(elements.Lines(RenderDepthGroup::World).Size() == GridSize + host.mesh.EdgeCount());
    host.Actions().SetElement(EditSkinWeightsElement::Vertices, false);
    host.Click(MiddlePlace);
    draw(elements);
    CHECK(elements.Points(RenderDepthGroup::World).Size() == host.mesh.VertexCount() &&
          elements.Points(RenderDepthGroup::Foreground).Size() == 1u);

    REQUIRE(host.session.OnPress(host.At({1.5, 1.5, 0.0})));
    host.session.OnDrag(host.At({8.5, 8.5, 0.0}));
    host.session.Tick(0.0);
    draw(elements);
    CHECK(elements.Lines(RenderDepthGroup::Foreground).Size() >= 4u);
    host.session.OnRelease(host.At({8.5, 8.5, 0.0}));
    draw(elements);
    CHECK(elements.Lines(RenderDepthGroup::Foreground).IsEmpty());

    REQUIRE(host.SetEnum("editingMode", EditSkinWeightsEditingMode::Bones));
    draw(elements);
    CHECK(elements.Points(RenderDepthGroup::World).IsEmpty() &&
          elements.Lines(RenderDepthGroup::World).Size() == GridSize);
}

// F는 고른 정점에 맞추고, 고른 것이 없으면 창이 정한다.
TEST(EditSelectedWeights_Focus) {
    PaintHost host;
    REQUIRE(StartSelecting(host));
    CHECK(!host.session.FocusBounds());
    Marquee(host, {1.5, 1.5, 0.0}, {3.5, 3.5, 0.0});
    const auto bounds = host.session.FocusBounds();
    REQUIRE(bounds.HasValue());
    CHECK(math::IsNearlyEqual(bounds->Center().x, 2.5, 1.0e-6) &&
          math::IsNearlyEqual(bounds->HalfExtents().y, 1.5, 1.0e-6));
}

} // namespace edit_selected_weights_tests_file
