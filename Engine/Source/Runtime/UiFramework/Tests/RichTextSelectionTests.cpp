#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/LinkService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 읽기 전용 선택·복사 시험이다(Docs/Design/UiToolkit 27.8절 UW4r5): 끌기·Shift·두
// 번(단어)· 세 번(문단) 누름, Ctrl+A·C·Insert(가짜 클립보드), 객체 alt, Esc, 링크 위에서 시작한
// 끌기, 선택 꺼짐이면 초점을 빼앗지 않음, 마크업을 바꾸면 선택을 지움, 오른쪽 놓기 문맥 메뉴.
//
// 작업대: 글자 한 byte = 폭 5 px(크기 10), 줄 높이 12.5. 원문 "hello world " + 아이콘(U+FFFC,
// alt "[save]") + " end\nsecond line".

namespace rocks::ui {

namespace {

constexpr Vec2 SelectionTestViewport{300, 60};
constexpr StringView SelectionTestMarkup =
    "hello world <icon src=\"Common/Save\" alt=\"[save]\"/> end\nsecond line";
constexpr usize SelectionTestPlainBytes = 31;
// 가짜 클립보드(함수 포인터라 캡처가 없다 — 시험은 한 스레드다).
constexpr usize SelectionTestClipboardBytes = 128;
char SelectionTestClipboard[SelectionTestClipboardBytes] = {};
usize SelectionTestClipboardLength = 0;

Result<void> SelectionTestWriteClipboard(StringView text) noexcept {
    if (text.ByteCount() > SelectionTestClipboardBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize i = 0; i < text.ByteCount(); ++i) {
        SelectionTestClipboard[i] = text.Data()[i];
    }

    SelectionTestClipboardLength = text.ByteCount();
    return Result<void>::Success();
}

StringView SelectionTestClipboardText() noexcept {
    return {SelectionTestClipboard, SelectionTestClipboardLength};
}

// 받은 URL 수만 센다(선택 끌기가 링크를 열지 않는지 본다).
class SelectionTestLinks final : public LinkService {
public:
    Result<void> OpenLink(StringView) noexcept override {
        ++calls;
        return Result<void>::Success();
    }

    uint32 calls = 0;
};

struct SelectionTestBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<SelectionTestLinks> links;

    bool Build(StringView markup = SelectionTestMarkup, bool selectable = true) noexcept {
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto service = SharedPtr<SelectionTestLinks>::TryMake(allocator);
        if (!overlay || !service || !rich.Make() || !rich.Set(markup) ||
            !overlay.Value()->TryAddChild(rich.rich)) {
            return false;
        }

        root = overlay.Value();
        links = service.Value();
        rich.rich->SetSelectable(selectable);
        rich.rich->SetPlatform({.writeClipboardText = &SelectionTestWriteClipboard});
        app.SetRoot(root);
        SelectionTestClipboardLength = 0;
        return app.SetLinkService(links) && Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(Geometry::Root(SelectionTestViewport, {}), 1));
    }

    // 원문 byte 자리(첫 줄)의 창 좌표다.
    static Vec2 At(usize byte, float y = 5) noexcept {
        return {static_cast<float>(byte) * 5.0f, y};
    }

    bool Down(Vec2 point, uint8 clicks = 1) noexcept {
        PointerEvent event{PointerEventType::Down, point};
        event.clickCount = clicks;
        return static_cast<bool>(app.RoutePointer(event));
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && app.RoutePointer({PointerEventType::Move, to}) &&
               app.RoutePointer({PointerEventType::Up, to});
    }

    bool Command(input::Key key, bool shift = false) noexcept {
        KeyChord chord;
        chord.control = true;
        chord.shift = shift;
        return rich.rich->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled();
    }

    String Selected() noexcept {
        String text(allocator);
        (void)rich.rich->SelectedText(text);
        return text;
    }
};

} // namespace

// 끌기로 고르고 Ctrl+C로 복사한다. 누르면 선택 가능한 RichText가 초점을 얻는다.
TEST(UiFramework_RichTextSelectionDragAndCopy) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.rich.rich->GetPlainText().ByteCount() == SelectionTestPlainBytes);
    REQUIRE(bench.Drag(SelectionTestBench::At(0) + Vec2{1, 0}, SelectionTestBench::At(5)));
    CHECK(bench.app.GetFocus(0) == bench.rich.rich);
    usize begin = 0;
    usize end = 0;
    bench.rich.rich->GetSelection(begin, end);
    CHECK(begin == 0 && end == 5);
    CHECK(bench.Selected().View() == "hello");
    REQUIRE(bench.Command(input::Key::C));
    CHECK(SelectionTestClipboardText() == "hello");
    // Ctrl+Insert도 복사다.
    REQUIRE(bench.rich.rich->Select(6, 11));
    REQUIRE(bench.Command(input::Key::Insert));
    CHECK(SelectionTestClipboardText() == "world");
    // 거꾸로 끌어도 같은 구간이다.
    REQUIRE(bench.Drag(SelectionTestBench::At(11), SelectionTestBench::At(6)));
    CHECK(bench.Selected().View() == "world");
}

// Shift+누름은 기준점에서 넓히고, 두 번 누름은 단어, 세 번 누름은 문단(줄바꿈 제외)이다.
TEST(UiFramework_RichTextSelectionShiftWordAndParagraph) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Down(SelectionTestBench::At(2)));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(2)}));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.Down(SelectionTestBench::At(8)));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(8)}));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(bench.Selected().View() == "llo wo");

    REQUIRE(bench.Down(SelectionTestBench::At(7) + Vec2{1, 0}, 2));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(7)}));
    CHECK(bench.Selected().View() == "world");
    // 단어 단위로 끌어 넓힌다.
    REQUIRE(bench.Down(SelectionTestBench::At(7) + Vec2{1, 0}, 2));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, SelectionTestBench::At(1)}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(1)}));
    CHECK(bench.Selected().View() == "hello world");

    REQUIRE(bench.Down(SelectionTestBench::At(1), 3));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(1)}));
    CHECK(bench.Selected().View() == "hello world [save] end");
}

// Ctrl+A는 전체(객체 자리는 alt), Esc는 선택을 지우고 처리하며 선택이 없으면 넘긴다.
TEST(UiFramework_RichTextSelectionSelectAllAltAndEscape) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Command(input::Key::A));
    CHECK(bench.Selected().View() == "hello world [save] end\nsecond line");
    REQUIRE(bench.Command(input::Key::C));
    CHECK(SelectionTestClipboardText() == "hello world [save] end\nsecond line");
    REQUIRE(
        bench.rich.rich->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape)).IsHandled());
    CHECK(bench.Selected().IsEmpty());
    CHECK(!bench.rich.rich->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape)).IsHandled());
    // 선택이 없으면 복사는 NotFound다(클립보드를 바꾸지 않는다).
    CHECK(bench.rich.rich->CopySelection().Error() == ErrorCode::NotFound);
    // 범위 밖·거꾸로는 InvalidArgument, 클러스터 안쪽 끝은 경계로 맞춘다(아이콘 U+FFFC 3 byte).
    CHECK(bench.rich.rich->Select(5, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.rich.rich->Select(0, SelectionTestPlainBytes + 1).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(bench.rich.rich->Select(12, 14));
    usize begin = 0;
    usize end = 0;
    bench.rich.rich->GetSelection(begin, end);
    CHECK(begin == 12 && end == 12);
}

// 클립보드 쓰기가 없으면 복사는 NotReady다.
TEST(UiFramework_RichTextSelectionWithoutClipboard) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    bench.rich.rich->SetPlatform({});
    bench.rich.rich->SelectAll();
    CHECK(bench.rich.rich->CopySelection().Error() == ErrorCode::NotReady);
}

// 선택이 꺼져 있으면 글자를 눌러도 처리하지 않고 초점을 빼앗지 않는다. 끄면 선택을 지운다.
TEST(UiFramework_RichTextSelectionOffKeepsFocus) {
    SelectionTestBench bench;
    REQUIRE(bench.Build(SelectionTestMarkup, false));
    CHECK(!bench.rich.rich->SupportsKeyboardFocus());
    REQUIRE(bench.Down(SelectionTestBench::At(2)));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, SelectionTestBench::At(2)}));
    CHECK(!bench.app.GetFocus(0));
    CHECK(bench.rich.rich->Select(0, 2).Error() == ErrorCode::NotReady);
    bench.rich.rich->SetSelectable(true);
    REQUIRE(bench.rich.rich->Select(0, 5));
    bench.rich.rich->SetSelectable(false);
    CHECK(bench.Selected().IsEmpty());
}

// 링크 위에서 시작한 끌기는 문턱을 넘으면 선택이고 링크를 열지 않는다. 문턱 안 놓음은 링크다.
TEST(UiFramework_RichTextSelectionDragFromLink) {
    SelectionTestBench bench;
    REQUIRE(bench.Build("ab <a href=\"https://example.com/\">link</> tail"));
    REQUIRE(bench.Drag(SelectionTestBench::At(4), SelectionTestBench::At(10)));
    CHECK(bench.links->calls == 0);
    CHECK(bench.Selected().View() == "ink ta");
    REQUIRE(bench.Drag(SelectionTestBench::At(4), SelectionTestBench::At(4) + Vec2{2, 0}));
    CHECK(bench.links->calls == 1);
}

// 마크업을 바꾸면 선택을 지운다.
TEST(UiFramework_RichTextSelectionClearedByRebuild) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    bench.rich.rich->SelectAll();
    REQUIRE(bench.rich.Set("other"));
    CHECK(bench.Selected().IsEmpty());
}

// 오른쪽 놓기는 문맥 메뉴를 연다(선택 밖 누름은 선택을 지운다). 선택이 꺼져 있으면 메뉴가 없다.
TEST(UiFramework_RichTextSelectionContextMenu) {
    SelectionTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.rich.rich->Select(0, 5));
    PointerEvent right{PointerEventType::Down, SelectionTestBench::At(2)};
    right.button = input::MouseButton::Right;
    REQUIRE(bench.app.RoutePointer(right));
    right.type = PointerEventType::Up;
    REQUIRE(bench.app.RoutePointer(right));
    CHECK(bench.rich.rich->IsContextMenuOpen());
    CHECK(bench.Selected().View() == "hello");
    REQUIRE(bench.Update());
    // 메뉴가 열려 있어도 링크 초점 자식 가정(자식 끝)이 깨지지 않는다 — 누름은 그대로 RichText다.
    CHECK(bench.rich.rich->HitTest(SelectionTestBench::At(2)) != nullptr);
}

} // namespace rocks::ui
