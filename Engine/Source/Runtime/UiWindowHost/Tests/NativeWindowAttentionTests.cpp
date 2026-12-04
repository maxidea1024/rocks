#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWindowHost/Services/NativeWindowAttention.h>

// 창 주의 서비스 시험이다(Docs/Design/UiToolkit 39.1절): 작업 표시줄 요청은 OS 창으로 그대로 가고,
// 제목 막대가 없으면 NotFound, 있으면 반짝이며, Detach 뒤에는 NotReady다. OS 창 대신 요청을 적는
// 가짜 창을 쓴다.
namespace rocks::ui {

namespace {

// 요청을 적는 가짜 창이다.
class AttentionRecordingWindow final : public platform::Window {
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

    Result<void> DrawAttention(platform::WindowAttention request) noexcept override {
        last = request;
        ++requests;
        return Result<void>::Success();
    }

    platform::WindowAttention last = platform::WindowAttention::Stop;
    uint32 requests = 0;
};

} // namespace

TEST(UiWindowHost_NativeWindowAttentionRoutesAndDetaches) {
    SystemAllocator allocator;
    AttentionRecordingWindow window;
    NativeWindowAttention attention(window);
    REQUIRE(attention.DrawAttention(WindowAttentionRequest::UntilActivated));
    CHECK(window.requests == 1 && window.last == platform::WindowAttention::UntilActivated);
    REQUIRE(attention.DrawAttention(WindowAttentionRequest::Stop));
    CHECK(window.requests == 2 && window.last == platform::WindowAttention::Stop);
    // 직접 그린 제목 막대가 없으면 반짝일 것이 없다.
    CHECK(attention.FlashTitleBar().Error() == ErrorCode::NotFound);

    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto bar = SharedPtr<WindowTitleBar>::TryMake(allocator, allocator);
    REQUIRE(root && bar);
    REQUIRE(bar.Value()->Construct({}));
    REQUIRE(root.Value()->TryAddChild(bar.Value()));
    app.SetRoot(root.Value());
    attention.SetTitleBar(bar.Value());
    REQUIRE(attention.FlashTitleBar());
    CHECK(bar.Value()->IsFlashing());

    attention.Detach();
    CHECK(attention.FlashTitleBar().Error() == ErrorCode::NotReady);
    CHECK(attention.DrawAttention(WindowAttentionRequest::Stop).Error() == ErrorCode::NotReady);
    CHECK(window.requests == 2);
    app.SetRoot({});
}

} // namespace rocks::ui
