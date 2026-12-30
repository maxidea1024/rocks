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
// 간다. 여럿이면 등록 순서로 부르고 첫 참에서 멈춘다. 콜백 안에서 뺀 것은 이 사건부터 불리지
// 않고, 붙인 것은 번호를 바로 받고 다음 사건부터 불린다(48.4절).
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

    // 콜백 안 빼기·붙이기다. 붙이기는 번호를 바로 돌려주고 순회가 끝난 뒤 넣는다.
    const uint64 firstId = first.Value();
    Result<uint64> nested = Result<uint64>::Success(0);
    int nestedCalls = 0;
    bool added = false;
    app.RemoveInputPreprocessor(second.Value());
    auto self = app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
        [&app, firstId, &nested, &nestedCalls, &added](const InputPreview&) noexcept {
            if (!added) {
                added = true;
                app.RemoveInputPreprocessor(firstId);
                nested = app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
                    [&nestedCalls](const InputPreview&) noexcept {
                        ++nestedCalls;
                        return false;
                    }));
            }

            return false;
        }));
    REQUIRE(self);
    const int before = firstCalls;
    REQUIRE(app.RoutePointer({PointerEventType::Move, {10, 10}, 0}));
    CHECK(firstCalls == before + 1);
    REQUIRE(nested);
    CHECK(nested.Value() != 0 && nestedCalls == 0);
    // 앞 사건에서 뺀 전처리기는 다시 불리지 않고, 미룬 등록은 다음 사건부터 불린다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {12, 10}, 0}));
    CHECK(firstCalls == before + 1 && nestedCalls == 1);
    app.RemoveInputPreprocessor(nested.Value());
    REQUIRE(app.RoutePointer({PointerEventType::Move, {14, 10}, 0}));
    CHECK(nestedCalls == 1);
    app.RemoveInputPreprocessor(self.Value());
}

namespace input_preprocessor_file {

// 부른 전처리기 표지를 차례로 적는 기록이다.
struct CallOrder {
    static constexpr usize Capacity = 16;
    uint32 tags[Capacity] = {};
    usize count = 0;

    void Reset() noexcept {
        count = 0;
    }

    bool Equals(const uint32* expected, usize size) const noexcept {
        if (size != count) {
            return false;
        }

        for (usize i = 0; i < size; ++i) {
            if (tags[i] != expected[i]) {
                return false;
            }
        }

        return true;
    }
};

// 불리면 tag를 order에 적고 소비하지 않는 전처리기다.
Application::InputPreprocessor MakeRecorder(CallOrder& order, uint32 tag) noexcept {
    return Application::InputPreprocessor::CreateLambda(
        [&order, tag](const InputPreview&) noexcept {
            if (order.count < CallOrder::Capacity) {
                order.tags[order.count] = tag;
            }

            ++order.count;
            return false;
        });
}

// 한 사건을 흘려 부른 순서를 order에 남긴다.
bool RouteOnce(Application& app, CallOrder& order) noexcept {
    order.Reset();
    return static_cast<bool>(app.RoutePointer({PointerEventType::Move, {10, 10}, 0}));
}

} // namespace input_preprocessor_file

// 전처리기 구간과 구간 안 위치(48.4절, UE InputPreProcessorsHelper): 앞 구간이 먼저 보고, 위치
// 번호는 빈 칸을 허용하며, 해제는 뒤 칸을 당긴다. 같은 함수를 두 번 붙이면 두 번 불린다(20.12절
// 의도한 차이). 범위 밖 구간·InputPreprocessorPriorityLimit 이상 위치는 InvalidArgument(20.12절
// 의도한 차이), 번호 0 해제는 아무 일도 하지 않는다.
TEST(UiFramework_InputPreprocessorStagesAndSlots) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(made);
    made.Value()->SetGeometry({{40, 40}, {}, {}});
    Application app(allocator);
    app.SetRoot(made.Value());
    input_preprocessor_file::CallOrder order;

    // 구간 순서: 붙인 순서와 상관없이 Overlay, Editor, Game이다.
    auto game = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 1));
    auto editor = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 2),
                                           {.stage = InputPreprocessorStage::Editor});
    auto overlay = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 3),
                                            {.stage = InputPreprocessorStage::Overlay});
    REQUIRE(game && editor && overlay);
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    constexpr uint32 StageOrder[] = {3, 2, 1};
    CHECK(order.Equals(StageOrder, 3));
    app.RemoveInputPreprocessor(game.Value());
    app.RemoveInputPreprocessor(editor.Value());
    app.RemoveInputPreprocessor(overlay.Value());

    // 빈 Engine 구간에 A를 2로, B를 5로, C를 2로 넣으면 C, A, B다.
    constexpr uint32 TagA = 10;
    constexpr uint32 TagB = 11;
    constexpr uint32 TagC = 12;
    constexpr uint32 TagE = 13;
    const InputPreprocessorKey atTwo{.stage = InputPreprocessorStage::Engine, .priority = 2};
    const InputPreprocessorKey atFive{.stage = InputPreprocessorStage::Engine, .priority = 5};
    auto a = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagA), atTwo);
    auto b = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagB), atFive);
    auto c = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagC), atTwo);
    REQUIRE(a && b && c);
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    constexpr uint32 SlotOrder[] = {TagC, TagA, TagB};
    CHECK(order.Equals(SlotOrder, 3));

    // 해제는 뒤를 당긴다: C·A를 빼면 B가 4번 칸이 되어 5로 넣은 E는 B 뒤에 붙는다(당기지
    // 않았다면 B 앞 5번 칸에 끼웠을 것이다).
    app.RemoveInputPreprocessor(c.Value());
    app.RemoveInputPreprocessor(a.Value());
    auto e = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagE), atFive);
    REQUIRE(e);
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    constexpr uint32 ShiftedOrder[] = {TagB, TagE};
    CHECK(order.Equals(ShiftedOrder, 2));
    app.RemoveInputPreprocessor(b.Value());
    app.RemoveInputPreprocessor(e.Value());

    // 같은 함수를 두 번 붙이면 두 번 불린다(UE는 같은 객체를 거절).
    constexpr uint32 TagTwice = 20;
    auto once = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagTwice));
    auto twice = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagTwice));
    REQUIRE(once && twice);
    CHECK(once.Value() != twice.Value());
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    CHECK(order.count == 2);
    app.RemoveInputPreprocessor(once.Value());
    app.RemoveInputPreprocessor(twice.Value());

    // 범위 밖 구간·넘치는 위치는 거절한다. 번호 0 해제는 아무 일도 하지 않는다.
    constexpr auto OutOfRangeStage =
        static_cast<InputPreprocessorStage>(InputPreprocessorStageCount);
    const InputPreprocessorKey badStage{.stage = OutOfRangeStage};
    const InputPreprocessorKey atLimit{.priority = InputPreprocessorPriorityLimit};
    const InputPreprocessorKey hugePriority{.priority = MaxSize - 1};
    const InputPreprocessorKey belowLimit{.priority = InputPreprocessorPriorityLimit - 1};
    CHECK(app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 1), badStage)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 1), atLimit)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 1), hugePriority)
              .Error() == ErrorCode::InvalidArgument);
    auto last =
        app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, 1), belowLimit);
    REQUIRE(last);
    app.RemoveInputPreprocessor(last.Value());
    auto kept = app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagA), atTwo);
    REQUIRE(kept);
    app.RemoveInputPreprocessor(0);
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    constexpr uint32 KeptOrder[] = {TagA};
    CHECK(order.Equals(KeptOrder, 1));
    app.RemoveInputPreprocessor(kept.Value());
}

// 처리 중 등록(48.4절, UE ProcessorsPendingAddition): 번호는 바로 오고 이 사건에는 불리지 않으며
// 다음 사건부터 제 위치에서 불린다. 같은 콜백에서 붙였다 뗀 것은 한 번도 불리지 않는다. 상한
// 이상 위치는 알림 중에도 바로 InvalidArgument다.
TEST(UiFramework_InputPreprocessorAddedWhilePreviewingWaits) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(made);
    made.Value()->SetGeometry({{40, 40}, {}, {}});
    Application app(allocator);
    app.SetRoot(made.Value());
    input_preprocessor_file::CallOrder order;

    constexpr uint32 TagHost = 1;
    constexpr uint32 TagFront = 2;
    constexpr uint32 TagGone = 3;
    Result<uint64> front = Result<uint64>::Success(0);
    Result<uint64> gone = Result<uint64>::Success(0);
    Result<uint64> rejected = Result<uint64>::Success(0);
    bool added = false;
    auto host = app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
        [&app, &order, &front, &gone, &rejected, &added](const InputPreview&) noexcept {
            if (order.count < input_preprocessor_file::CallOrder::Capacity) {
                order.tags[order.count] = TagHost;
            }

            ++order.count;
            if (!added) {
                added = true;
                // Game 구간 맨 앞(0번 칸)에 넣는다 — 다음 사건부터 host보다 먼저 불린다.
                front = app.AddInputPreprocessor(
                    input_preprocessor_file::MakeRecorder(order, TagFront), {.priority = 0});
                gone =
                    app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagGone));
                if (gone) {
                    app.RemoveInputPreprocessor(gone.Value());
                }

                // 상한 이상 위치는 알림 중에도 바로 거절한다(미뤘다가 할당에서 실패하지 않게).
                rejected =
                    app.AddInputPreprocessor(input_preprocessor_file::MakeRecorder(order, TagGone),
                                             {.priority = InputPreprocessorPriorityLimit});
            }

            return false;
        }));
    REQUIRE(host);
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    REQUIRE(front && gone);
    CHECK(front.Value() != 0 && gone.Value() != 0);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    constexpr uint32 FirstOrder[] = {TagHost};
    CHECK(order.Equals(FirstOrder, 1));
    REQUIRE(input_preprocessor_file::RouteOnce(app, order));
    constexpr uint32 NextOrder[] = {TagFront, TagHost};
    CHECK(order.Equals(NextOrder, 2));
    app.RemoveInputPreprocessor(front.Value());
    app.RemoveInputPreprocessor(host.Value());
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
