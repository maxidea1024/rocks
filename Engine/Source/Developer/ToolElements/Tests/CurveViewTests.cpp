#include "CurveViewTestBench.h"

#include <ToolElements/Curves/CurveGridLines.h>

// 곡선 화면 시험이다(Docs/Design/UiToolkit 53.12.4절): 격자, 선택, 끌기와 되돌리기 묶음, 스냅,
// 겹친 키, 키 넣기, 화면 이동·확대·맞춤, 명령 키, 밖에서 바뀐 곡선, 표본 수.

namespace rocks::ui {

namespace curve_view_tests_file {

using namespace curve_test_support;

TEST(ToolElements_CurveGridLinesFollowUeSteps) {
    SystemAllocator allocator;
    Array<CurveGridLine> lines(allocator);
    auto step = BuildCurveGridLines({0, 10}, 200, 40, lines);
    REQUIRE(step);
    CHECK(step.Value() == 2);
    REQUIRE(lines.Size() == 21);
    CHECK(lines[0].value == 0 && lines[0].major);
    CHECK(lines[1].value == 0.5 && !lines[1].major);
    CHECK(lines[4].value == 2 && lines[4].major);

    // 어림한 간격 0.02의 0은 정확히 0이다.
    step = BuildCurveGridLines({-0.05, 0.05}, 200, 40, lines);
    REQUIRE(step);
    CHECK(Near(step.Value(), 0.02, 1e-12));
    bool zero = false;
    for (const CurveGridLine& line : lines) {
        zero = zero || (line.value == 0 && line.major);
        CHECK(line.value >= -0.05 && line.value <= 0.05);
    }

    CHECK(zero);
    step = BuildCurveGridLines({0, 1}, 0, 40, lines);
    REQUIRE(step);
    CHECK(step.Value() == 0 && lines.IsEmpty());
    // 1을 더해도 번호가 바뀌지 않는 자리면 비운다.
    step = BuildCurveGridLines({1.0e17, 1.0e17 + 64}, 200, 40, lines);
    REQUIRE(step);
    CHECK(step.Value() == 0 && lines.IsEmpty());
}

TEST(ToolElements_CurveViewSelectsWithModifiers) {
    Bench bench;
    REQUIRE(bench.Make());
    const CurveKeyRef a0 = bench.KeyAt(bench.first, 0), a1 = bench.KeyAt(bench.first, 1);
    CHECK(bench.view->HitTest(bench.At(2, 0)) == CurveHit(bench.a, a0.key));
    CHECK(bench.view->HitTest(bench.At(3.5, 0.25)) == CurveHit(bench.a, CurveKeyHandle{}));
    CHECK(bench.view->HitTest(bench.At(5, -0.9)) == CurveHit());

    REQUIRE(bench.Click(bench.At(2, 0)));
    CHECK(bench.view->Selection().Size() == 1 && bench.view->Selection().Contains(a0));
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Click(bench.At(5, 0.5)));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(bench.view->Selection().Size() == 2);
    // 이미 고른 키를 그냥 누르면 선택이 그대로다.
    REQUIRE(bench.Click(bench.At(2, 0)));
    CHECK(bench.view->Selection().Size() == 2);
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Click(bench.At(2, 0)));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(bench.view->Selection().Size() == 1 && bench.view->Selection().Contains(a1));
    REQUIRE(bench.Key(input::Key::LeftAlt));
    REQUIRE(bench.Click(bench.At(5, 0.5)));
    REQUIRE(bench.Key(input::Key::LeftAlt, false));
    CHECK(bench.view->Selection().IsEmpty());

    // 상자 선택이다.
    REQUIRE(bench.Drag(bench.At(1, 0.2), bench.At(4, -0.8)));
    CHECK(bench.view->Selection().Size() == 2);
    CHECK(bench.view->Selection().Contains(bench.KeyAt(bench.second, 0)));
    REQUIRE(bench.Click(bench.At(5, -0.9)));
    CHECK(bench.view->Selection().IsEmpty());
    CHECK(bench.log.begun == 0);
    CHECK(bench.view->Select({bench.a, CurveKeyHandle{999}}, SelectMode::Add).Error() ==
          ErrorCode::NotFound);
}

TEST(ToolElements_CurveViewDragsKeysAsOneEdit) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Replace));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.second, 1), SelectMode::Add));

    // 끌기 시작 거리 전에는 아무것도 부르지 않는다.
    const Vec2 from = bench.At(5, 0.5);
    REQUIRE(bench.Send(PointerEventType::Down, from));
    REQUIRE(bench.Send(PointerEventType::Move, from + Vec2(3, 0)));
    CHECK(bench.log.begun == 0 && bench.first.interactive == 0);
    CHECK(!bench.view->IsDraggingKeys());

    REQUIRE(bench.Send(PointerEventType::Move, from + Vec2(20, 0)));
    REQUIRE(bench.Send(PointerEventType::Move, from + Vec2(40, -20)));
    CHECK(bench.view->IsDraggingKeys());
    CHECK(bench.log.begun == 1 && bench.log.open);
    REQUIRE(bench.Send(PointerEventType::Up, from + Vec2(40, -20)));
    CHECK(bench.log.begun == 1 && bench.log.kept == 1 && !bench.log.open);
    CHECK(bench.first.final == 1 && bench.second.final == 1);
    // 이동량은 처음 값에 한 번만 더한다.
    CHECK(Near(bench.curves[0].Keys()[1].time, 6) && Near(bench.curves[0].Keys()[1].value, 0.7));
    CHECK(Near(bench.curves[1].Keys()[1].time, 9) && Near(bench.curves[1].Keys()[1].value, -0.3));
    CHECK(bench.view->Selection().Size() == 2);
}

TEST(ToolElements_CurveViewCancelRestoresKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(9, 0.9)));
    // 순서가 바뀌어도 처음 값으로 돌아간다.
    CHECK(Near(bench.curves[0].Keys()[2].time, 9));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(bench.log.dropped == 1 && bench.log.kept == 0);
    CHECK(Near(bench.curves[0].Keys()[1].time, 5) && Near(bench.curves[0].Keys()[1].value, 0.5));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(1, 0)));
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(1, 0)));
    CHECK(Near(bench.curves[0].Keys()[1].time, 5) && bench.log.begun == 1);

    // 끌던 곡선을 떼면 그 끌기도 취소된다.
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(6, 0.9)));
    bench.view->RemoveCurve(bench.a);
    CHECK(bench.log.dropped == 2 && Near(bench.curves[0].Keys()[1].time, 5));
    CHECK(bench.view->Selection().IsEmpty() && bench.view->CurveCount() == 1);
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(6, 0.9)));
}

TEST(ToolElements_CurveViewSnapsAndLocksAnAxis) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.view->SetTimeSnap(0.5);
    bench.view->SetValueSnap(0.25);
    REQUIRE(bench.Drag(bench.At(5, 0.5), bench.At(5.65, 0.8)));
    CHECK(Near(bench.curves[0].Keys()[1].time, 5.5) && Near(bench.curves[0].Keys()[1].value, 0.75));

    // Shift면 많이 움직인 축으로만 옮기고, 묶인 축은 맞추지도 않는다.
    REQUIRE(bench.curves[0].TrySetKeyValue(1, 0.6f));
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5.5, 0.6)));
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(6.5, 0.8)));
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(6.5, 0.8)));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(Near(bench.curves[0].Keys()[1].time, 6.5) && Near(bench.curves[0].Keys()[1].value, 0.6));
}

TEST(ToolElements_CurveViewDropsOverlappedKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.view->SetTimeSnap(1);
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(8, 0.5)));
    // 끄는 동안에는 지우지 않는다.
    CHECK(bench.curves[0].KeyCount() == 3);
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(8, 0.5)));
    REQUIRE(bench.curves[0].KeyCount() == 2);
    CHECK(Near(bench.curves[0].Keys()[1].time, 8) && Near(bench.curves[0].Keys()[1].value, 0.5));
    CHECK(bench.log.begun == 1 && bench.log.kept == 1);

    // 값만 옮기면 겹침을 보지 않는다.
    REQUIRE(bench.Drag(bench.At(8, 0.5), bench.At(8, 0.8)));
    CHECK(bench.curves[0].KeyCount() == 2);
}

TEST(ToolElements_CurveViewRefusesReadOnlyCurves) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.first.SetReadOnly(true);
    REQUIRE(bench.Drag(bench.At(5, 0.5), bench.At(6, 0.9)));
    CHECK(bench.view->Selection().Size() == 1);
    CHECK(bench.log.begun == 0 && Near(bench.curves[0].Keys()[1].time, 5));
    REQUIRE(bench.Tap(input::Key::Delete));
    REQUIRE(bench.Click(bench.At(3.5, 0.25), input::MouseButton::Middle));
    CHECK(bench.curves[0].KeyCount() == 3 && bench.log.begun == 0);

    // 섞어 고르면 고칠 수 있는 곡선만 바뀐다.
    REQUIRE(bench.view->SelectAll());
    REQUIRE(bench.Tap(input::Key::Delete));
    CHECK(bench.curves[0].KeyCount() == 3 && bench.curves[1].KeyCount() == 0);
    CHECK(bench.log.kept == 1 && bench.view->Selection().Size() == 3);
}

TEST(ToolElements_CurveViewAddsKeysWithTheMiddleButton) {
    Bench bench;
    REQUIRE(bench.Make());
    // 누르기만 해도 마우스 자리에 넣는다. 보간은 앞 키를 따른다.
    REQUIRE(bench.Click(bench.At(3.5, 0.3), input::MouseButton::Middle));
    REQUIRE(bench.curves[0].KeyCount() == 4);
    CHECK(Near(bench.curves[0].Keys()[1].time, 3.5) && Near(bench.curves[0].Keys()[1].value, 0.3));
    CHECK(bench.curves[0].Keys()[1].interp == CurveInterp::Linear);
    CHECK(bench.log.begun == 1 && bench.log.kept == 1);
    CHECK(bench.view->Selection().Size() == 1);

    // 넣고 이어서 끌면 한 묶음이고, 취소하면 넣은 키도 사라진다.
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(6.5, 0.25), input::MouseButton::Middle));
    CHECK(bench.curves[0].KeyCount() == 5);
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(7, 0.6), input::MouseButton::Middle));
    CHECK(bench.view->IsDraggingKeys() && bench.log.begun == 2);
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(bench.curves[0].KeyCount() == 4 && bench.log.dropped == 1);
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(7, 0.6), input::MouseButton::Middle));

    // 평평한 곡선은 평평하게 남는다.
    REQUIRE(bench.Click(bench.At(5, -0.45), input::MouseButton::Middle));
    REQUIRE(bench.curves[1].KeyCount() == 3);
    CHECK(Near(bench.curves[1].Keys()[1].value, -0.5));

    // 빈 곳의 가운데 끌기는 고른 키를 옮긴다.
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 0), SelectMode::Replace));
    REQUIRE(bench.Drag(bench.At(1, 0.9), bench.At(1.5, 0.9), input::MouseButton::Middle));
    CHECK(Near(bench.curves[0].Keys()[0].time, 2.5) && bench.curves[0].KeyCount() == 4);
}

TEST(ToolElements_CurveViewAddsKeysKeepingTheShape) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 0), SelectMode::Replace));
    bench.first.guarded = false;
    const CurveKeyHandle gone[] = {bench.KeyAt(bench.first, 0).key, bench.KeyAt(bench.first, 1).key,
                                   bench.KeyAt(bench.first, 2).key};
    REQUIRE(bench.first.RemoveKeys(gone));
    REQUIRE(Bench::AddKey(bench.first, 1, -0.6, CurveInterp::Cubic));
    REQUIRE(Bench::AddKey(bench.first, 3, 0.2, CurveInterp::Cubic));
    REQUIRE(Bench::AddKey(bench.first, 7, 0.8, CurveInterp::Cubic));
    REQUIRE(Bench::AddKey(bench.first, 9, -0.2, CurveInterp::Cubic));
    bench.first.guarded = true;
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    double before[81];
    for (int32 i = 0; i <= 80; ++i) {
        before[i] = bench.first.Evaluate(1 + i * 0.1);
    }

    const double at = bench.first.Evaluate(4.5);
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Click(bench.At(4.5, at), input::MouseButton::Middle));
    REQUIRE(bench.curves[0].KeyCount() == 5);
    for (int32 i = 0; i <= 80; ++i) {
        CHECK(Near(bench.first.Evaluate(1 + i * 0.1), before[i], 1e-3));
    }

    // 취소하면 굳힌 이웃 접선도 자동으로 돌아온다.
    REQUIRE(bench.curves[0].Keys()[4].tangentMode == CurveTangentMode::Auto);
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(8, bench.first.Evaluate(8)),
                       input::MouseButton::Middle));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(bench.curves[0].KeyCount() == 6);
    REQUIRE(bench.Tap(input::Key::Escape));
    REQUIRE(bench.curves[0].KeyCount() == 5);
    CHECK(bench.curves[0].Keys()[4].tangentMode == CurveTangentMode::Auto);
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(8, 0), input::MouseButton::Middle));
}

TEST(ToolElements_CurveViewPansZoomsAndFits) {
    Bench bench;
    REQUIRE(bench.Make());
    int32 changed = 0;
    bench.view->SetOnViewChanged(
        Delegate<void()>::CreateLambda([&changed]() noexcept { ++changed; }));
    REQUIRE(bench.Drag({100, 100}, {140, 90}, input::MouseButton::Right));
    CHECK(Near(bench.view->Space().Time().min, -1) && Near(bench.view->Space().Value().min, -1.1));
    CHECK(changed == 1);

    REQUIRE(bench.view->SetView({0, 10}, {-1, 1}));
    REQUIRE(bench.Send(PointerEventType::Wheel, {100, 50}, input::MouseButton::Left, 1));
    CHECK(Near(bench.view->Space().Time().Size(), 9) && Near(bench.view->Space().TimeAt(100), 2.5));
    CHECK(Near(bench.view->Space().Value().Size(), 1.8));

    // Alt+오른쪽 끌기는 누른 자리를 고정하고 처음 범위에서 잰다.
    REQUIRE(bench.view->SetView({0, 10}, {-1, 1}));
    REQUIRE(bench.Key(input::Key::LeftAlt));
    REQUIRE(bench.Send(PointerEventType::Down, {200, 100}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Move, {250, 100}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Move, {300, 100}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Up, {300, 100}, input::MouseButton::Right));
    REQUIRE(bench.Key(input::Key::LeftAlt, false));
    CHECK(Near(bench.view->Space().Time().Size(), 7.5));
    CHECK(Near(bench.view->Space().Value().Size(), 1.5));
    CHECK(Near(bench.view->Space().TimeAt(200), 5));

    // 전체 맞춤은 높이 200에서 양쪽 25%씩 여백을 둔다.
    bench.view->FitAll();
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    CHECK(Near(bench.view->Space().Value().min, -0.75));
    CHECK(Near(bench.view->Space().Value().max, 0.75));
    // 키 하나에 맞추면 배율은 그대로다.
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Replace));
    REQUIRE(bench.Paint());
    REQUIRE(bench.Click(bench.At(5, 0.5)));
    REQUIRE(bench.Tap(input::Key::F));
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    CHECK(Near(bench.view->Space().Value().min, -0.25));
    CHECK(bench.view->SetView({1, 0}, {0, 1}).Error() == ErrorCode::InvalidArgument);
    // 보던 범위가 마침 키의 범위와 같아도 여백을 둔다. 맞추지 않는 축은 그대로다.
    REQUIRE(bench.view->SetView({2, 8}, {-0.5, 0.5}));
    bench.view->FitAll();
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    CHECK(Near(bench.view->Space().Value().min, -0.75));
    CHECK(Near(bench.view->Space().Value().max, 0.75));
    REQUIRE(bench.view->SetView({2, 8}, {-0.5, 0.5}));
    bench.view->ClearSelection();
    bench.view->FitTime();
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    CHECK(Near(bench.view->Space().Value().min, -0.5) &&
          Near(bench.view->Space().Value().max, 0.5));
}

TEST(ToolElements_CurveViewFitsAfterTheFirstLayout) {
    Bench bench;
    REQUIRE(bench.Make());
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<CurveView>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    REQUIRE(made && made.Value()->Initialize({.fontSize = 8}));
    CurveView& view = *made.Value();
    const auto curve = view.AddCurve(bench.first);
    REQUIRE(curve);
    // 크기를 받기 전에 부탁한 맞춤은 고른 키에 맞춘다는 것까지 기억한다.
    REQUIRE(view.Select({curve.Value(), bench.KeyAt(bench.first, 0).key}, SelectMode::Replace));
    view.FitSelection();
    REQUIRE(bench.view->Parent()->TryAddChild(made.Value()));
    REQUIRE(bench.Paint());
    const Interval<double> time = view.Space().Time();
    CHECK(Near((time.min + time.max) * 0.5, 2));
}

TEST(ToolElements_CurveViewKeepsNoEditWhenDraggedBack) {
    Bench bench;
    REQUIRE(bench.Make());
    const Vec2 key = bench.At(5, 0.5);
    REQUIRE(bench.Send(PointerEventType::Down, key));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(6, 0.9)));
    REQUIRE(bench.Send(PointerEventType::Move, key));
    REQUIRE(bench.Send(PointerEventType::Up, key));
    CHECK(bench.log.begun == 1 && bench.log.kept == 0 && bench.log.dropped == 1);
    CHECK(bench.curves[0].Keys()[1].time == 5.0f && bench.curves[0].Keys()[1].value == 0.5f);

    // 가운데 단추로 넣은 키는 제자리로 돌려놓아도 넣은 것이다.
    const Vec2 added = bench.At(3.5, 0.3);
    REQUIRE(bench.Send(PointerEventType::Down, added, input::MouseButton::Middle));
    REQUIRE(bench.Send(PointerEventType::Move, added + Vec2(40, 0), input::MouseButton::Middle));
    REQUIRE(bench.Send(PointerEventType::Move, added, input::MouseButton::Middle));
    REQUIRE(bench.Send(PointerEventType::Up, added, input::MouseButton::Middle));
    CHECK(bench.curves[0].KeyCount() == 4 && bench.log.kept == 1);
}

TEST(ToolElements_CurveViewIgnoresOtherPointersWhileDragging) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(6, 0.5)));
    PointerEvent other{PointerEventType::Move, bench.At(2, 0)};
    other.pointerId = 5;
    other.source = PointerSource::Touch;
    CHECK(bench.view->OnPointerEvent(other).handled);
    other.type = PointerEventType::Up;
    CHECK(bench.view->OnPointerEvent(other).handled);
    other.type = PointerEventType::Cancel;
    CHECK(bench.view->OnPointerEvent(other).handled);
    bench.view->OnPointerCaptureLost(PointerSource::Touch, 0, 5);
    CHECK(bench.view->IsDraggingKeys() && Near(bench.curves[0].Keys()[1].time, 6));
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(6, 0.5)));
    CHECK(Near(bench.curves[0].Keys()[1].time, 6) && bench.log.kept == 1);
}

TEST(ToolElements_CurveViewDragSurvivesRemovedKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    const CurveKeyRef gone = bench.KeyAt(bench.first, 0);
    REQUIRE(bench.view->Select(gone, SelectMode::Replace));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Add));
    REQUIRE(bench.Send(PointerEventType::Down, bench.At(5, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(5.5, 0.5)));
    REQUIRE(bench.first.RemoveKeys({&gone.key, 1}));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(6, 0.5)));
    REQUIRE(bench.Send(PointerEventType::Up, bench.At(6, 0.5)));
    REQUIRE(bench.curves[0].KeyCount() == 2);
    CHECK(Near(bench.curves[0].Keys()[0].time, 6) && bench.log.kept == 1);
}

TEST(ToolElements_CurveViewToolTipFollowsThePointer) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(3.5, 0.25)));
    auto tip = bench.view->MakeToolTip();
    REQUIRE(tip && tip.Value());
    const auto labelOf = [](Element& root) noexcept {
        Element* at = &root;
        while (at != nullptr && ElementCast<TextLabel>(at) == nullptr) {
            at = at->ChildCount() > 0 ? at->ChildAt(0) : nullptr;
        }

        return ElementCast<TextLabel>(at);
    };
    TextLabel* label = labelOf(*tip.Value());
    REQUIRE(label != nullptr);
    CHECK(label->GetText().Contains("3.5"));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(4.5, 0.41)));
    CHECK(label->GetText().Contains("4.5"));
}

TEST(ToolElements_CurveSpaceMapsValuesWithoutClamping) {
    CurveSpace space;
    REQUIRE(space.SetView({0, 10}, {0, 1}));
    space.SetSize({400, 200});
    space.MapValue({0, ViewRangeLimit * 1000});
    CHECK(space.Value().max == ViewRangeLimit * 1000);
    CHECK(space.ToPixel(0, ViewRangeLimit * 500).y == 100);
    space.MapValue({1, 1});
    space.MapValue({2, 1});
    CHECK(space.Value().min == 0);
}

TEST(ToolElements_CurveViewRunsCommandKeys) {
    Bench bench;
    REQUIRE(bench.Make());
    // 화면을 눌러 초점을 준다.
    REQUIRE(bench.Click(bench.At(5, -0.9)));
    bench.view->SetCurrentTime(4);
    REQUIRE(bench.Tap(input::Key::Enter));
    CHECK(bench.curves[0].KeyCount() == 4 && bench.curves[1].KeyCount() == 3);
    CHECK(Near(bench.curves[0].Keys()[1].value, 1.0 / 3.0, 1e-4));
    CHECK(bench.view->Selection().Size() == 2 && bench.log.kept == 1);
    // 이미 키가 있으면 묶음도 열지 않는다.
    REQUIRE(bench.Tap(input::Key::Enter));
    CHECK(bench.log.begun == 1 && bench.curves[0].KeyCount() == 4);

    bench.view->SetTimeSnap(0.25);
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Tap(input::Key::Right));
    CHECK(Near(bench.curves[0].Keys()[1].time, 4.25) && Near(bench.curves[1].Keys()[1].time, 4.25));
    CHECK(bench.log.kept == 2);
    REQUIRE(bench.Tap(input::Key::A));
    CHECK(bench.view->Selection().Size() == 7);
    REQUIRE(bench.Tap(input::Key::D));
    CHECK(bench.view->Selection().IsEmpty());
    REQUIRE(bench.Tap(input::Key::A));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    REQUIRE(bench.Tap(input::Key::Delete));
    CHECK(bench.curves[0].KeyCount() == 0 && bench.curves[1].KeyCount() == 0);
    CHECK(bench.view->Selection().IsEmpty() && bench.log.kept == 3 && bench.log.dropped == 0);
}

// 되돌리기는 화면을 거치지 않고 곡선을 바꾼다. 다음 프레임에 다시 읽고 같은 자리의 키를 고른다.
TEST(ToolElements_CurveViewFollowsOutsideChanges) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Replace));
    const uint64 samples = bench.view->SampleCount();
    bench.app.BeginFrame();
    REQUIRE(bench.Paint());
    CHECK(bench.view->SampleCount() == samples);

    REQUIRE(bench.curves[0].TrySetKeyValue(1, 0.9f));
    bench.app.BeginFrame();
    REQUIRE(bench.Paint());
    // 바뀐 곡선만 다시 만든다.
    CHECK(bench.view->SampleCount() == samples + 1);
    CHECK(bench.view->Selection().Size() == 1);
    CHECK(bench.view->Selection().Contains(bench.KeyAt(bench.first, 1)));
    CHECK(bench.view->HitTest(bench.At(5, 0.9)).IsKey());
}

// 화면 점 수는 키 수가 아니라 화면 너비에 비례한다. 가리킴은 표본을 다시 만들지 않는다.
TEST(ToolElements_CurveViewSamplesByScreenWidth) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.first.guarded = false;
    bench.first.SetReadOnly(false);
    TangentCurve dense(bench.allocator);
    for (int32 i = 0; i < 10000; ++i) {
        REQUIRE(dense.TryAddKey(static_cast<float>(i) * 0.001f, (i % 2) != 0 ? 0.5f : -0.5f));
    }

    bench.curves[0] = Move(dense);
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    const usize limit = static_cast<usize>(CurveViewport.x) * 4 + 8;
    CHECK(bench.view->SampledPointCount(bench.a) <= limit);
    const uint64 samples = bench.view->SampleCount();
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(5, -0.5)));
    REQUIRE(bench.Send(PointerEventType::Move, bench.At(5, -0.9)));
    CHECK(bench.view->SampleCount() == samples);
    REQUIRE(bench.Drag({100, 100}, {120, 100}, input::MouseButton::Right));
    // 움직임 하나에 곡선마다 한 번이다.
    CHECK(bench.view->SampleCount() == samples + 2);
    CHECK(bench.view->SampledPointCount(bench.a) <= limit);
}

} // namespace curve_view_tests_file

} // namespace rocks::ui
