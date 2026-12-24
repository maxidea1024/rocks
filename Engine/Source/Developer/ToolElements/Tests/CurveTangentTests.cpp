#include "../Private/Curves/CurveTangentHandles.h"
#include "CurveViewTestBench.h"

// 접선 손잡이 시험이다(Docs/Design/UiToolkit 53.12.5절 규칙 1–2): 손잡이 자리와 그 역(UE 식으로
// 손으로 구한 값), 보이기 규칙, 고르기, 끌기와 되돌리기 묶음, 취소.

namespace rocks::ui {

namespace curve_tangent_tests_file {

using namespace curve_test_support;

bool NearVec(Vec2 value, Vec2 expected, float tolerance = 1e-3f) noexcept {
    return math::Abs(value.x - expected.x) <= tolerance &&
           math::Abs(value.y - expected.y) <= tolerance;
}

// 시간 1 = 40 px, 값 1 = 100 px다.
CurveSpace MakeSpace() noexcept {
    CurveSpace space;
    CHECK(space.SetView({0, 10}, {-1, 1}));
    space.SetSize(CurveViewport);
    return space;
}

CurveKeyShape WeightedShape(float tangent, float weight) noexcept {
    CurveKeyShape shape;
    shape.tangentMode = CurveTangentMode::User;
    shape.tangentWeight = CurveTangentWeight::Both;
    shape.arriveTangent = shape.leaveTangent = tangent;
    shape.arriveWeight = shape.leaveWeight = weight;
    return shape;
}

// 첫 곡선의 세 키를 접선 0의 곡선 보간으로 바꾼다.
bool MakeCubic(Bench& bench, CurveTangentMode mode) noexcept {
    if (!bench.Make()) {
        return false;
    }

    bench.first.guarded = false;
    for (usize i = 0; i < 3; ++i) {
        CurveKeyEdit edit{.handle = bench.KeyAt(bench.first, i).key,
                          .interp = CurveInterp::Cubic,
                          .tangentMode = mode};
        if (mode != CurveTangentMode::Auto) {
            edit.arriveTangent = 0.0f;
            edit.leaveTangent = 0.0f;
        }

        if (!bench.first.EditKeys({&edit, 1}, EditChange::Final)) {
            return false;
        }
    }

    bench.first.interactive = bench.first.final = 0;
    bench.first.guarded = true;
    bench.view->Refresh();
    return bench.Paint();
}

TEST(ToolElements_CurveHandleOffsetsFollowUe) {
    const CurveSpace space = MakeSpace();
    CurveKeyShape shape;
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Leave), {60, 0}));
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Arrive), {-60, 0}));
    // 화면 기울기 −0.3 × 2.5 = −0.75, 길이 60이다.
    shape.arriveTangent = shape.leaveTangent = 0.3f;
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Leave), {48, -36}));
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Arrive), {-48, 36}));

    // 가중 접선은 시간·값 평면의 길이다: (2, 1.5)의 길이가 2.5다.
    shape = WeightedShape(0.75f, 2.5f);
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Leave), {80, -150}));
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Arrive), {-80, 150}));
    // 한쪽만 가중이면 다른 쪽은 길이가 고정이다.
    shape = WeightedShape(0, 2.5f);
    shape.tangentWeight = CurveTangentWeight::Leave;
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Leave), {100, 0}));
    CHECK(NearVec(CurveHandleOffset(space, shape, CurveKeyPart::Arrive), {-60, 0}));
}

TEST(ToolElements_CurveHandleSolvesTangents) {
    const CurveSpace space = MakeSpace();
    const CurveKeyShape flat;
    const auto solve = [&space](const CurveKeyShape& shape, CurveKeyPart part, Vec2 moved,
                                bool keepLength = false, bool keepDirection = false) noexcept {
        Vec2 last = CurveHandleOffset(space, shape, part);
        CurveKeyEdit edit;
        SolveCurveHandle(space, shape, part, moved, keepLength, keepDirection, last, edit);
        return edit;
    };
    const auto near = [](const Optional<float>& value, double expected) noexcept {
        return value && Near(static_cast<double>(*value), expected, 1e-4);
    };

    CurveKeyEdit edit = solve(flat, CurveKeyPart::Leave, {0, -30});
    CHECK(near(edit.leaveTangent, 0.2));
    CHECK(!edit.arriveTangent && !edit.leaveWeight && !edit.arriveWeight);
    edit = solve(flat, CurveKeyPart::Arrive, {0, -30});
    CHECK(near(edit.arriveTangent, -0.2) && !edit.leaveTangent);
    // 반대쪽으로 넘어가지 않고 1 px에서 멈춘다.
    edit = solve(flat, CurveKeyPart::Leave, {-100, -30});
    CHECK(near(edit.leaveTangent, 12));
    edit = solve(flat, CurveKeyPart::Arrive, {100, -30});
    CHECK(near(edit.arriveTangent, -12));
    // 가중치가 없으면 지키기 키는 뜻이 없다.
    edit = solve(flat, CurveKeyPart::Leave, {0, -30}, true, false);
    CHECK(near(edit.leaveTangent, 0.2));

    const CurveKeyShape weighted = WeightedShape(0, 2);
    edit = solve(weighted, CurveKeyPart::Leave, {0, -60});
    CHECK(near(edit.leaveTangent, 0.3) && near(edit.leaveWeight, 2.0880613));
    // 기울기를 지킨다: 앞 방향으로 옮긴 만큼만이고 1 px보다 짧아지지 않는다.
    edit = solve(weighted, CurveKeyPart::Leave, {40, -60}, false, true);
    CHECK(near(edit.leaveTangent, 0) && near(edit.leaveWeight, 3));
    edit = solve(weighted, CurveKeyPart::Leave, {-200, 0}, false, true);
    CHECK(near(edit.leaveTangent, 0) && near(edit.leaveWeight, 0.025));
    // 길이를 지킨다: (80, −60) 방향의 80 px다. 반대쪽이면 곧게 선다.
    edit = solve(weighted, CurveKeyPart::Leave, {0, -60}, true, false);
    CHECK(near(edit.leaveTangent, 0.3) && near(edit.leaveWeight, 1.6704490));
    edit = solve(weighted, CurveKeyPart::Leave, {-160, -60}, true, false);
    CHECK(near(edit.leaveTangent, 32));
}

TEST(ToolElements_CurveViewShowsHandlesByRule) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::User));
    const CurveKeyRef first = bench.KeyAt(bench.first, 0), middle = bench.KeyAt(bench.first, 1);
    const Vec2 leave = bench.At(5, 0.5) + Vec2(60, 0), arrive = bench.At(5, 0.5) - Vec2(60, 0);
    CHECK(!bench.view->HitTest(leave).IsKey());

    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.Paint());
    CHECK(bench.view->HitTest(leave) == CurveHit(bench.a, middle.key, CurveKeyPart::Leave));
    CHECK(bench.view->HitTest(arrive) == CurveHit(bench.a, middle.key, CurveKeyPart::Arrive));

    bench.view->SetTangentVisibility(CurveTangentVisibility::None);
    CHECK(!bench.view->HitTest(leave).IsKey());
    bench.view->SetTangentVisibility(CurveTangentVisibility::All);
    REQUIRE(bench.Paint());
    // 첫 키에는 앞 구간이 없다. 직선 곡선에는 손잡이가 없다.
    CHECK(bench.view->HitTest(bench.At(2, 0) + Vec2(60, 0)) ==
          CurveHit(bench.a, first.key, CurveKeyPart::Leave));
    CHECK(!bench.view->HitTest(bench.At(2, 0) - Vec2(60, 0)).IsKey());
    CHECK(!bench.view->HitTest(bench.At(2, -0.5) + Vec2(60, 0)).IsKey());

    // 사용자 규칙은 자동 접선을 감춘다.
    bench.view->SetTangentVisibility(CurveTangentVisibility::User);
    CHECK(bench.view->HitTest(leave).IsKey());
    CurveKeyEdit edit{.handle = middle.key, .tangentMode = CurveTangentMode::Auto};
    bench.first.guarded = false;
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    CHECK(!bench.view->HitTest(leave).IsKey());

    // 앞 구간이 직선이면 도착 손잡이가 없다.
    edit = {.handle = first.key, .interp = CurveInterp::Linear};
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    edit = {.handle = middle.key, .tangentMode = CurveTangentMode::Break, .leaveTangent = 0.0f};
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    CHECK(bench.view->HitTest(leave).part == CurveKeyPart::Leave);
    CHECK(!bench.view->HitTest(arrive).IsKey());
}

TEST(ToolElements_CurveViewDragsHandlesAsOneEdit) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::User));
    const CurveKeyRef first = bench.KeyAt(bench.first, 0), middle = bench.KeyAt(bench.first, 1);
    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.view->Select(first, SelectMode::Add));
    const Vec2 leave = bench.At(5, 0.5) + Vec2(60, 0);

    REQUIRE(bench.Send(PointerEventType::Down, leave));
    // 고른 다른 키의 같은 쪽 손잡이도 고른다.
    CHECK(bench.view->Selection().Size() == 2 && bench.view->Selection().KeyCount() == 2);
    CHECK(bench.view->Selection().Contains({bench.a, first.key, CurveKeyPart::Leave}));
    CHECK(!bench.view->Selection().Contains(middle));
    REQUIRE(bench.Send(PointerEventType::Move, leave + Vec2(0, -2)));
    CHECK(bench.log.begun == 0);
    REQUIRE(bench.Send(PointerEventType::Move, leave + Vec2(0, -50)));
    CHECK(bench.view->IsDraggingKeys() && bench.log.open);
    REQUIRE(bench.Send(PointerEventType::Up, leave + Vec2(0, -30)));
    CHECK(bench.log.begun == 1 && bench.log.kept == 1 && bench.first.final == 1);
    CHECK(bench.second.interactive == 0 && bench.second.final == 0);
    const Span<const TangentCurveKey> keys = bench.curves[0].Keys();
    CHECK(Near(static_cast<double>(keys[1].leaveTangent), 0.2));
    CHECK(Near(static_cast<double>(keys[0].leaveTangent), 0.2));
    // 꺾기가 아니면 두 접선이 같다. 고르지 않은 키는 그대로다.
    CHECK(keys[1].arriveTangent == keys[1].leaveTangent && keys[2].leaveTangent == 0);
    CHECK(Near(static_cast<double>(keys[1].time), 5) && Near(keys[1].value, 0.5));

    // 꺾은 접선은 끈 쪽만 바뀐다.
    CurveKeyEdit edit{.handle = middle.key,
                      .tangentMode = CurveTangentMode::Break,
                      .arriveTangent = 0.0f,
                      .leaveTangent = 0.0f};
    bench.first.guarded = false;
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.view->Refresh();
    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.Paint());
    const Vec2 arrive = bench.At(5, 0.5) - Vec2(60, 0);
    REQUIRE(bench.Drag(arrive, arrive + Vec2(0, 30)));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].arriveTangent), 0.2));
    CHECK(bench.curves[0].Keys()[1].leaveTangent == 0);
}

TEST(ToolElements_CurveViewMiddleButtonDragsSelectedHandles) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::User));
    const CurveKeyRef middle = bench.KeyAt(bench.first, 1);
    REQUIRE(bench.view->Select({bench.a, middle.key, CurveKeyPart::Leave}, SelectMode::Replace));
    REQUIRE(bench.Paint());
    // 빈 곳에서 끌어도 키가 아니라 고른 손잡이가 움직인다.
    REQUIRE(bench.Drag({20, 10}, {20, 40}, input::MouseButton::Middle));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].time), 5));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].value), 0.5));
    CHECK(bench.curves[0].Keys()[1].leaveTangent < 0);
    CHECK(bench.log.kept == 1);
}

TEST(ToolElements_CurveViewWeightedHandleKeepsItsDirection) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::User));
    const CurveKeyRef middle = bench.KeyAt(bench.first, 1);
    CurveKeyEdit edit{
        .handle = middle.key, .tangentWeight = CurveTangentWeight::Both, .leaveWeight = 2.0f};
    bench.first.guarded = false;
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.view->Refresh();
    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.Paint());
    const Vec2 leave = bench.At(5, 0.5) + Vec2(80, 0);
    REQUIRE(bench.Send(PointerEventType::Down, leave));
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Send(PointerEventType::Move, leave + Vec2(40, -60)));
    REQUIRE(bench.Send(PointerEventType::Up, leave + Vec2(40, -60)));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].leaveTangent), 0, 1e-4));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].leaveTangentWeight), 3, 1e-4));
}

TEST(ToolElements_CurveViewCancelRestoresTangents) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::Auto));
    const CurveKeyRef middle = bench.KeyAt(bench.first, 1);
    const TangentCurveKey before = bench.curves[0].Keys()[1];
    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.Paint());
    CurveKeyShape shape;
    shape.arriveTangent = before.arriveTangent;
    const Vec2 arrive =
        bench.At(5, 0.5) + CurveHandleOffset(bench.view->Space(), shape, CurveKeyPart::Arrive);
    REQUIRE(bench.Send(PointerEventType::Down, arrive));
    REQUIRE(bench.Send(PointerEventType::Move, arrive + Vec2(0, 40)));
    // 자동 접선 키는 손으로 끌면 사용자 접선이 된다.
    CHECK(bench.curves[0].Keys()[1].tangentMode == CurveTangentMode::User);
    CHECK(bench.curves[0].Keys()[1].arriveTangent != before.arriveTangent);
    REQUIRE(bench.Tap(input::Key::Escape));
    const TangentCurveKey after = bench.curves[0].Keys()[1];
    CHECK(after.tangentMode == CurveTangentMode::Auto);
    CHECK(after.arriveTangent == before.arriveTangent && after.leaveTangent == before.leaveTangent);
    CHECK(bench.log.dropped == 1 && bench.log.kept == 0);
    REQUIRE(bench.Send(PointerEventType::Up, arrive + Vec2(0, 40)));
    CHECK(bench.log.begun == 1);
}

TEST(ToolElements_CurveViewBoxSelectsKeysOrHandles) {
    Bench bench;
    REQUIRE(MakeCubic(bench, CurveTangentMode::User));
    const CurveKeyRef middle = bench.KeyAt(bench.first, 1);
    REQUIRE(bench.view->Select(middle, SelectMode::Replace));
    REQUIRE(bench.Paint());
    const Vec2 key = bench.At(5, 0.5);
    // 키가 들었으면 키만 고른다.
    REQUIRE(bench.Drag(key + Vec2(-20, -20), key + Vec2(80, 20)));
    CHECK(bench.view->Selection().Size() == 1 && bench.view->Selection().Contains(middle));
    REQUIRE(bench.Drag(key + Vec2(45, -20), key + Vec2(80, 20)));
    CHECK(bench.view->Selection().Size() == 1);
    CHECK(bench.view->Selection().Contains({bench.a, middle.key, CurveKeyPart::Leave}));

    // 손잡이만 골라도 그 키의 명령이 된다(UE).
    REQUIRE(bench.view->DeleteSelected());
    CHECK(bench.curves[0].Keys().Size() == 2 && bench.view->Selection().IsEmpty());
}

} // namespace curve_tangent_tests_file

} // namespace rocks::ui
