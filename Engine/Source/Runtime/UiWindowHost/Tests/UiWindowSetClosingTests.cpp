#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// 창 닫기의 차례다(Docs/Design/UiToolkit 33.12절): listener가 닫는 창의 내용과 브러시를 놓을 수
// 있으므로 그 차례의 프레임을 렌더러에 낸 뒤에 묻는다. OS 창 대신 매번 다시 그리는 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_closing_tests_file {

namespace {

constexpr uint32 ClosingWidth = 160;
constexpr uint32 ClosingHeight = 120;

class FakeClosingWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return ClosingWidth;
    }

    uint32 Height() const noexcept override {
        return ClosingHeight;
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

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }

    bool closeRequested = false;
};

// 정한 창을 닫는다. 닫을 때까지 렌더러가 그린 횟수를 적는다.
class ClosingListener final : public UiWindowSetListener {
public:
    explicit ClosingListener(const NullUiRenderer& renderer) noexcept : renderer_(renderer) {
    }

    bool ShouldCloseWindow(UiWindow& window) noexcept override {
        return closes && &window == target;
    }

    Result<void> OnWindowClosing(UiWindow& window, bool closeRequested) noexcept override {
        ++asked;
        askedTarget = &window == target;
        askedByOs = closeRequested;
        drawCalls = renderer_.Statistics().drawCalls;
        targetsDrawn = renderer_.Statistics().targetsDrawn;
        return refuses ? Result<void>::Failure(ErrorCode::Busy) : Result<void>::Success();
    }

    void OnWindowRemoved(UiWindow& window) noexcept override {
        removed += &window == target ? 1 : 0;
    }

    const UiWindow* target = nullptr;
    bool closes = false;
    bool refuses = false;
    uint32 asked = 0;
    uint32 removed = 0;
    bool askedTarget = false;
    bool askedByOs = false;
    uint64 drawCalls = 0;
    uint64 targetsDrawn = 0;

private:
    const NullUiRenderer& renderer_;
};

struct ClosingBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    VectorImageAtlas icons{allocator, renderer};
    UiWindowSet windows{allocator, renderer, {}, icons, {}};
    ClosingListener listener{renderer};
    FakeClosingWindow* second = nullptr;

    ~ClosingBench() noexcept {
        windows.RemoveListener(listener);
    }

    UiWindow* AddWindow(FakeClosingWindow*& fake) noexcept {
        auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto native = UniquePtr<FakeClosingWindow>::TryMake(allocator);
        if (!root || !native) {
            return nullptr;
        }

        fake = native.Value().Get();
        auto added = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                                 Invariant("Closing"));
        return added ? added.Value() : nullptr;
    }

    // 주 창과 닫을 창을 만들고 한 번 그린다.
    bool Build() noexcept {
        FakeClosingWindow* primary = nullptr;
        if (AddWindow(primary) == nullptr) {
            return false;
        }

        listener.target = AddWindow(second);
        return listener.target != nullptr && windows.AddListener(listener) && windows.Step();
    }
};

} // namespace

// 코드가 닫는 창도 이번 차례에 그려진다. 그 프레임을 낸 뒤에 물어야 놓은 브러시를 가리키지 않는다.
TEST(UiWindowHost_ClosesAfterTheFrameIsSubmitted) {
    ClosingBench bench;
    REQUIRE(bench.Build());
    const uint64 drawCalls = bench.renderer.Statistics().drawCalls;
    const uint64 targetsDrawn = bench.renderer.Statistics().targetsDrawn;
    bench.listener.closes = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.listener.asked == 1 && bench.listener.askedTarget && !bench.listener.askedByOs);
    CHECK(bench.listener.drawCalls == drawCalls + 1);
    CHECK(bench.listener.targetsDrawn == targetsDrawn + 2);
    CHECK(bench.listener.removed == 1);

    // 남은 주 창만 그린다.
    bench.listener.target = nullptr;
    REQUIRE(bench.windows.Step());
    CHECK(bench.renderer.Statistics().targetsDrawn == targetsDrawn + 3);
}

// OS가 닫기를 요청한 창은 그리지 않는다. 거절하면 요청을 지우고 남아 다음 차례에 다시 그린다.
TEST(UiWindowHost_RefusedCloseKeepsTheWindow) {
    ClosingBench bench;
    REQUIRE(bench.Build());
    const uint64 targetsDrawn = bench.renderer.Statistics().targetsDrawn;
    bench.second->closeRequested = true;
    bench.listener.refuses = true;
    auto stepped = bench.windows.Step();
    REQUIRE(stepped);
    CHECK(stepped.Value());
    CHECK(bench.listener.asked == 1 && bench.listener.askedByOs);
    CHECK(bench.listener.targetsDrawn == targetsDrawn + 1);
    CHECK(!bench.second->closeRequested && bench.listener.removed == 0);

    REQUIRE(bench.windows.Step());
    CHECK(bench.listener.asked == 1);
    CHECK(bench.renderer.Statistics().targetsDrawn == targetsDrawn + 3);
}

} // namespace window_closing_tests_file

} // namespace rocks::ui
