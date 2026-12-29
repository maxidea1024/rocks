#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 글리프 cache를 비운 뒤에도 모든 레이블이 다시 그려지는지의 시험이다(Docs/Design/Font 13.3절
// FT3a). 비우면 글리프 텍스처가 모두 없어지므로, 그린 목록에 없어진 텍스처가 남지 않았는지를
// 렌더러에 묻는다.

namespace rocks::ui {

namespace font_text_flush_tests_file {

namespace {

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr float LabelSize = 12.0f;
constexpr uint32 WindowWidth = 640;
constexpr uint32 WindowHeight = 400;

// 스스로 다시 그리기를 요청하지 않는 가짜 창이다.
class QuietWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return WindowWidth;
    }

    uint32 Height() const noexcept override {
        return WindowHeight;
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

    platform::WindowFrame Frame() const noexcept override {
        return platform::WindowFrame::System;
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

    bool ConsumeRepaint() noexcept override {
        return false;
    }
};

// Roboto 하나를 Regular로 둔 글꼴을 준비한다.
bool InitializeRoboto(Allocator& allocator, FontText& font,
                      const text::GlyphCacheSettings& settings = {}) noexcept {
    if (!textlayouttest::EnsureTextLibraries()) {
        return false;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    Array<uint8> bytes(allocator);
    if (!backend || !textlayouttest::ReadTestFile(RobotoPath, bytes)) {
        return false;
    }

    auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
    if (!data) {
        return false;
    }

    const text::CompositeTypefaceEntry regular[] = {
        {.name = "Regular", .face = {.data = Move(data.Value())}}};
    return font.Initialize(Move(backend.Value()), {.defaultTypeface = regular}, settings).IsOk();
}

// 창의 그리기 목록에서 텍스처를 쓰는 상자 수다. 없어진 텍스처를 가리키는 상자가 있으면 0이다.
usize CountLiveTextures(UiRenderer& renderer, UiWindow& window) noexcept {
    auto cache = window.App().UpdateArrangedPaintCache();
    if (!cache) {
        return 0;
    }

    usize count = 0;
    for (const PaintBox& box : cache.Value()->List().Boxes()) {
        if (box.resource.IsNull()) {
            continue;
        }

        if (!renderer.DescribeTexture(box.resource)) {
            return 0;
        }

        ++count;
    }

    return count;
}

} // namespace

// 요청이 없으면 프레임 경계에서 아무 일도 없다. 비우면 두 세대가 오르고, 비우기 전에 만든 글리프도
// 다시 찾을 수 있다.
TEST(UiWindowHost_FontTextFlushesAtTheFrameBoundary) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    // 준비 전에는 아무것도 하지 않는다.
    font.RequestFlush();
    CHECK(!font.BeginFrame());
    CHECK(font.OpenAllFaces().Error() == ErrorCode::NotReady);
    REQUIRE(InitializeRoboto(allocator, font));
    REQUIRE(font.OpenAllFaces());
    CHECK(!font.BeginFrame());

    TextLabel label(allocator);
    REQUIRE(font.SetText(label, "H", FontStyle{.size = LabelSize}));
    REQUIRE(label.ShapedGlyphs().Size() == 1);
    const PaintGlyph glyph = label.ShapedGlyphs()[0].glyph;
    CHECK(glyph.source.resourceRevision == font.ResourceRevision());
    CHECK(renderer.DescribeTexture(glyph.resource));
    const uint64 generation = font.ShapingGeneration();
    const uint64 revision = font.ResourceRevision();

    font.RequestFlush();
    // 비움은 프레임 경계까지 미룬다.
    CHECK(renderer.DescribeTexture(glyph.resource));
    CHECK(font.BeginFrame());
    CHECK(font.ShapingGeneration() == generation + 1);
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(!renderer.DescribeTexture(glyph.resource));
    CHECK(!font.BeginFrame());

    auto resolved = font.Resolve(glyph.source, 1.0f, {});
    REQUIRE(resolved);
    CHECK((resolved.Value().size == glyph.size));
    CHECK(renderer.DescribeTexture(resolved.Value().resource));
    // 모르는 face의 글리프는 그리지 않는다.
    PaintGlyphSource unknown = glyph.source;
    unknown.face.generation += 1;
    auto missing = font.Resolve(unknown, 1.0f, {});
    REQUIRE(missing);
    CHECK((missing.Value().size == Vec2{}));
    unknown.face = {};
    CHECK(font.Resolve(unknown, 1.0f, {}).Error() == ErrorCode::InvalidArgument);
}

// 창 묶음은 다음 Step에서 비우고 모든 창을 다시 그린다. 글자를 묶은 레이블, SetText로만 넣은
// 레이블, 지역 캐시 안의 레이블이 모두 새 텍스처를 쓴다. 비운 뒤 아직 그리지 않은 창은 캡처할 수
// 없다.
TEST(UiWindowHost_FlushRedrawsEveryLabel) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(InitializeRoboto(allocator, font));
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto bound = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto fixed = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto cached = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto panel = SharedPtr<CachePanel>::TryMake(allocator, allocator);
    auto other = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<QuietWindow>::TryMake(allocator);
    auto otherNative = UniquePtr<QuietWindow>::TryMake(allocator);
    REQUIRE(shaper && stack && bound && fixed && cached && panel && other && native && otherNative);
    const FontStyle style{.size = LabelSize};
    REQUIRE(bound.Value()->BindText(Invariant("Bound"), shaper.Value(), style));
    REQUIRE(font.SetText(*fixed.Value(), "Fixed", style));
    REQUIRE(font.SetText(*cached.Value(), "Cached", style));
    REQUIRE(font.SetText(*other.Value(), "Other", style));
    REQUIRE(panel.Value()->TryAddChild(cached.Value()));
    REQUIRE(stack.Value()->TryAddChild(bound.Value()));
    REQUIRE(stack.Value()->TryAddChild(fixed.Value()));
    REQUIRE(stack.Value()->TryAddChild(panel.Value()));
    auto main = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), stack.Value(),
                            Invariant("Main"));
    auto second = windows.Add(UniquePtr<platform::Window>(Move(otherNative.Value())), other.Value(),
                              Invariant("Second"));
    REQUIRE(main && second);
    REQUIRE(windows.Step());
    // "Bound"·"Fixed"·"Cached"의 글자 수와 "Other"의 글자 수다.
    constexpr usize MainGlyphs = 16;
    constexpr usize OtherGlyphs = 5;
    CHECK(CountLiveTextures(renderer, *main.Value()) == MainGlyphs);
    CHECK(CountLiveTextures(renderer, *second.Value()) == OtherGlyphs);
    auto quiet = windows.Step();
    REQUIRE(quiet);
    CHECK(!quiet.Value());

    const uint64 revision = font.ResourceRevision();
    font.RequestFlush();
    auto flushed = windows.Step();
    REQUIRE(flushed);
    CHECK(flushed.Value());
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(CountLiveTextures(renderer, *main.Value()) == MainGlyphs);
    CHECK(CountLiveTextures(renderer, *second.Value()) == OtherGlyphs);
    quiet = windows.Step();
    REQUIRE(quiet);
    CHECK(!quiet.Value());

    // 비운 뒤 그리기 전에는 창의 목록이 없어진 텍스처를 가리킨다.
    Array<uint8> pixels(allocator);
    uint32 width = 0;
    uint32 height = 0;
    CHECK(windows.CaptureWindow(*main.Value(), pixels, width, height));
    font.RequestFlush();
    REQUIRE(font.BeginFrame());
    CHECK(windows.CaptureWindow(*main.Value(), pixels, width, height).Error() ==
          ErrorCode::NotReady);
    main.Value()->App().InvalidateTextShaping();
    second.Value()->App().InvalidateTextShaping();
    REQUIRE(windows.Step());
    CHECK(windows.CaptureWindow(*main.Value(), pixels, width, height));
}

// atlas가 넘치면 cache가 스스로 비움을 요청하고 창 묶음의 다음 Step이 비운다. 비울 때 쓰지 않는
// face를 닫을지는 공급자가 정한다.
TEST(UiWindowHost_OverflowingTheAtlasFlushesOnTheNextStep) {
    // 128 atlas에 글자 하나씩만 들어가는 크기다(75 pt = 100 px).
    constexpr float HugeSize = 75.0f;
    // 넘침이 성장 창(1 프레임) 밖이 되는 Step 수다.
    constexpr uint32 SettledSteps = 3;
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(InitializeRoboto(allocator, font, {.alphaAtlasSize = text::MinFontAtlasSize}));
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);
    uint32 asked = 0;
    windows.SetFontUnloadFacesSource(Delegate<bool()>::CreateLambda([&asked]() noexcept {
        ++asked;
        return true;
    }));
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<QuietWindow>::TryMake(allocator);
    REQUIRE(label && native);
    REQUIRE(font.SetText(*label.Value(), "A", FontStyle{.size = HugeSize}));
    auto window = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), label.Value(),
                              Invariant("Main"));
    REQUIRE(window);
    for (uint32 step = 0; step < SettledSteps; ++step) {
        REQUIRE(windows.Step());
    }

    CHECK(asked == SettledSteps);
    const uint64 revision = font.ResourceRevision();
    REQUIRE(font.SetText(*label.Value(), "BDH", FontStyle{.size = HugeSize}));
    CHECK(font.ResourceRevision() == revision);
    REQUIRE(windows.Step());
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(CountLiveTextures(renderer, *window.Value()) == 3);
    // 같은 글자를 다시 넣는 것은 성장 창 안이라 한도가 늘고, 비움이 되풀이되지 않는다.
    REQUIRE(windows.Step());
    REQUIRE(windows.Step());
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(CountLiveTextures(renderer, *window.Value()) == 3);
}

} // namespace font_text_flush_tests_file

} // namespace rocks::ui
