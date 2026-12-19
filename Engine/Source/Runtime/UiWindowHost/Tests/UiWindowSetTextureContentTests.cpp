#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// UI 밖에서 내용이 바뀐 텍스처를 그리는 창만 다시 제출한다(Docs/Design/UiToolkit 41.18절): 그리기
// 목록이 같아도 그 텍스처의 내용 revision이 창이 본 것보다 크면 창을 다시 제출하고, 그 텍스처를
// 그리지 않는 창은 건너뛴다. OS 창 대신 가짜 창을 쓰고 NullUiRenderer의 제출 대상 수로 센다.

namespace rocks::ui {

namespace window_texture_content_tests_file {

namespace {

constexpr uint32 ContentFakeWidth = 160;
constexpr uint32 ContentFakeHeight = 120;
constexpr uint32 ContentTextureSide = 2;
constexpr float ContentImageSide = 16.0f;

class FakeContentWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return ContentFakeWidth;
    }

    uint32 Height() const noexcept override {
        return ContentFakeHeight;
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

    // OS 다시 그리기 요청은 없다(기본값은 참 — 매 Step 다시 제출하게 된다).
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
};

// 이번 Step이 제출한 창 수다.
uint64 StepTargets(UiWindowSet& windows, const NullUiRenderer& renderer) noexcept {
    const uint64 before = renderer.Statistics().targetsDrawn;
    if (!windows.Step()) {
        return ~uint64{0};
    }

    return renderer.Statistics().targetsDrawn - before;
}

} // namespace

TEST(UiWindowHost_ChangedTextureResubmitsOnlyWindowsDrawingIt) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    const uint8 pixels[ContentTextureSide * ContentTextureSide * 4]{};
    auto shown = renderer.CreateTexture({.width = ContentTextureSide,
                                         .height = ContentTextureSide,
                                         .usage = UiTextureUsage::Dynamic},
                                        pixels);
    auto hidden = renderer.CreateTexture({.width = ContentTextureSide,
                                          .height = ContentTextureSide,
                                          .usage = UiTextureUsage::Dynamic},
                                         pixels);
    REQUIRE(shown && hidden);

    // 첫 창은 shown 텍스처를 그리고, 둘째 창은 텍스처를 그리지 않는다.
    auto drawing = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto plain = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    REQUIRE(drawing && plain && image);
    Brush brush;
    brush.resource = shown.Value();
    brush.imageSize = {ContentImageSide, ContentImageSide};
    REQUIRE(image.Value()->SetBrush(brush));
    REQUIRE(drawing.Value()->TryAddChild(image.Value()));
    auto drawingNative = UniquePtr<FakeContentWindow>::TryMake(allocator);
    auto plainNative = UniquePtr<FakeContentWindow>::TryMake(allocator);
    REQUIRE(drawingNative && plainNative);
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(drawingNative.Value())), drawing.Value(),
                        Invariant("Drawing")));
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(plainNative.Value())), plain.Value(),
                        Invariant("Plain")));

    // 첫 프레임은 두 창을 모두 제출하고, 바뀐 것이 없으면 아무 창도 제출하지 않는다.
    CHECK(StepTargets(windows, renderer) == 2);
    CHECK(StepTargets(windows, renderer) == 0);

    // 그리는 텍스처의 화소를 올리면 그 창만 다시 제출한다(목록은 같다).
    REQUIRE(renderer.UpdateTexture(shown.Value(), pixels));
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);

    // 어느 창도 그리지 않는 텍스처가 바뀌면 다시 제출하지 않는다.
    renderer.NoteTextureContentChanged(hidden.Value());
    CHECK(StepTargets(windows, renderer) == 0);

    // 렌더 lane이 그린 타깃처럼 알림만 받아도 그 텍스처를 그리는 창을 다시 제출한다.
    renderer.NoteTextureContentChanged(shown.Value());
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);
}

} // namespace window_texture_content_tests_file

} // namespace rocks::ui
