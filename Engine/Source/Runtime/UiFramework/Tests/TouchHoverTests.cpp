#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Input/InputEvent.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>

// 닿은 손가락의 들어옴·나감이다(Docs/Design/UiToolkit 20.18절 — UE RoutePointerDownEvent·
// RoutePointerUpEvent). 누름은 처리기 → 들어옴, 뗌은 처리기 → 나감 순서이고, 요소는 사용자마다 첫
// 포인터가 들어올 때와 마지막 포인터가 나갈 때만 통지를 받는다.

namespace rocks::ui {

namespace touch_hover_tests_file {

constexpr float CellSize = 50.0f;
constexpr Vec2 OverFirst{25, 25};
constexpr Vec2 OverSecond{75, 25};
constexpr Vec2 OverNothing{150, 25};
constexpr uint32 Finger = 3;
constexpr uint32 OtherFinger = 4;

// 받은 일을 "이름 + 글자"로 기록한다: d = 누름, m = 이동, u = 뗌, c = 취소, + = 들어옴, - = 나감.
class Cell final : public Frame {
    ROCKS_UI_ELEMENT(Cell, Frame)

public:
    Cell(Allocator& allocator, char name, String& log) noexcept
        : Frame(allocator), name_(name), log_(log) {
        SetDesiredSize({CellSize, CellSize});
    }

    PointerReply OnPreviewPointerDown(const PointerEvent&) noexcept override {
        return {.handled = consumesPreview};
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        switch (event.type) {
        case PointerEventType::Down:
            Note('d');
            if (removeOnDown) {
                (void)removeOnDown->RemoveChild(*this);
            }

            break;
        case PointerEventType::Move:
            Note('m');
            break;
        case PointerEventType::Up:
            Note('u');
            break;
        case PointerEventType::Cancel:
            Note('c');
            break;
        default:
            break;
        }

        return {.handled = true, .capture = captures && event.type == PointerEventType::Down};
    }

    void OnMouseEnter(uint32 user) noexcept override {
        Frame::OnMouseEnter(user);
        Note('+');
    }

    void OnMouseLeave(uint32 user) noexcept override {
        Frame::OnMouseLeave(user);
        Note('-');
        // 통지 안에서 다른 포인터의 입력을 끊는다(재진입 시험).
        if (cutTouchOnLeave) {
            cutTouchOnLeave->CancelPointers(PointerSource::Touch);
        }
    }

    bool captures = false;
    bool consumesPreview = false;
    HorizontalStack* removeOnDown = nullptr;
    Application* cutTouchOnLeave = nullptr;

private:
    void Note(char what) noexcept {
        const char text[]{name_, what};
        (void)log_.TryAppend(StringView(text, 2));
    }

    char name_;
    String& log_;
};

// 왼쪽부터 A·B 두 칸이고 그 오른쪽은 비어 있다.
struct Bench {
    explicit Bench(Allocator& allocator) noexcept
        : allocator(allocator), log(allocator), app(allocator) {
    }

    bool Make() noexcept {
        auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        auto a = SharedPtr<Cell>::TryMake(allocator, allocator, 'A', log);
        auto b = SharedPtr<Cell>::TryMake(allocator, allocator, 'B', log);
        if (!stack || !a || !b || !stack.Value()->TryAddChild(a.Value()) ||
            !stack.Value()->TryAddChild(b.Value())) {
            return false;
        }

        row = stack.Value();
        first = a.Value();
        second = b.Value();
        app.SetRoot(row);
        return app.UpdatePaintCache(Geometry::Root({200, CellSize}, {}), 1).IsOk();
    }

    bool Touch(PointerEventType type, Vec2 at, uint32 finger = Finger) noexcept {
        return app.RoutePointer({type, at, finger, 0, PointerSource::Touch}).IsOk();
    }

    bool Mouse(PointerEventType type, Vec2 at) noexcept {
        return app.RoutePointer({type, at}).IsOk();
    }

    // 지금까지의 기록이 expected인지 보고 비운다.
    bool Took(StringView expected) noexcept {
        const bool same = log.View() == expected;
        log.Clear();
        return same;
    }

    Allocator& allocator;
    String log;
    Application app;
    SharedPtr<HorizontalStack> row;
    SharedPtr<Cell> first;
    SharedPtr<Cell> second;
};

} // namespace touch_hover_tests_file

TEST(UiFramework_TouchHoverFollowsTheHandlers) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    CHECK(bench.Took("AdA+"));
    CHECK(bench.app.IsHovered(*bench.first) && bench.app.IsHoveredByAnyUser(*bench.row));

    // 같은 요소 위 이동은 통지가 없고, 다른 요소로 가면 나감·들어옴이 이동보다 먼저다.
    REQUIRE(bench.Touch(PointerEventType::Move, OverFirst));
    CHECK(bench.Took("Am"));
    REQUIRE(bench.Touch(PointerEventType::Move, OverSecond));
    CHECK(bench.Took("A-B+Bm"));
    REQUIRE(bench.Touch(PointerEventType::Up, OverSecond));
    CHECK(bench.Took("BuB-"));
    CHECK(!bench.app.IsHoveredByAnyUser(*bench.row));

    // 빈 곳에서 뗀 손가락과 취소도 남기지 않는다.
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    REQUIRE(bench.Touch(PointerEventType::Move, OverNothing));
    CHECK(bench.Took("AdA+A-"));
    REQUIRE(bench.Touch(PointerEventType::Up, OverNothing));
    CHECK(bench.Took(""));
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    REQUIRE(bench.Touch(PointerEventType::Cancel, OverFirst));
    CHECK(bench.Took("AdA+AcA-"));
    CHECK(!bench.app.IsHoveredByAnyUser(*bench.row));
}

TEST(UiFramework_TouchHoverStaysInsideTheCaptor) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    bench.first->captures = true;
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    CHECK(bench.Took("AdA+"));
    // 이동은 captor가 받고, captor 밖 요소는 들어옴을 받지 않는다. 돌아오면 다시 들어온다.
    REQUIRE(bench.Touch(PointerEventType::Move, OverSecond));
    CHECK(bench.Took("A-Am"));
    REQUIRE(bench.Touch(PointerEventType::Move, OverFirst));
    CHECK(bench.Took("A+Am"));
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst));
    CHECK(bench.Took("AuA-"));
}

TEST(UiFramework_TouchHoverNotifiesOncePerUser) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    // 커서와 두 손가락이 한 요소에 겹쳐도 들어옴·나감은 한 번이다.
    REQUIRE(bench.Mouse(PointerEventType::Move, OverFirst));
    CHECK(bench.Took("A+Am"));
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst, OtherFinger));
    CHECK(bench.Took("AdAd"));
    REQUIRE(bench.Mouse(PointerEventType::Move, OverSecond));
    CHECK(bench.Took("B+Bm"));
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst));
    CHECK(bench.Took("Au"));
    CHECK(bench.app.IsHovered(*bench.first) && bench.app.IsHovered(*bench.second));
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst, OtherFinger));
    CHECK(bench.Took("AuA-"));

    // 커서가 창을 떠나도 닿아 있는 손가락의 hover는 남는다.
    InputAdapter adapter(bench.app);
    REQUIRE(bench.Touch(PointerEventType::Down, OverSecond));
    CHECK(bench.Took("Bd"));
    input::InputEvent leave;
    leave.type = input::InputEventType::MouseLeave;
    REQUIRE(adapter.Route(leave));
    CHECK(bench.Took("") && bench.app.IsHovered(*bench.second));
    // 사용자를 지우면 모두 지운다.
    bench.app.ClearHover(0);
    CHECK(bench.Took("B-") && !bench.app.IsHovered(*bench.second));
}

TEST(UiFramework_TouchHoverSkipsRemovedAndPreviewedPresses) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    // 누름 처리기가 맞은 요소를 떼면 아직 살아 있는 부모만 들어온다.
    bench.first->removeOnDown = bench.row.Get();
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    CHECK(bench.Took("Ad"));
    CHECK(bench.app.IsHovered(*bench.row));
    REQUIRE(bench.Touch(PointerEventType::Up, OverNothing));
    CHECK(!bench.app.IsHoveredByAnyUser(*bench.row));

    // 미리 보기가 소비한 누름은 들어옴을 보내지 않는다(UE와 같다).
    REQUIRE(bench.app.UpdatePaintCache(Geometry::Root({200, CellSize}, {}), 1));
    bench.log.Clear();
    bench.second->consumesPreview = true;
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    CHECK(bench.Took("") && !bench.app.IsHovered(*bench.second));
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst));
}

TEST(UiFramework_TouchHoverEndsWithoutTheRelease) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    // 전처리기가 뗌을 삼켜도 손가락이 떨어졌으니 나간다.
    bool swallow = false;
    auto watch = bench.app.AddInputPreprocessor(Application::InputPreprocessor::CreateLambda(
        [&swallow](const InputPreview& input) noexcept {
            return swallow && input.pointer != nullptr;
        }));
    REQUIRE(watch);
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    CHECK(bench.Took("AdA+"));
    swallow = true;
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst));
    CHECK(bench.Took("A-"));
    swallow = false;

    // 터치 입력이 끊기면 모든 손가락의 hover가 끝나고, 커서는 남는다.
    REQUIRE(bench.Mouse(PointerEventType::Move, OverSecond));
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    REQUIRE(bench.Touch(PointerEventType::Down, OverSecond, OtherFinger));
    bench.log.Clear();
    bench.app.CancelPointers(PointerSource::Touch);
    CHECK(bench.Took("A-"));
    CHECK(bench.app.IsHovered(*bench.second) && !bench.app.IsHovered(*bench.first));
    bench.app.RemoveInputPreprocessor(watch.Value());
}

TEST(UiFramework_TouchHoverKeepsUsersApartAndFinishesNotices) {
    using namespace touch_hover_tests_file;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Make());
    // 다른 사용자의 손가락은 따로 들어오고 나간다.
    REQUIRE(bench.Touch(PointerEventType::Down, OverFirst));
    REQUIRE(bench.app.RoutePointer(
        {PointerEventType::Down, OverFirst, Finger, 1, PointerSource::Touch}));
    CHECK(bench.Took("AdA+AdA+"));
    REQUIRE(
        bench.app.RoutePointer({PointerEventType::Up, OverFirst, Finger, 1, PointerSource::Touch}));
    CHECK(bench.Took("AuA-"));
    CHECK(bench.app.IsHovered(*bench.first, 0) && !bench.app.IsHovered(*bench.first, 1));
    REQUIRE(bench.Touch(PointerEventType::Up, OverFirst));
    bench.log.Clear();

    // 나감 통지가 다른 포인터의 hover를 지워도 짝이 남거나 겹치지 않는다.
    bench.first->cutTouchOnLeave = &bench.app;
    REQUIRE(bench.Mouse(PointerEventType::Move, OverFirst));
    REQUIRE(bench.Touch(PointerEventType::Down, OverSecond));
    CHECK(bench.Took("A+AmBdB+"));
    REQUIRE(bench.Mouse(PointerEventType::Move, OverSecond));
    CHECK(bench.app.IsHovered(*bench.second) && !bench.app.IsHovered(*bench.first));
    // B는 손가락이 먼저 들어왔고 커서가 이어받았으므로 통지가 더 없다.
    CHECK(bench.Took("A-Bm"));
}

TEST(UiFramework_TouchPanLeavesThePressedButton) {
    SystemAllocator allocator;
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(scroll && button);
    button.Value()->SetDesiredSize({120, 240});
    REQUIRE(scroll.Value()->TryAddChild(button.Value()));
    Application app(allocator);
    app.SetRoot(scroll.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({100, 60}, {}), 1));
    const auto touch = [&app](PointerEventType type, float y) noexcept {
        return app.RoutePointer({type, {12, y}, 3, 1, PointerSource::Touch});
    };
    REQUIRE(touch(PointerEventType::Down, 35));
    CHECK(button.Value()->IsHovered() && button.Value()->IsPressed());
    // 스크롤이 누름을 가져가면 손가락이 아직 버튼 위여도 버튼은 나간다.
    REQUIRE(touch(PointerEventType::Move, 20));
    CHECK(scroll.Value()->IsScrolling());
    CHECK(!button.Value()->IsHovered() && !button.Value()->IsPressed());
    REQUIRE(touch(PointerEventType::Up, 20));
    CHECK(!app.IsHoveredByAnyUser(*scroll.Value()));
}

} // namespace rocks::ui
