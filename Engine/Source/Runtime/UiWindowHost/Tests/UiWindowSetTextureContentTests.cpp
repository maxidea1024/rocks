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
// 그리지 않는 창은 건너뛴다. UI가 스스로 올린 SVG atlas 페이지는 UI 밖 변경이 아니다(개정 36). OS
// 창 대신 가짜 창을 쓰고 NullUiRenderer의 제출 대상 수로 센다.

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

// 시험 SVG다(작은 그림은 모두 atlas 첫 페이지에 든다).
constexpr StringView ContentFullSquare =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";
constexpr StringView ContentLeftHalf =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"8\" height=\"16\" fill=\"#FFFFFF\"/></svg>";
constexpr StringView ContentTopHalf =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"8\" fill=\"#FFFFFF\"/></svg>";

Span<const uint8> ContentBytes(StringView text) noexcept {
    return {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
}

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

// 머티리얼로 그린 상자의 명령에는 텍스처가 없다. 머티리얼이 읽는 텍스처의 내용이 바뀌면 그 창만
// 다시 제출한다.
TEST(UiWindowHost_MaterialTextureContentResubmitsDrawingWindow) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto read = renderer.CreateRenderTarget(ContentTextureSide, ContentTextureSide,
                                            UiTextureSampling::Image);
    auto other = renderer.CreateRenderTarget(ContentTextureSide, ContentTextureSide,
                                             UiTextureSampling::Image);
    REQUIRE(read && other);
    const UiTextureId slots[] = {read.Value()};
    UiMaterialDesc desc;
    desc.referencedTextureCount = 1;
    desc.textures = Span<const UiTextureId>(slots, 1);
    auto material = renderer.CreateMaterial(desc);
    REQUIRE(material);

    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeContentWindow>::TryMake(allocator);
    REQUIRE(root && image && native);
    Brush brush;
    brush.material = material.Value();
    brush.imageSize = {ContentImageSide, ContentImageSide};
    REQUIRE(image.Value()->SetBrush(brush));
    REQUIRE(root.Value()->TryAddChild(image.Value()));
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                        Invariant("Material")));
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);

    renderer.NoteTextureContentChanged(other.Value());
    CHECK(StepTargets(windows, renderer) == 0);
    renderer.NoteTextureContentChanged(read.Value());
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);
}

// UI가 스스로 올린 SVG atlas 페이지는 UI 밖 내용 변경이 아니다(41.18절 2 개정 36): 한 창이 새
// 그림을 그려 같은 페이지에 올려도, 그 페이지를 그리는 다른 창은 다시 제출하지 않는다. 그 뒤 UI
// 밖 텍스처 변경은 여전히 그 텍스처를 그리는 창을 다시 제출한다.
TEST(UiWindowHost_UiAtlasUploadDoesNotResubmitOtherWindows) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto full = icons.Register("Test/Full", ContentBytes(ContentFullSquare));
    auto left = icons.Register("Test/Left", ContentBytes(ContentLeftHalf));
    auto top = icons.Register("Test/Top", ContentBytes(ContentTopHalf));
    REQUIRE(full && left && top);
    const uint8 pixels[ContentTextureSide * ContentTextureSide * 4]{};
    auto outside = renderer.CreateTexture({.width = ContentTextureSide,
                                           .height = ContentTextureSide,
                                           .usage = UiTextureUsage::Dynamic},
                                          pixels);
    REQUIRE(outside);

    // 바뀌는 창은 SVG 하나를, 그대로인 창은 SVG 하나와 UI 밖 텍스처를 그린다.
    const Vec2 side{ContentImageSide, ContentImageSide};
    auto changing = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto steady = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto changingImage = SharedPtr<Image>::TryMake(allocator, allocator);
    auto steadyImage = SharedPtr<Image>::TryMake(allocator, allocator);
    auto outsideImage = SharedPtr<Image>::TryMake(allocator, allocator);
    REQUIRE(changing && steady && changingImage && steadyImage && outsideImage);
    REQUIRE(changingImage.Value()->SetBrush(Brush::Vector(full.Value(), side)));
    REQUIRE(steadyImage.Value()->SetBrush(Brush::Vector(left.Value(), side)));
    Brush outsideBrush;
    outsideBrush.resource = outside.Value();
    outsideBrush.imageSize = side;
    REQUIRE(outsideImage.Value()->SetBrush(outsideBrush));
    REQUIRE(changing.Value()->TryAddChild(changingImage.Value()));
    REQUIRE(steady.Value()->TryAddChild(steadyImage.Value()));
    REQUIRE(steady.Value()->TryAddChild(outsideImage.Value()));
    auto changingNative = UniquePtr<FakeContentWindow>::TryMake(allocator);
    auto steadyNative = UniquePtr<FakeContentWindow>::TryMake(allocator);
    REQUIRE(changingNative && steadyNative);
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(changingNative.Value())), changing.Value(),
                        Invariant("Changing")));
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(steadyNative.Value())), steady.Value(),
                        Invariant("Steady")));

    CHECK(StepTargets(windows, renderer) == 2);
    CHECK(StepTargets(windows, renderer) == 0);

    // 새 그림을 그리면 atlas가 페이지를 다시 올린다(텍스처 내용 revision이 오른다). 그 창만
    // 제출한다.
    const uint64 beforeUpload = renderer.TextureContentRevision();
    REQUIRE(changingImage.Value()->SetBrush(Brush::Vector(top.Value(), side)));
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(renderer.TextureContentRevision() > beforeUpload);
    CHECK(StepTargets(windows, renderer) == 0);

    // UI 밖 변경은 그 텍스처를 그리는 창을 다시 제출한다.
    renderer.NoteTextureContentChanged(outside.Value());
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);
}

// 그리기 자원을 올리지 못한 프레임은 그 Step의 실패다. 목록이 그대로여도 다음 Step이 창을 다시
// 제출해야 화면이 옛 그림으로 남지 않는다.
TEST(UiWindowHost_FailedUploadResubmitsTheWindow) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto full = icons.Register("Test/Full", ContentBytes(ContentFullSquare));
    auto left = icons.Register("Test/Left", ContentBytes(ContentLeftHalf));
    REQUIRE(full && left);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeContentWindow>::TryMake(allocator);
    REQUIRE(root && image && native);
    const Vec2 side{ContentImageSide, ContentImageSide};
    REQUIRE(image.Value()->SetBrush(Brush::Vector(full.Value(), side)));
    REQUIRE(root.Value()->TryAddChild(image.Value()));
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                        Invariant("Upload")));
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);

    REQUIRE(image.Value()->SetBrush(Brush::Vector(left.Value(), side)));
    renderer.FailNextTextureUpdate(ErrorCode::OutOfMemory);
    const uint64 drawn = renderer.Statistics().targetsDrawn;
    const auto failed = windows.Step();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    CHECK(renderer.Statistics().targetsDrawn == drawn);
    CHECK(renderer.DroppedTargetCount() == 1);

    // 아무것도 바꾸지 않았는데 다시 제출한다. 그 뒤로는 쉰다.
    CHECK(StepTargets(windows, renderer) == 1);
    CHECK(StepTargets(windows, renderer) == 0);
}

// 색각 설정이 바뀌면 그리기 목록이 같아도 모든 창을 한 번 다시 제출한다(Docs/Design/Renderer
// 51.8.8절). 같은 설정을 다시 주면 제출하지 않는다.
TEST(UiWindowHost_ColorVisionResubmitsEveryWindow) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    for (uint32 index = 0; index < 2; ++index) {
        auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto native = UniquePtr<FakeContentWindow>::TryMake(allocator);
        REQUIRE(root && native);
        REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                            Invariant("ColorVision")));
    }

    CHECK(StepTargets(windows, renderer) == 2);
    CHECK(StepTargets(windows, renderer) == 0);
    const ColorVisionSettings settings{ColorVisionType::Protanope, 1.0f, true, false};
    REQUIRE(windows.Renderer().SetColorVision(settings));
    CHECK(StepTargets(windows, renderer) == 2);
    CHECK(StepTargets(windows, renderer) == 0);
    REQUIRE(windows.Renderer().SetColorVision(settings));
    CHECK(StepTargets(windows, renderer) == 0);
}

} // namespace window_texture_content_tests_file

} // namespace rocks::ui
