#pragma once

#include "CodeTestSupport.h"

#include <ToolElements/Code/CodeView.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Tests/RichTextTestSupport.h>

// 코드 편집기 화면 시험이 함께 쓰는 화면이다(CodeViewTests·CodeViewCompositionTests).

namespace rocks::ui::code_tests {

// 글꼴 크기 8의 시험 글자는 폭 4, 줄 높이 10이다. 줄 번호 세 자리(12)와 양옆 여백(8 + 8), 글자
// 여백(4)이 앞에 있다.
inline constexpr float CodeTestFontSize = 8.0f;
inline constexpr float CodeTestCell = 4.0f;
inline constexpr float CodeTestLine = 10.0f;
inline constexpr float CodeTestGutter = 28.0f;
inline constexpr float CodeTestTextLeft = 32.0f;
inline constexpr Vec2 CodeTestViewport{232, 100};

struct CodeTestClipboard {
    char data[256] = {};
    usize size = 0;
};

inline CodeTestClipboard codeTestClipboard;

inline Result<void> ReadCodeTestClipboard(String& out) noexcept {
    return out.TryAssign(StringView(codeTestClipboard.data, codeTestClipboard.size));
}

inline Result<void> WriteCodeTestClipboard(StringView text) noexcept {
    if (text.ByteCount() > sizeof(codeTestClipboard.data)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize i = 0; i < text.ByteCount(); ++i) {
        codeTestClipboard.data[i] = text.Data()[i];
    }

    codeTestClipboard.size = text.ByteCount();
    return Result<void>::Success();
}

struct CodeViewBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<CodeView> view;
    int32 changes = 0;
    int32 commits = 0;
    int32 applies = 0;
    double now = 0;

    bool Make(StringView text, CodeView::Args args = {}) noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!madeShaper || !host) {
            return false;
        }

        shaper = madeShaper.Value();
        args.fontSize = args.fontSize > 0 ? args.fontSize : CodeTestFontSize;
        auto made =
            SharedPtr<CodeView>::TryMake(allocator, allocator, shaper,
                                         Platform{.readClipboardText = &ReadCodeTestClipboard,
                                                  .writeClipboardText = &WriteCodeTestClipboard});
        if (!made || !made.Value()->Initialize(args) || !made.Value()->SetText(text) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        view->SetOnTextChanged(Delegate<void()>::CreateLambda([this]() noexcept { ++changes; }));
        view->SetOnTextCommitted(Delegate<void(TextCommitReason)>::CreateLambda(
            [this](TextCommitReason) noexcept { ++commits; }));
        view->SetOnApply(Delegate<void()>::CreateLambda([this]() noexcept { ++applies; }));
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(CodeTestViewport, {}), 1));
    }

    // seconds가 지난 다음 프레임이다.
    bool Frame(double seconds) noexcept {
        now += seconds;
        app.BeginFrame({.current = now, .delta = seconds});
        return Paint();
    }

    bool Focus() noexcept {
        return app.SetFocus(0, view) && Paint() && view->IsFocused();
    }

    bool Send(PointerEvent event) noexcept {
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Press(Vec2 at, uint8 clicks = 1) noexcept {
        PointerEvent event{PointerEventType::Down, at};
        event.clickCount = clicks;
        return Send(event);
    }

    bool MoveTo(Vec2 at) noexcept {
        return Send({PointerEventType::Move, at});
    }

    bool Release(Vec2 at) noexcept {
        return Send({PointerEventType::Up, at});
    }

    bool Click(Vec2 at, uint8 clicks = 1) noexcept {
        return Press(at, clicks) && Release(at);
    }

    bool Wheel(float amount) noexcept {
        PointerEvent event{PointerEventType::Wheel, {100, 50}};
        event.wheel = amount;
        return Send(event);
    }

    // 편집기나 그 부모가 키를 받았으면 참이다.
    bool Key(input::Key key, bool down = true) noexcept {
        const Result<bool> routed =
            app.RouteKey(0, down ? input::InputEvent::KeyDown(key) : input::InputEvent::KeyUp(key));
        return routed && routed.Value();
    }

    // modifiers를 누른 채 key를 눌렀다 뗀다.
    bool Tap(input::Key key, Span<const input::Key> modifiers = {}) noexcept {
        for (const input::Key modifier : modifiers) {
            (void)Key(modifier);
        }

        const bool handled = Key(key);
        (void)Key(key, false);
        for (const input::Key modifier : modifiers) {
            (void)Key(modifier, false);
        }

        return Paint() && handled;
    }

    bool Control(input::Key key) noexcept {
        const input::Key held[] = {input::Key::LeftControl};
        return Tap(key, held);
    }

    bool Shift(input::Key key) noexcept {
        const input::Key held[] = {input::Key::LeftShift};
        return Tap(key, held);
    }

    bool TypeText(StringView text) noexcept {
        auto points = text.TryCodePoints();
        if (!points) {
            return false;
        }

        for (const char32_t point : points.Value()) {
            (void)app.RouteKey(0, input::InputEvent::Text(point));
        }

        return Paint();
    }

    void SetCaret(usize line, usize column) noexcept {
        view->Select(CodeSelection::At({line, column}));
        CHECK(Paint());
    }

    CodePosition Caret() const noexcept {
        return view->Selection().caret;
    }

    bool CaretIs(usize line, usize column) const noexcept {
        return view->Selection() == CodeSelection::At({line, column});
    }

    bool SelectionIs(CodePosition anchor, CodePosition caret) const noexcept {
        return view->Selection() == CodeSelection{anchor, caret};
    }

    bool Is(StringView expected) const noexcept {
        return TextIs(view->Document(), expected);
    }

    // 화면의 row번째 줄, column번째 칸의 왼쪽 끝에서 조금 오른쪽이다.
    static Vec2 At(usize row, usize column) noexcept {
        return {CodeTestTextLeft + static_cast<float>(column) * CodeTestCell + 1,
                static_cast<float>(row) * CodeTestLine + 5};
    }
};

// lines줄짜리 문서다. 줄은 "row 0"처럼 번호를 단다.
inline bool MakeRows(usize lines, String& out) noexcept {
    for (usize i = 0; i < lines; ++i) {
        char digits[24] = {};
        usize count = 0;
        for (usize value = i; count == 0 || value > 0; value /= 10) {
            digits[count++] = static_cast<char>('0' + value % 10);
        }

        if ((i > 0 && !out.TryAppend("\n")) || !out.TryAppend("row ")) {
            return false;
        }

        while (count > 0) {
            if (!out.TryAppend(StringView(&digits[--count], 1))) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::ui::code_tests
