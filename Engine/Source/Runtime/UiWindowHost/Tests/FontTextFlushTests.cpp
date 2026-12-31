#include "../../TextLayout/Tests/FontSourceTestSupport.h"
#include "FontTextTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiFramework/Effects/OffscreenLayer.h>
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

using fonttexttest::InitializeRoboto;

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

    // 창 테두리를 끄는 동안 OS가 부르는 그리기다. 시험이 liveResize.Execute()로 부른다.
    void SetLiveResizeHandler(LiveResizeHandler&& handler) noexcept override {
        liveResize = Move(handler);
    }

    LiveResizeHandler liveResize;
};

// 그린 횟수만 세는 요소다. 보관 레이어가 자식을 다시 기록했는지 본다.
class FlushPaintProbe final : public Element {
    ROCKS_UI_ELEMENT(FlushPaintProbe, Element)

public:
    explicit FlushPaintProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList&, int32) const noexcept override {
        ++paints;
        return Result<void>::Success();
    }

    mutable uint32 paints = 0;
};

// 래스터할 때 원본을 읽지 못해 잃는 face다. 그 밖의 일은 진짜 face가 한다.
class RasterLossFace final : public text::BackendFace {
public:
    explicit RasterLossFace(UniquePtr<text::BackendFace>&& face) noexcept : face_(Move(face)) {
    }

    ErrorCode Failure() const noexcept override {
        return failure_;
    }

    Result<void> Info(text::FontFaceInfo& out) noexcept override {
        return face_->Info(out);
    }

    Result<text::FontMetrics> Metrics(float size, float scale) noexcept override {
        return face_->Metrics(size, scale);
    }

    Result<uint32> GlyphIndex(uint32 codePoint) noexcept override {
        return face_->GlyphIndex(codePoint);
    }

    Result<void> Shape(const text::ShapeRunRequest& request,
                       Array<text::ShapedGlyph>& out) noexcept override {
        return face_->Shape(request, out);
    }

    Result<void> Rasterize(const text::GlyphRasterRequest&, text::GlyphBitmap&) noexcept override {
        failure_ = ErrorCode::IoError;
        return Result<void>::Failure(failure_);
    }

    Result<void> ExtractGeometry(uint32, text::GlyphGeometry&) noexcept override {
        failure_ = ErrorCode::IoError;
        return Result<void>::Failure(failure_);
    }

private:
    UniquePtr<text::BackendFace> face_;
    ErrorCode failure_ = ErrorCode::None;
};

// fragile 자료의 face만 RasterLossFace로 감싸는 backend다.
class RasterLossBackend final : public text::TextBackend {
public:
    RasterLossBackend(Allocator& allocator, UniquePtr<text::TextBackend>&& backend,
                      const SharedPtr<const text::FontFaceData>& fragile) noexcept
        : allocator_(allocator), backend_(Move(backend)), fragile_(fragile) {
    }

    Result<int32> CountSubFaces(const text::FontFaceData& data) noexcept override {
        return backend_->CountSubFaces(data);
    }

    Result<UniquePtr<text::BackendFace>>
    OpenFace(const text::FontFaceDesc& desc) noexcept override {
        using Opened = Result<UniquePtr<text::BackendFace>>;
        auto opened = backend_->OpenFace(desc);
        if (!opened || desc.data.Get() != fragile_.Get()) {
            return opened;
        }

        auto made = UniquePtr<RasterLossFace>::TryMake(allocator_, Move(opened.Value()));
        return made ? Opened::Success(UniquePtr<text::BackendFace>(Move(made.Value())))
                    : Opened::Failure(made.Error());
    }

    Result<void> FindBoundaries(text::TextBoundaryKind kind, StringView utf8, StringView culture,
                                Array<usize>& out) noexcept override {
        return backend_->FindBoundaries(kind, utf8, culture, out);
    }

    Result<void> ResolveBidi(StringView utf8, text::TextBaseDirection base,
                             Array<text::BidiRun>& out, bool& rightToLeft) noexcept override {
        return backend_->ResolveBidi(utf8, base, out, rightToLeft);
    }

    Result<void> GenerateDistanceField(const text::GlyphGeometry& geometry,
                                       const text::DistanceFieldRequest& request,
                                       text::GlyphBitmap& out) const noexcept override {
        return backend_->GenerateDistanceField(geometry, request, out);
    }

private:
    Allocator& allocator_;
    UniquePtr<text::TextBackend> backend_;
    SharedPtr<const text::FontFaceData> fragile_;
};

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

// 원본을 읽지 못해 face를 잃으면 그 글은 바로 다른 face로 셰이핑되고, 다음 프레임 경계가 앞서 만든
// 글자까지 다시 셰이핑하게 한다. 글리프 cache와 텍스처는 그대로다(Docs/Design/Font 13.4절 FT3b).
TEST(UiWindowHost_FontTextReshapesAfterLosingAFace) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    // 스트림이 가리키므로 글꼴보다 먼저 둔다.
    Array<uint8> bytes(allocator);
    textlayouttest::FontSourceLog log;
    FontText font(allocator, renderer);
    REQUIRE(textlayouttest::EnsureTextLibraries());
    REQUIRE(textlayouttest::ReadTestFile(fonttexttest::RobotoPath, bytes));
    auto backend = text::CreateTextBackend({.allocator = &allocator});
    auto stream = text::FontFaceData::TryCreateStream(
        allocator, textlayouttest::LoggedFontSource::Make(allocator, bytes.View(), log));
    auto memory = text::FontFaceData::TryCreate(allocator, bytes.View());
    REQUIRE(backend && stream && memory);
    const text::CompositeTypefaceEntry streamed[] = {
        {.name = "Regular", .face = {.data = stream.Value()}}};
    const text::CompositeTypefaceEntry backup[] = {
        {.name = "Regular", .face = {.data = memory.Value()}}};
    REQUIRE(font.Initialize(Move(backend.Value()),
                            {.defaultTypeface = streamed, .fallbackTypeface = backup}, {}));

    TextLabel first(allocator);
    TextLabel second(allocator);
    REQUIRE(font.SetText(first, "H", FontStyle{.size = LabelSize}));
    REQUIRE(first.ShapedGlyphs().Size() == 1);
    const PaintGlyph before = first.ShapedGlyphs()[0].glyph;
    CHECK(!font.BeginFrame());
    const uint64 generation = font.ShapingGeneration();
    const uint64 revision = font.ResourceRevision();

    // 이제 모든 읽기가 실패한다.
    log.failFrom = log.reads + 1;
    log.failCount = ~uint64{0};
    REQUIRE(font.SetText(second, "W", FontStyle{.size = LabelSize}));
    // 셰이핑이 이미 읽은 표로 끝나면 글리프를 만들다가 잃는다. 어느 쪽이든 글은 다 나온다.
    CHECK(second.ShapedGlyphs().Size() == 1);
    CHECK(font.BeginFrame());
    CHECK(font.ShapingGeneration() == generation + 1 && font.ResourceRevision() == revision);
    CHECK(renderer.DescribeTexture(before.resource));
    CHECK(!font.BeginFrame());

    REQUIRE(font.SetText(first, "H", FontStyle{.size = LabelSize}));
    REQUIRE(font.SetText(second, "W", FontStyle{.size = LabelSize}));
    REQUIRE(first.ShapedGlyphs().Size() == 1 && second.ShapedGlyphs().Size() == 1);
    const PaintGlyph after = first.ShapedGlyphs()[0].glyph;
    CHECK(after.source.face != before.source.face);
    CHECK(second.ShapedGlyphs()[0].glyph.source.face == after.source.face);
    // 자료가 같은 글꼴이라 크기도 같다.
    CHECK((after.size == before.size) && renderer.DescribeTexture(after.resource));
    CHECK(!font.BeginFrame());
}

// 셰이핑은 끝났는데 글리프를 만들다가 face를 잃어도, 레이블은 빠진 글자 없이 다른 face로
// 만들어진다. SetText와 문단(ShapeRuns) 모두다.
TEST(UiWindowHost_FontTextRetriesFacesLostWhileRasterizing) {
    for (const bool paragraph : {false, true}) {
        SystemAllocator allocator;
        NullUiRenderer renderer(allocator);
        Array<uint8> bytes(allocator);
        FontText font(allocator, renderer);
        REQUIRE(textlayouttest::EnsureTextLibraries());
        REQUIRE(textlayouttest::ReadTestFile(fonttexttest::RobotoPath, bytes));
        auto real = text::CreateTextBackend({.allocator = &allocator});
        auto fragile = text::FontFaceData::TryCreate(allocator, bytes.View());
        auto sound = text::FontFaceData::TryCreate(allocator, bytes.View());
        REQUIRE(real && fragile && sound);
        auto backend = UniquePtr<RasterLossBackend>::TryMake(allocator, allocator,
                                                             Move(real.Value()), fragile.Value());
        REQUIRE(backend);
        const text::CompositeTypefaceEntry main[] = {
            {.name = "Regular", .face = {.data = fragile.Value()}}};
        const text::CompositeTypefaceEntry backup[] = {
            {.name = "Regular", .face = {.data = sound.Value()}}};
        REQUIRE(font.Initialize(UniquePtr<text::TextBackend>(Move(backend.Value())),
                                {.defaultTypeface = main, .fallbackTypeface = backup}, {}));
        TextLabel label(allocator);
        const FontStyle style{.size = LabelSize};
        if (paragraph) {
            const TextShapeRun runs[] = {{.byteEnd = 2, .font = style}};
            REQUIRE(font.ShapeRuns(label, "HW", runs, {.defaultFont = style}));
        } else {
            REQUIRE(font.SetText(label, "HW", style));
        }

        REQUIRE(label.ShapedGlyphs().Size() == 2);
        CHECK(label.ShapedGlyphs()[0].glyph.source.face ==
              label.ShapedGlyphs()[1].glyph.source.face);
        for (const LabelGlyph& glyph : label.ShapedGlyphs()) {
            CHECK(renderer.DescribeTexture(glyph.glyph.resource));
        }

        // 잃은 face는 앞서 만든 글자에도 쓰였을 수 있어 다음 프레임 경계가 한 번 알린다.
        CHECK(font.BeginFrame() && !font.BeginFrame());
    }
}

// 비울 때 앞 비움 뒤로 쓰지 않은 face를 닫는다(끄면 열어 둔다). 닫은 face는 다음에 쓸 때 다시
// 연다.
TEST(UiWindowHost_FlushClosesIdleFaces) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    CHECK(font.OpenFaceCount() == 0);
    REQUIRE(InitializeRoboto(allocator, font));
    CHECK(font.OpenFaceCount() == 0);
    REQUIRE(font.OpenAllFaces());
    CHECK(font.OpenFaceCount() == 2);

    // 첫 비움 앞에서는 둘 다 썼고, 둘째 비움은 닫지 않는 설정이다.
    font.RequestFlush();
    CHECK(font.BeginFrame());
    font.SetUnloadFacesOnFlush(false);
    font.RequestFlush();
    CHECK(font.BeginFrame());
    CHECK(font.OpenFaceCount() == 2);

    font.SetUnloadFacesOnFlush(true);
    TextLabel label(allocator);
    REQUIRE(font.SetText(label, "H", FontStyle{.size = LabelSize}));
    font.RequestFlush();
    CHECK(font.BeginFrame());
    CHECK(font.OpenFaceCount() == 1);
    REQUIRE(font.SetText(label, "H", FontStyle{.typeface = Typeface::Bold, .size = LabelSize}));
    CHECK(font.OpenFaceCount() == 2);
}

// 창 묶음은 다음 Step에서 비우고 모든 창을 다시 그린다. 글자를 묶은 레이블은 다시 셰이핑하고,
// SetText로만 넣은 레이블과 지역 캐시 안의 레이블은 그릴 때 새 텍스처를 찾는다. 편집 글자도 새
// 텍스처를 쓰고, 스스로 다시 그리지 않는 보관 레이어도 다시 기록한다. 비운 뒤 아직 그리지 않은
// 창은 캡처할 수 없다.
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
    auto retained = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto probe = SharedPtr<FlushPaintProbe>::TryMake(allocator, allocator);
    auto native = UniquePtr<QuietWindow>::TryMake(allocator);
    auto otherNative = UniquePtr<QuietWindow>::TryMake(allocator);
    REQUIRE(shaper && stack && bound && fixed && cached && panel && other && native && otherNative);
    REQUIRE(retained && probe);
    auto edited =
        SharedPtr<EditableText>::TryMake(allocator, allocator, shaper.Value(), Platform{}, false);
    REQUIRE(edited && edited.Value()->Initialize("Edit", LabelSize));
    retained.Value()->SetRenderRules(false, false);
    REQUIRE(retained.Value()->SetWidthOverride(LabelSize));
    REQUIRE(retained.Value()->SetHeightOverride(LabelSize));
    REQUIRE(retained.Value()->TryAddChild(probe.Value()));
    const FontStyle style{.size = LabelSize};
    REQUIRE(bound.Value()->BindText(Invariant("Bound"), shaper.Value(), style));
    REQUIRE(font.SetText(*fixed.Value(), "Fixed", style));
    REQUIRE(font.SetText(*cached.Value(), "Cached", style));
    REQUIRE(font.SetText(*other.Value(), "Other", style));
    REQUIRE(panel.Value()->TryAddChild(cached.Value()));
    REQUIRE(stack.Value()->TryAddChild(bound.Value()));
    REQUIRE(stack.Value()->TryAddChild(fixed.Value()));
    REQUIRE(stack.Value()->TryAddChild(panel.Value()));
    REQUIRE(stack.Value()->TryAddChild(edited.Value()));
    REQUIRE(stack.Value()->TryAddChild(retained.Value()));
    auto main = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), stack.Value(),
                            Invariant("Main"));
    auto second = windows.Add(UniquePtr<platform::Window>(Move(otherNative.Value())), other.Value(),
                              Invariant("Second"));
    REQUIRE(main && second);
    REQUIRE(windows.Step());
    // "Bound"·"Fixed"·"Cached"·"Edit"의 글자 수와 "Other"의 글자 수다. 보관 레이어의 텍스처도 하나
    // 센다.
    constexpr usize MainGlyphs = 21;
    constexpr usize OtherGlyphs = 5;
    CHECK(CountLiveTextures(renderer, *main.Value()) == MainGlyphs);
    CHECK(CountLiveTextures(renderer, *second.Value()) == OtherGlyphs);
    // 보관 레이어는 첫 프레임에 표면을 얻고, 다음 프레임에 그 표면으로 바꿔 그린다.
    REQUIRE(windows.Step());
    auto quiet = windows.Step();
    REQUIRE(quiet);
    CHECK(!quiet.Value());

    const uint32 probePaints = probe.Value()->paints;
    CHECK(probePaints > 0);
    const uint64 revision = font.ResourceRevision();
    font.RequestFlush();
    auto flushed = windows.Step();
    REQUIRE(flushed);
    CHECK(flushed.Value());
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(CountLiveTextures(renderer, *main.Value()) == MainGlyphs);
    CHECK(CountLiveTextures(renderer, *second.Value()) == OtherGlyphs);
    CHECK(probe.Value()->paints > probePaints);
    REQUIRE(!bound.Value()->ShapedGlyphs().IsEmpty() && !fixed.Value()->ShapedGlyphs().IsEmpty());
    CHECK(bound.Value()->ShapedGlyphs()[0].glyph.source.resourceRevision == revision + 1);
    CHECK(fixed.Value()->ShapedGlyphs()[0].glyph.source.resourceRevision == revision);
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

// 창 크기를 끄는 동안의 그리기는 비우지 않는다(바깥 Step이 쌓은 그리기 목록이 텍스처를 쓴다).
// 요청은 다음 Step이 처리한다.
TEST(UiWindowHost_LiveResizeDoesNotFlushTheGlyphs) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(InitializeRoboto(allocator, font));
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<QuietWindow>::TryMake(allocator);
    REQUIRE(label && native);
    REQUIRE(font.SetText(*label.Value(), "Label", FontStyle{.size = LabelSize}));
    // 창 묶음이 소유한다.
    QuietWindow& quiet = *native.Value();
    auto window = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), label.Value(),
                              Invariant("Main"));
    REQUIRE(window);
    REQUIRE(windows.Step());
    const usize glyphs = CountLiveTextures(renderer, *window.Value());
    CHECK(glyphs > 0);

    const uint64 revision = font.ResourceRevision();
    font.RequestFlush();
    REQUIRE(quiet.liveResize.IsBound());
    quiet.liveResize.Execute();
    CHECK(font.ResourceRevision() == revision);
    CHECK(CountLiveTextures(renderer, *window.Value()) == glyphs);
    REQUIRE(windows.Step());
    CHECK(font.ResourceRevision() == revision + 1);
    CHECK(CountLiveTextures(renderer, *window.Value()) == glyphs);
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
