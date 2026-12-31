#include "WindowTextInputSelfTest.h"

#include <stdio.h>

#if SANDBOX_WINDOW_TEST_FIXTURES

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Input/InputEvent.h>
#include <PlatformWindow/TextInputClient.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindowTestFixtures/InputMethodText.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr uint32 WindowSize = 64;
constexpr usize QueueCapacity = 256;

uint32 textFailures = 0;

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++textFailures;
        printf("  [FAIL] window text input: %s\n", what);
    }
}

// 글자를 끝에만 붙이는 문맥이다. 조합 중인 글자도 text에 있다.
class AppendingClient final : public platform::TextInputClient {
public:
    explicit AppendingClient(Allocator& allocator) noexcept : text(allocator) {
    }

    bool AllowsInputMethod() const noexcept override {
        return true;
    }

    void GetSelection(uint32& begin, uint32& length) const noexcept override {
        begin = static_cast<uint32>(text.Size());
        length = 0;
    }

    uint32 GetTextLength() const noexcept override {
        return static_cast<uint32>(text.Size());
    }

    Result<void> GetText(uint32 begin, uint32 length,
                         Array<char16_t>& out) const noexcept override {
        if (begin > text.Size() || length > text.Size() - begin) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return out.TryAppend(text.View().Slice(begin, length));
    }

    void SetSelection(uint32, uint32) noexcept override {
    }

    void SetText(uint32 begin, uint32, Span<const char16_t> value) noexcept override {
        (void)text.TryResize(begin);
        (void)text.TryAppend(value);
    }

    bool GetTextBounds(uint32, uint32, Box2<float>&) const noexcept override {
        return false;
    }

    bool GetScreenBounds(Box2<float>&) const noexcept override {
        return false;
    }

    Optional<uint32> GetCharacterIndexFromPoint(Vec2) const noexcept override {
        return {};
    }

    void BeginComposition() noexcept override {
    }

    void UpdateCompositionRange(uint32, uint32) noexcept override {
    }

    void EndComposition() noexcept override {
        ++commits;
        if (onCommit) {
            onCommit.Execute();
        }
    }

    bool Is(const char16_t* expected) const noexcept {
        usize length = 0;
        while (expected[length] != 0) {
            if (length >= text.Size() || text[length] != expected[length]) {
                return false;
            }

            ++length;
        }

        return length == text.Size();
    }

    Array<char16_t> text;
    uint32 commits = 0;
    // 글자를 확정한 뒤 부른다.
    Delegate<void()> onCommit;
};

// 창의 이벤트를 받아 입력기 마커를 차례대로 처리한다. 마커의 수를 돌려준다.
uint32 ProcessMarkers(platform::Window& window, input::InputQueue& queue) noexcept {
    queue.Clear();
    window.PumpEvents(queue);
    uint32 markers = 0;
    for (const input::InputEvent& event : queue.Events()) {
        if (event.type == input::InputEventType::TextInputMethod) {
            window.ProcessTextInput(event.textInputRecord);
            ++markers;
        }
    }

    return markers;
}

} // namespace

uint32 RunWindowTextInputChecks(Allocator& allocator) noexcept {
    using platform::testing::CommitInputMethodText;
    using platform::testing::ComposeInputMethodText;
    textFailures = 0;
    platform::WindowDesc desc;
    desc.title = "Rocks window text input self-test";
    desc.width = WindowSize;
    desc.height = WindowSize;
    desc.visible = false;
    auto created = platform::Window::Create(allocator, desc);
    if (!created) {
        printf("  [NOT RUN] window text input (window unavailable)\n");
        return 0;
    }

    platform::Window& window = *created.Value();
    input::InputQueue queue(allocator);
    AppendingClient first(allocator);
    AppendingClient second(allocator);
    Check(queue.TryInitialize(QueueCapacity).IsOk(), "the input queue");
    window.ActivateTextInput(first);
    if (auto sent = CommitInputMethodText(window, u"a"); !sent) {
        window.DeactivateTextInput(first);
        if (sent.Error() == ErrorCode::Unsupported) {
            printf(
                "  [NOT RUN] window text input (this platform cannot imitate an input method)\n");
            return textFailures;
        }

        Check(false, "the window takes input method text");
        return textFailures;
    }

    // 마커를 처리하는 동안: 확정의 처리기가 초점을 옮긴다. 창은 그 안에서 first를 끄고 second를
    // 켠다.
    first.onCommit = Delegate<void()>::CreateLambda([&]() noexcept {
        first.onCommit.Unbind();
        window.ActivateTextInput(second);
    });
    Check(ProcessMarkers(window, queue) == 1 && first.Is(u"a") && first.commits == 1,
          "a commit reaches the active context");
    Check(CommitInputMethodText(window, u"b").IsOk() && ProcessMarkers(window, queue) == 1 &&
              second.Is(u"b") && first.Is(u"a"),
          "text goes to the context that the commit handler activated");

    // 끄는 동안: 조합 중인 글자가 확정되고, 그 처리기가 다른 문맥을 켠다. 나중에 켠 문맥이 남는다.
    Check(ComposeInputMethodText(window, u"c").IsOk() && ProcessMarkers(window, queue) == 1 &&
              second.Is(u"bc") && second.commits == 1,
          "a composition shows in the active context");
    second.onCommit = Delegate<void()>::CreateLambda([&]() noexcept {
        second.onCommit.Unbind();
        window.CancelTextComposition(second);
        window.NotifyTextInputLayoutChanged(second);
        window.DeactivateTextInput(second);
        window.ActivateTextInput(first);
    });
    window.DeactivateTextInput(second);
    Check(second.Is(u"bc") && second.commits == 2, "turning a context off commits its composition");
    // 끄면서 처리한 기록의 마커가 남아 있어도 새 문맥에는 아무 일도 없다.
    (void)ProcessMarkers(window, queue);
    Check(first.Is(u"a"), "an old marker does not touch the new context");
    Check(CommitInputMethodText(window, u"d").IsOk() && ProcessMarkers(window, queue) == 1 &&
              first.Is(u"ad") && second.Is(u"bc"),
          "the context activated while another turns off keeps the input");
    window.DeactivateTextInput(first);
    Check(CommitInputMethodText(window, u"e").IsOk() && ProcessMarkers(window, queue) == 0 &&
              first.Is(u"ad"),
          "no context receives text after the last one is turned off");
    if (textFailures == 0) {
        printf("  [PASS] window text input: commit handlers can move the focus\n");
    }

    return textFailures;
}

} // namespace sandbox

#else

namespace sandbox {

rocks::uint32 RunWindowTextInputChecks(rocks::Allocator&) noexcept {
    printf("  [NOT RUN] window text input (built without the window test fixtures)\n");
    return 0;
}

} // namespace sandbox

#endif
