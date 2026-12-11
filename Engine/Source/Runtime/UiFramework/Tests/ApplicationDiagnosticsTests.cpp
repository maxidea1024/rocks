#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui::application_diagnostics_tests {

// 진단 강조 테두리 두께다(44.3절 — ApplicationDiagnostics.cpp와 같다).
constexpr float HighlightThickness = 2.0f;

// list에 크기 size·위치 position인 상자가 있는지다(강조 테두리 위 변 찾기).
bool HasEdge(const PaintList& list, Vec2 size, Vec2 position) noexcept {
    for (const PaintBox& box : list.Boxes()) {
        if (box.geometry.size.x == size.x && box.geometry.size.y == size.y &&
            box.geometry.render.tx == position.x && box.geometry.render.ty == position.y) {
            return true;
        }
    }

    return false;
}

// 전처리기(44.2절)가 누름·키를 소비하면 요소가 받지 않고 라우팅은 처리됨이다. 거짓이면 평소대로
// 간다. 여럿이면 등록 순서로 부르고 첫 참에서 멈춘다. 콜백 안에서 자신을 뺄 수 있고 붙이기는
// Busy다.
TEST(UiFramework_InputPreprocessorConsumesBeforeRouting) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Button> button = made.Value();
    button->SetGeometry({{40, 40}, {}, {}});
    Application app(allocator);
    app.SetRoot(button);

    int firstCalls = 0;
    int secondCalls = 0;
    bool consume = true;
    const input::InputEvent* seenKey = nullptr;
    auto first = app.AddInputPreprocessor(
        Application::InputPreprocessor::CreateLambda([&](const InputPreview& input) noexcept {
            ++firstCalls;
            seenKey = input.key;
            return consume;
        }));
    auto second = app.AddInputPreprocessor(
        Application::InputPreprocessor::CreateLambda([&](const InputPreview&) noexcept {
            ++secondCalls;
            return false;
        }));
    REQUIRE(first && second);
    CHECK(app.AddInputPreprocessor({}).Error() == ErrorCode::InvalidArgument);

    // 소비하면 단추가 눌리지 않고 두 번째 전처리기도 부르지 않는다.
    auto down = app.RoutePointer({PointerEventType::Down, {10, 10}, 1});
    REQUIRE(down);
    CHECK(down.Value() && !button->IsPressed());
    CHECK(firstCalls == 1 && secondCalls == 0);
    REQUIRE(app.RoutePointer({PointerEventType::Up, {10, 10}, 1}));
    input::InputEvent key;
    key.type = input::InputEventType::KeyDown;
    key.key = input::Key::A;
    auto routedKey = app.RouteKey(0, key);
    REQUIRE(routedKey);
    CHECK(routedKey.Value() && seenKey == &key);

    // 거짓이면 둘 다 보고 평소대로 간다.
    consume = false;
    REQUIRE(app.RoutePointer({PointerEventType::Down, {10, 10}, 2}));
    CHECK(button->IsPressed() && secondCalls == 1);
    REQUIRE(app.RoutePointer({PointerEventType::Up, {10, 10}, 2}));
    CHECK(!button->IsPressed());

    // 콜백 안 빼기·붙이기다.
    const uint64 firstId = first.Value();
    Result<uint64> nested = Result<uint64>::Success(0);
    app.RemoveInputPreprocessor(second.Value());
    auto self = app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
        [&app, firstId, &nested](const InputPreview&) noexcept {
            app.RemoveInputPreprocessor(firstId);
            nested = app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
                [](const InputPreview&) noexcept { return false; }));
            return false;
        }));
    REQUIRE(self);
    const int before = firstCalls;
    REQUIRE(app.RoutePointer({PointerEventType::Move, {10, 10}, 0}));
    CHECK(firstCalls == before + 1);
    CHECK(!nested && nested.Error() == ErrorCode::Busy);
    // 앞 사건에서 뺀 전처리기는 다시 불리지 않는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {12, 10}, 0}));
    CHECK(firstCalls == before + 1);
    app.RemoveInputPreprocessor(self.Value());
}

// 진단 강조(44.3절): 대상 geometry 안쪽 가장자리에 테두리를 그리고, 대상이 움직이면 따라가며,
// DismissPopups에도 남고, 대상을 트리에서 빼면 지워진다. 루트 밖 요소는 NotFound다.
TEST(UiFramework_DebugHighlightFollowsTheTarget) {
    SystemAllocator allocator;
    auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto target = SharedPtr<Button>::TryMake(allocator, allocator);
    auto outside = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(overlay && target && outside);
    REQUIRE(overlay.Value()->TryAddSlot(target.Value(), 0));
    Application app(allocator);
    app.SetRoot(overlay.Value());
    PaintList list(allocator);
    REQUIRE(app.BuildPaintList(Geometry::Root({100, 50}, {}), 1.0f, list));
    CHECK(!HasEdge(list, {100, HighlightThickness}, {0, 0}));

    CHECK(app.SetDebugHighlight(WeakPtr<Element>(outside.Value())).Error() == ErrorCode::NotFound);
    REQUIRE(app.SetDebugHighlight(WeakPtr<Element>(target.Value())));
    CHECK(app.DebugHighlightTarget().Get() == target.Value().Get());
    REQUIRE(app.BuildPaintList(Geometry::Root({100, 50}, {}), 1.0f, list));
    CHECK(HasEdge(list, {100, HighlightThickness}, {0, 0}));
    CHECK(HasEdge(list, {100, HighlightThickness}, {0, 50 - HighlightThickness}));

    // 대상 크기가 바뀌면 테두리가 따라간다.
    REQUIRE(app.BuildPaintList(Geometry::Root({120, 60}, {}), 1.0f, list));
    CHECK(HasEdge(list, {120, HighlightThickness}, {0, 0}));
    CHECK(!HasEdge(list, {100, HighlightThickness}, {0, 0}));

    // 팝업 모두 닫기에도 남는다.
    app.DismissPopups();
    REQUIRE(app.BuildPaintList(Geometry::Root({120, 60}, {}), 1.0f, list));
    CHECK(app.DebugHighlightTarget().Get() == target.Value().Get());
    CHECK(HasEdge(list, {120, HighlightThickness}, {0, 0}));

    // 대상을 빼면 지워진다.
    REQUIRE(overlay.Value()->RemoveChild(*target.Value()));
    REQUIRE(app.BuildPaintList(Geometry::Root({120, 60}, {}), 1.0f, list));
    CHECK(app.DebugHighlightTarget().Get() == nullptr);
    CHECK(!HasEdge(list, {120, HighlightThickness}, {0, 0}));

    // 빈 대상은 지우기다.
    REQUIRE(app.SetDebugHighlight({}));
    CHECK(app.DebugHighlightTarget().Get() == nullptr);
}

// 열린 팝업 조회(44.6절): 닫을 수 있는 층(메뉴·콤보)만 센다. 진단 강조·끌기 장식처럼 닫히지
// 않는 층은 세지 않고, 팝업 모두 닫기 뒤에는 거짓이다.
TEST(UiFramework_HasOpenPopupsCountsDismissibleLayersOnly) {
    SystemAllocator allocator;
    auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto anchor = SharedPtr<Button>::TryMake(allocator, allocator);
    auto menu = SharedPtr<Button>::TryMake(allocator, allocator);
    auto decoration = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(overlay && anchor && menu && decoration);
    REQUIRE(overlay.Value()->TryAddSlot(anchor.Value(), 0));
    Application app(allocator);
    CHECK(!app.HasOpenPopups());
    app.SetRoot(overlay.Value());
    CHECK(!app.HasOpenPopups());

    REQUIRE(app.SetDebugHighlight(WeakPtr<Element>(anchor.Value())));
    CHECK(!app.HasOpenPopups());

    int closes = 0;
    static int* closeCounter = nullptr;
    closeCounter = &closes;
    const auto close = [](Element&) noexcept { ++*closeCounter; };
    PopupRequest pinned{.layer = decoration.Value(), .anchor = anchor.Value(), .close = close};
    pinned.dismissible = false;
    pinned.countsAsMenu = false;
    REQUIRE(anchor.Value()->AttachPopupLayer(pinned));
    CHECK(!app.HasOpenPopups());

    REQUIRE(anchor.Value()->AttachPopupLayer(
        PopupRequest{.layer = menu.Value(), .anchor = anchor.Value(), .close = close}));
    CHECK(app.HasOpenPopups());
    app.DismissPopups();
    CHECK(closes == 1);
    CHECK(!app.HasOpenPopups());
    REQUIRE(app.SetDebugHighlight({}));
    closeCounter = nullptr;
}

} // namespace rocks::ui::application_diagnostics_tests
