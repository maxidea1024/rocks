#include <Core/Delegate.h>
#include <TestSupport/Test.h>
#include <UiWindowHost/Services/WindowTextInput.h>

// 창의 텍스트 입력 서비스 시험이다(Docs/Design/UiToolkit 19.2절): 문맥을 끄거나 바꾸며 확정한
// 글자의 처리기가 초점을 또 옮겨도 마지막에 켠 문맥이 창의 IME를 쥔다. OS 창 대신 끌 때 만들던
// 글자를 확정하는 가짜 창을 쓴다.
namespace rocks::ui::window_text_input_tests_file {
namespace {

// 플랫폼 창처럼 끌 때 만들던 글자를 확정하는 가짜 창이다.
class CommittingWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return 0;
    }

    uint32 Height() const noexcept override {
        return 0;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    void ActivateTextInput(platform::TextInputClient& client) noexcept override {
        active = &client;
        composing = false;
        ++activations;
    }

    void DeactivateTextInput(platform::TextInputClient& client) noexcept override {
        if (active != &client) {
            return;
        }

        const uint32 activation = activations;
        if (composing) {
            composing = false;
            client.EndComposition();
        }

        if (activations == activation) {
            active = nullptr;
        }
    }

    // 확정만 한다. 어느 문맥이 받는지 본다.
    void ProcessTextInput(uint32) noexcept override {
        if (active != nullptr) {
            active->EndComposition();
        }
    }

    platform::TextInputClient* active = nullptr;
    bool composing = false;
    uint32 activations = 0;
};

// 확정을 받은 횟수를 세고 처리기를 부르는 편집 칸이다.
class CountingContext final : public TextInputContext {
public:
    bool IsReadOnly() const noexcept override {
        return false;
    }

    bool AllowsInputMethod() const noexcept override {
        return true;
    }

    bool IsComposing() const noexcept override {
        return false;
    }

    uint32 GetTextLength() const noexcept override {
        return 0;
    }

    void GetSelection(uint32& begin, uint32& length) const noexcept override {
        begin = 0;
        length = 0;
    }

    void SetSelection(uint32, uint32) noexcept override {
    }

    Result<void> GetText(uint32, uint32, Array<char16_t>&) const noexcept override {
        return Result<void>::Success();
    }

    void SetText(uint32, uint32, Span<const char16_t>) noexcept override {
    }

    Optional<uint32> GetCharacterIndexFromPoint(Vec2) const noexcept override {
        return {};
    }

    bool GetTextBounds(uint32, uint32, Box2<float>&) const noexcept override {
        return false;
    }

    bool GetScreenBounds(Box2<float>&) const noexcept override {
        return false;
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

    Delegate<void()> onCommit;
    uint32 commits = 0;
};

} // namespace

// 초점을 잃은 칸의 확정 처리기가 다른 칸을 켠다.
TEST(UiWindowHost_TextInputKeepsAContextActivatedWhileDeactivating) {
    CommittingWindow window;
    WindowTextInput service(window);
    CountingContext first;
    CountingContext second;
    service.Activate(first);
    window.composing = true;
    first.onCommit = Delegate<void()>::CreateLambda(
        [&service, &second]() noexcept { service.Activate(second); });
    service.Deactivate(first);
    CHECK(first.commits == 1 && window.active != nullptr);
    service.Process(1);
    CHECK(second.commits == 1 && first.commits == 1);
    service.Deactivate(second);
    CHECK(window.active == nullptr);
}

// 칸을 바꾸는 도중에 처리기가 셋째 칸을 켜거나, 켜려던 칸을 끈다.
TEST(UiWindowHost_TextInputFollowsTheLastFocusWhileSwitching) {
    CommittingWindow window;
    WindowTextInput service(window);
    CountingContext first;
    CountingContext second;
    CountingContext third;
    service.Activate(first);
    window.composing = true;
    first.onCommit = Delegate<void()>::CreateLambda([&service, &second, &third]() noexcept {
        service.Deactivate(second);
        service.Activate(third);
    });
    service.Activate(second);
    service.Process(1);
    CHECK(first.commits == 1 && second.commits == 0 && third.commits == 1);

    // 켜려던 칸이 초점을 잃었으면 아무 칸도 켜지 않는다.
    window.composing = true;
    third.onCommit = Delegate<void()>::CreateLambda(
        [&service, &second]() noexcept { service.Deactivate(second); });
    service.Activate(second);
    CHECK(third.commits == 2 && window.active == nullptr);
    service.Process(2);
    CHECK(second.commits == 0 && third.commits == 2);
}

} // namespace rocks::ui::window_text_input_tests_file
