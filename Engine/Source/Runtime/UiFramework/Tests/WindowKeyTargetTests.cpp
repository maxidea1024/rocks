#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>

// 창 키 대상 시험이다(Docs/Design/UiToolkit 20.7절 — Application::SetWindowKeyTarget). 창 안의
// 내용이 요소 초점 없이도 Enter·Escape를 받는다(UE 대화상자는 SWindow 자신이라 창 초점에서 받는다).

namespace rocks::ui {

namespace {

// 받은 키를 차례로 적고, 정한 키 하나만 처리하는 내용이다. 초점은 받지 않는다(대화상자와 같다).
class RecordingContent final : public AnchorCanvas {
    ROCKS_UI_ELEMENT(RecordingContent, AnchorCanvas)

public:
    explicit RecordingContent(Allocator& allocator) noexcept
        : AnchorCanvas(allocator), received(allocator) {
    }

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override {
        (void)received.TryPushBack(key.input);
        return key.input.key == input::Key::Escape ? KeyReply::Handled()
                                                   : AnchorCanvas::OnKeyEvent(key);
    }

    Array<input::InputEvent> received;
};

struct TargetBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Frame> root;
    SharedPtr<RecordingContent> content;
    SharedPtr<Button> first;
    SharedPtr<Button> second;

    // 창 테두리(root) 안에 내용이 있고, 내용에 단추 둘이 있다.
    bool Build() noexcept {
        auto madeRoot = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto madeContent = SharedPtr<RecordingContent>::TryMake(allocator, allocator);
        auto madeFirst = SharedPtr<Button>::TryMake(allocator, allocator);
        auto madeSecond = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!madeRoot || !madeContent || !madeFirst || !madeSecond) {
            return false;
        }

        root = madeRoot.Value();
        content = madeContent.Value();
        first = madeFirst.Value();
        second = madeSecond.Value();
        if (!content->TryAddSlot(first, {.offset = {0, 0, 20, 10}, .alignment = {0, 0}}) ||
            !content->TryAddSlot(second, {.offset = {30, 0, 20, 10}, .alignment = {0, 0}}) ||
            !root->TryAddChild(content)) {
            return false;
        }

        app.SetRoot(root);
        return Layout();
    }

    bool Layout() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({100, 40}, {}), 1));
    }

    // 누름 하나를 보내고 처리됐는지를 돌려준다.
    bool Down(input::Key key, bool repeat = false) noexcept {
        auto event = input::InputEvent::KeyDown(key);
        event.repeat = repeat;
        const auto routed = app.RouteKey(0, event);
        return routed && routed.Value();
    }

    bool Up(input::Key key) noexcept {
        const auto routed = app.RouteKey(0, input::InputEvent::KeyUp(key));
        return routed && routed.Value();
    }
};

} // namespace

// 초점이 없으면 대상이 누름·반복·뗌을 받는다. 정하지 않은 창은 지금처럼 아무도 받지 않는다.
TEST(UiFramework_WindowKeyTargetReceivesKeysWithoutFocus) {
    TargetBench bench;
    REQUIRE(bench.Build());
    CHECK(!bench.Down(input::Key::Escape) && bench.content->received.IsEmpty());

    bench.app.SetWindowKeyTarget(bench.content);
    CHECK(bench.Down(input::Key::Escape));
    CHECK(bench.Down(input::Key::Escape, true));
    CHECK(bench.Up(input::Key::Escape));
    REQUIRE(bench.content->received.Size() == 3);
    CHECK(!bench.content->received[0].repeat && bench.content->received[1].repeat);
    CHECK(bench.content->received[2].type == input::InputEventType::KeyUp);
    // 처리하지 않은 키는 처리되지 않은 것으로 남고, 초점과 창 초점은 생기지 않는다.
    CHECK(!bench.Down(input::Key::A));
    CHECK(!bench.app.GetFocus(0) && !bench.app.HasWindowFocus(0));

    bench.app.SetWindowKeyTarget({});
    CHECK(!bench.Down(input::Key::Escape));
    CHECK(bench.content->received.Size() == 4);
}

// 요소 초점이 있으면 지금처럼 초점 경로다. 대상은 그 경로에 있을 때 한 번만 받는다.
TEST(UiFramework_WindowKeyTargetKeepsTheFocusPath) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.content);
    REQUIRE(bench.app.SetFocus(0, bench.first));
    CHECK(bench.Down(input::Key::Escape));
    CHECK(bench.content->received.Size() == 1);
    CHECK(bench.app.GetFocus(0) == bench.first);
}

// 초점 요소가 트리에서 빠진 바로 다음 키부터 대상이 받는다.
TEST(UiFramework_WindowKeyTargetReceivesTheFirstKeyAfterFocusIsLost) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.content);
    REQUIRE(bench.app.SetFocus(0, bench.first));
    REQUIRE(bench.content->RemoveChild(*bench.first));
    CHECK(bench.Down(input::Key::Escape));
    CHECK(bench.content->received.Size() == 1);
    CHECK(!bench.app.GetFocus(0));
}

// Tab은 첫 대상, Shift+Tab은 마지막 대상으로 간다. 방향키는 옮기지 않고 처리된 것이다.
TEST(UiFramework_WindowKeyTargetNavigatesLikeWindowFocus) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.content);
    CHECK(bench.Down(input::Key::Right) && bench.Down(input::Key::Down));
    CHECK(!bench.app.GetFocus(0));
    CHECK(bench.Down(input::Key::Tab));
    CHECK(bench.app.GetFocus(0) == bench.first);
    CHECK(bench.app.GetFocusCause(0) == FocusCause::Navigation);

    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    (void)bench.Down(input::Key::LeftShift);
    CHECK(bench.Down(input::Key::Tab));
    (void)bench.Up(input::Key::LeftShift);
    CHECK(bench.app.GetFocus(0) == bench.second);
}

// 초점을 받을 수 있는 대상이 방향키에 navigation으로 답해도 초점을 옮기지 않는다.
TEST(UiFramework_WindowKeyTargetThatTakesFocusDoesNotMoveOnArrows) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.first);
    CHECK(bench.Down(input::Key::Right));
    CHECK(!bench.app.GetFocus(0));
    CHECK(bench.Down(input::Key::Tab));
    CHECK(bench.app.GetFocus(0) == bench.first);
}

// 대상은 지금 루트 아래에 있고 보이고 활성일 때만 쓴다. 약한 참조라 사라져도 된다.
TEST(UiFramework_WindowKeyTargetIsUsedOnlyWhileActive) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.content);
    bench.content->SetEnabled(false);
    CHECK(!bench.Down(input::Key::Escape));
    bench.content->SetEnabled(true);
    bench.content->SetVisibility(Visibility::Collapsed);
    CHECK(!bench.Down(input::Key::Escape));
    bench.content->SetVisibility(Visibility::Visible);
    CHECK(bench.Down(input::Key::Escape));

    // 다른 루트로 바꾸면 쓰지 않고, 돌아오면 이어 쓴다.
    auto other = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(other);
    bench.app.SetRoot(other.Value());
    CHECK(!bench.Down(input::Key::Escape));
    bench.app.SetRoot(bench.root);
    CHECK(bench.Down(input::Key::Escape));
    CHECK(bench.content->received.Size() == 2);

    REQUIRE(bench.root->RemoveChild(*bench.content));
    bench.content = nullptr;
    CHECK(!bench.Down(input::Key::Escape));
}

// 메뉴·팝업의 scope 라우팅은 대상을 쓰지 않는다.
TEST(UiFramework_WindowKeyTargetIgnoresScopedRouting) {
    TargetBench bench;
    REQUIRE(bench.Build());
    bench.app.SetWindowKeyTarget(bench.content);
    const auto routed =
        bench.app.RouteKeyWithin(0, input::InputEvent::KeyDown(input::Key::Escape), bench.content);
    CHECK(routed && !routed.Value());
    CHECK(bench.content->received.IsEmpty());
}

// 순서는 요소 초점이 있을 때와 같다: 요소 명령, 요소의 키 처리, 전역 명령.
TEST(UiFramework_WindowKeyTargetKeepsTheCommandOrder) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid scopedId{1, 2};
    constexpr Guid closeId{3, 4};
    constexpr Guid saveId{5, 6};
    REQUIRE(set.Add(scopedId, Invariant("Scoped"), {}, {{input::Key::F4}, {}}));
    REQUIRE(set.Add(closeId, Invariant("Close"), {}, {{input::Key::Escape}, {}}));
    REQUIRE(set.Add(saveId, Invariant("Save"), {}, {{input::Key::F5}, {}}));
    auto scoped = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    auto global = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
    REQUIRE(scoped && global);
    int scopedRuns = 0;
    int closeRuns = 0;
    int saveRuns = 0;
    REQUIRE(scoped.Value()->Map(
        scopedId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++scopedRuns; })}));
    REQUIRE(global.Value()->Map(
        closeId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++closeRuns; })}));
    REQUIRE(global.Value()->Map(
        saveId, {.execute = Delegate<void()>::CreateLambda([&]() noexcept { ++saveRuns; })}));
    TargetBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetCommands({}, global.Value()));
    REQUIRE(bench.app.SetCommands(bench.content, scoped.Value()));
    bench.app.SetWindowKeyTarget(bench.content);
    // 요소 명령은 요소의 키 처리보다 먼저다.
    CHECK(bench.Down(input::Key::F4));
    CHECK(scopedRuns == 1 && bench.content->received.IsEmpty());
    // 요소가 처리한 Escape는 전역 명령에 가지 않는다.
    CHECK(bench.Down(input::Key::Escape));
    CHECK(closeRuns == 0 && bench.content->received.Size() == 1);
    // 요소가 쓰지 않은 키는 전역 명령으로 간다.
    CHECK(bench.Down(input::Key::F5));
    CHECK(saveRuns == 1 && bench.content->received.Size() == 2);
}

} // namespace rocks::ui
