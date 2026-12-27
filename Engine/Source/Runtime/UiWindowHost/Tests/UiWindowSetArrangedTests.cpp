#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// 창의 배치가 끝난 자리에 끼우는 pass다(Docs/Design/UiToolkit 33.5절): 부를 때 루트는 이미 창
// 크기로 배치돼 있고, 쌓은 pass는 창의 그리기 목록이 같아도 창과 함께 제출된다. 최소화한 창은
// 부르지 않는다. OS 창 대신 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_arranged_tests_file {

namespace {

constexpr uint32 ArrangedWidth = 160;
constexpr uint32 ArrangedHeight = 120;
constexpr uint32 EmbeddedSide = 8;

class FakeArrangedWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return ArrangedWidth;
    }

    uint32 Height() const noexcept override {
        return ArrangedHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return minimized;
    }

    // OS 다시 그리기 요청은 없다(기본값은 참이다).
    bool ConsumeRepaint() noexcept override {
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

    bool minimized = false;
};

// 창에 끼운 다른 화면이다. 불릴 때마다 자기 텍스처에 그리는 pass 하나를 쌓는다.
class EmbeddedView final : public UiWindowSetListener {
public:
    explicit EmbeddedView(Allocator& allocator) noexcept : content(allocator) {
    }

    void OnWindowArranged(UiWindow& window, UiDrawBuffer& buffer) noexcept override {
        ++calls;
        rootSize = root != nullptr ? root->GetGeometry().size : Vec2();
        sameWindow = root != nullptr && Application::Find(*root) == &window.App();
        if (draws) {
            CHECK(buffer.AddRetainedPass(target, EmbeddedSide, EmbeddedSide, {}, content).IsOk());
        }
    }

    DrawBatch content;
    UiTextureId target{};
    Element* root = nullptr;
    Vec2 rootSize{};
    uint32 calls = 0;
    bool sameWindow = false;
    bool draws = true;
};

} // namespace

TEST(UiWindowHost_ArrangedWindowTakesEmbeddedPasses) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto target =
        renderer.CreateRenderTarget(EmbeddedSide, EmbeddedSide, UiTextureSampling::Premultiplied);
    REQUIRE(target);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeArrangedWindow>::TryMake(allocator);
    REQUIRE(root && native);
    FakeArrangedWindow* window = native.Value().Get();
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                        Invariant("Arranged")));
    EmbeddedView view(allocator);
    view.target = target.Value();
    view.root = root.Value().Get();
    REQUIRE(windows.AddListener(view));

    // 첫 프레임부터 배치된 크기를 본다.
    REQUIRE(windows.Step());
    CHECK(view.calls == 1);
    CHECK(view.sameWindow);
    CHECK(view.rootSize ==
          Vec2(static_cast<float>(ArrangedWidth), static_cast<float>(ArrangedHeight)));
    CHECK(renderer.Statistics().passesDrawn == 1 && renderer.Statistics().targetsDrawn == 1);

    // 창의 그리기 목록은 같지만 pass가 있으므로 창도 다시 제출한다.
    REQUIRE(windows.Step());
    CHECK(view.calls == 2);
    CHECK(renderer.Statistics().passesDrawn == 2 && renderer.Statistics().targetsDrawn == 2);

    // 쌓은 것이 없으면 제출하지 않는다.
    view.draws = false;
    REQUIRE(windows.Step());
    CHECK(view.calls == 3);
    CHECK(renderer.Statistics().targetsDrawn == 2);

    window->minimized = true;
    REQUIRE(windows.Step());
    CHECK(view.calls == 3);
    windows.RemoveListener(view);
    renderer.ReleaseTexture(target.Value());
}

} // namespace window_arranged_tests_file

} // namespace rocks::ui
