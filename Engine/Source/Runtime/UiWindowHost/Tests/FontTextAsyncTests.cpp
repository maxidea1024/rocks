#include "../../TextLayout/Tests/FontSourceTestSupport.h"
#include "FontTextTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// 글꼴 파일을 기다리지 않고 읽는 FontText다(ui.font.async_lazy_load — Docs/Design/Font 13.5절
// FT3f). 읽기는 시험이 끝낸다.
namespace rocks::ui::font_text_async_tests {

using textlayouttest::FontReadGate;
using textlayouttest::GatedFontSource;

constexpr float AsyncFontSize = 12.0f;

// 기본 face는 시험이 끝내는 파일이고, 나머지 글자를 맡는 face는 메모리에 있는 글꼴이다.
struct AsyncBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    Array<uint8> bytes{allocator};
    // 글꼴보다 오래 산다.
    FontReadGate gate{Span<const uint8>()};
    FontText font{allocator, renderer};
    SharedPtr<FontTextShaper> shaper;

    // enabled를 Initialize 앞에서 정한다(뒤에 정해도 같다 — 다른 시험이 본다).
    bool Build(bool enabled) noexcept {
        font.SetAsyncFaceLoading(enabled);
        if (!textlayouttest::EnsureTextLibraries() ||
            !textlayouttest::ReadTestFile(fonttexttest::RobotoPath, bytes)) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});

        gate.bytes = bytes.View();
        auto memory = text::FontFaceData::TryCreate(allocator, bytes.View());
        const auto deferred = GatedFontSource::MakeDeferred(allocator, gate);
        auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
        if (!backend || !memory || !deferred || !made) {
            return false;
        }

        shaper = made.Value();
        const text::CompositeTypefaceEntry base[] = {
            {.name = "Regular", .face = {.data = deferred}}};
        const text::CompositeTypefaceEntry fallback[] = {
            {.name = "Regular", .face = {.data = Move(memory.Value())}}};
        return font
            .Initialize(Move(backend.Value()),
                        {.defaultTypeface = base, .fallbackTypeface = fallback})
            .IsOk();
    }
};

const FontStyle AsyncStyle{.size = AsyncFontSize};

// 읽는 동안 모든 셰이핑 길이 준비 중으로 성공하고, 끝나면 세대가 한 번 오른다.
TEST(UiWindowHost_AsyncFontFilesLeaveTheTextPending) {
    AsyncBench bench;
    REQUIRE(bench.Build(true));
    TextLabel styled(bench.allocator);
    TextLabel sized(bench.allocator);
    TextLabel mixed(bench.allocator);
    TextLabel empty(bench.allocator);
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = AsyncStyle},
                                 {.byteEnd = 2, .font = {.size = 2 * AsyncFontSize}}};
    const auto shape = [&]() noexcept {
        return bench.shaper->ShapeStyled(styled, "Hi", AsyncStyle) &&
               bench.font.SetText(sized, "Hi", 16) &&
               bench.shaper->ShapeRuns(bench.allocator, mixed, "Hi", runs,
                                       {.defaultFont = AsyncStyle}) &&
               bench.shaper->ShapeEmptyLine(bench.allocator, empty, AsyncStyle);
    };
    const uint64 generation = bench.shaper->ShapingGeneration();
    REQUIRE(shape());
    CHECK(styled.IsTextPending() && styled.GetText() == "Hi");
    CHECK(sized.IsTextPending() && mixed.IsTextPending() && mixed.GetText() == "Hi");
    CHECK(empty.IsTextPending());
    CHECK(bench.font.IsLoadingFaces() && bench.gate.begun == 1);
    // 다른 face로 먼저 그리지 않는다.
    CHECK(bench.font.OpenFaceCount() == 0);
    CHECK(!bench.font.BeginFrame() && bench.shaper->ShapingGeneration() == generation);

    bench.gate.CompleteAll();
    CHECK(bench.font.IsLoadingFaces());
    CHECK(bench.font.BeginFrame() && !bench.font.IsLoadingFaces());
    CHECK(bench.shaper->ShapingGeneration() == generation + 1);
    CHECK(!bench.font.BeginFrame());
    REQUIRE(shape());
    CHECK(!styled.IsTextPending() && styled.ShapedGlyphs().Size() == 2);
    CHECK(!sized.IsTextPending() && !mixed.IsTextPending());
    CHECK(!empty.IsTextPending() && empty.LineHeight() > 0);
    CHECK(bench.font.OpenFaceCount() == 1 && bench.gate.begun == 1);
}

// 읽지 못한 파일은 끝난 뒤의 셰이핑이 다른 face로 넘긴다. 잠깐의 실패는 다시 읽는다.
TEST(UiWindowHost_AsyncFontFilesRetryOrFallBack) {
    AsyncBench bench;
    REQUIRE(bench.Build(true));
    TextLabel label(bench.allocator);
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    bench.gate.CompleteAll(ErrorCode::Cancelled);
    REQUIRE(bench.font.BeginFrame());
    CHECK(bench.shaper->ShapeStyled(label, "H", AsyncStyle).Error() == ErrorCode::Cancelled);
    // 읽는 글꼴은 없지만 다시 셰이핑할 글자가 있으므로 캡처는 더 기다린다.
    CHECK(label.IsTextPending() && bench.font.IsLoadingFaces());
    // 기다리던 글자가 빈 칸으로 굳지 않게 다음 프레임에 다시 한다.
    REQUIRE(bench.font.BeginFrame());
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(label.IsTextPending() && bench.gate.begun == 2);

    bench.gate.CompleteAll(ErrorCode::IoError);
    REQUIRE(bench.font.BeginFrame());
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(!label.IsTextPending() && label.ShapedGlyphs().Size() == 1);
    CHECK(bench.gate.begun == 2 && bench.font.OpenFaceCount() == 1);
}

// 기본 face는 그 자리에서 읽는 파일이고, 대체 face는 메모리에 있는 글꼴이다.
struct FileBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    // 글꼴보다 오래 산다.
    Array<uint8> bytes{allocator};
    textlayouttest::FontSourceLog log;
    FontText font{allocator, renderer};
    SharedPtr<FontTextShaper> shaper;

    bool Build() noexcept {
        constexpr uint64 BlockBytes = 64 * 1024;
        log.blockBytes = BlockBytes;
        if (!textlayouttest::EnsureTextLibraries() ||
            !textlayouttest::ReadTestFile(fonttexttest::RobotoPath, bytes)) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});

        auto file = text::FontFaceData::TryCreateDeferred(
            allocator, textlayouttest::LoggedFontSource::Make(allocator, bytes.View(), log));
        auto memory = text::FontFaceData::TryCreate(allocator, bytes.View());
        auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
        if (!backend || !file || !memory || !made) {
            return false;
        }

        shaper = made.Value();
        const text::CompositeTypefaceEntry base[] = {
            {.name = "Regular", .face = {.data = Move(file.Value())}}};
        const text::CompositeTypefaceEntry fallback[] = {
            {.name = "Regular", .face = {.data = Move(memory.Value())}}};
        return font
            .Initialize(Move(backend.Value()),
                        {.defaultTypeface = base, .fallbackTypeface = fallback})
            .IsOk();
    }
};

// 기본 글꼴 파일을 읽다가 취소되어도 빈 글자로 굳지 않는다. 다음 프레임이 다시 부르게 한다.
TEST(UiWindowHost_HostFontRetriesACancelledRead) {
    FileBench bench;
    REQUIRE(bench.Build());
    bench.log.failFrom = 1;
    bench.log.error = ErrorCode::Cancelled;
    TextLabel label(bench.allocator);
    const uint64 generation = bench.shaper->ShapingGeneration();
    CHECK(bench.shaper->ShapeStyled(label, "H", AsyncStyle).Error() == ErrorCode::Cancelled);
    CHECK(label.ShapedGlyphs().IsEmpty() && bench.font.IsLoadingFaces());
    REQUIRE(bench.font.BeginFrame());
    CHECK(bench.shaper->ShapingGeneration() == generation + 1);
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(label.ShapedGlyphs().Size() == 1 && bench.font.OpenFaceCount() == 1);
    CHECK(!bench.font.IsLoadingFaces() && !bench.font.BeginFrame());
}

// 다시 해도 같은 오류는 다시 부르지 않는다.
TEST(UiWindowHost_HostFontDoesNotRetryABrokenFile) {
    FileBench bench;
    REQUIRE(bench.Build());
    bench.log.failFrom = 1;
    TextLabel label(bench.allocator);
    // 기본 face를 열지 못하면 대체 face로 그린다.
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(label.ShapedGlyphs().Size() == 1);
    CHECK(!bench.font.IsLoadingFaces() && !bench.font.BeginFrame());
}

// typeface 하나만 연다. 비동기 읽기를 켰어도 다 읽고 돌아오고, 읽지 못하면 그 오류다.
TEST(UiWindowHost_OpenTypefaceOpensOneFace) {
    FileBench bench;
    CHECK(bench.font.OpenTypeface(Typeface::Regular).Error() == ErrorCode::NotReady);
    REQUIRE(bench.Build());
    bench.font.SetAsyncFaceLoading(true);
    CHECK(bench.font.OpenTypeface(Typeface::Italic).Error() == ErrorCode::NotFound);
    CHECK(bench.font.OpenTypeface(Typeface::First).Error() == ErrorCode::NotFound);
    CHECK(bench.font.OpenFaceCount() == 0 && bench.log.reads == 0);
    REQUIRE(bench.font.OpenTypeface(Typeface::Regular));
    CHECK(bench.font.OpenFaceCount() == 1 && bench.log.reads > 0);
    CHECK(!bench.font.IsLoadingFaces());

    FileBench broken;
    REQUIRE(broken.Build());
    broken.log.failFrom = 1;
    CHECK(broken.font.OpenTypeface(Typeface::Regular).Error() == ErrorCode::IoError);
}

// 캡처는 읽기를 기다린 뒤 다시 셰이핑한다. 읽는 중에 글꼴을 없애도 된다.
TEST(UiWindowHost_AsyncFontFilesCanBeFinished) {
    AsyncBench bench;
    REQUIRE(bench.Build(true));
    bench.font.FinishPendingFaces();
    TextLabel label(bench.allocator);
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    platform::Thread reader;
    REQUIRE(reader.Start(
                [](void* context) noexcept { static_cast<FontReadGate*>(context)->CompleteAll(); },
                &bench.gate) == platform::ThreadStatus::Success);
    bench.font.FinishPendingFaces();
    CHECK(reader.Join() == platform::ThreadStatus::Success);
    CHECK(bench.font.BeginFrame() && !bench.font.IsLoadingFaces());
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(!label.IsTextPending());

    AsyncBench dropped;
    REQUIRE(dropped.Build(true));
    TextLabel waiting(dropped.allocator);
    REQUIRE(dropped.shaper->ShapeStyled(waiting, "H", AsyncStyle));
    CHECK(waiting.IsTextPending() && dropped.gate.count == 1);
}

// 처음부터 여는 호스트는 비동기를 켰어도 그 자리에서 오류를 안다.
TEST(UiWindowHost_OpenAllFacesReadsWhileAsyncIsOn) {
    AsyncBench bench;
    REQUIRE(bench.Build(true));
    // 이 소스는 기다리는 읽기를 하지 못한다.
    CHECK(bench.font.OpenAllFaces().Error() == ErrorCode::Unsupported);
    CHECK(bench.gate.begun == 0 && !bench.font.IsLoadingFaces());
}

// 기본은 기다린다. 읽는 도중에 켜고 꺼도 된다.
TEST(UiWindowHost_AsyncFontFilesAreOffByDefault) {
    AsyncBench bench;
    REQUIRE(bench.Build(false));
    TextLabel label(bench.allocator);
    // 이 소스는 기다리는 읽기를 하지 못한다. 그래서 다른 face로 넘어간 것이 기다렸다는 뜻이다.
    REQUIRE(bench.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(!label.IsTextPending() && bench.gate.begun == 0 && !bench.font.IsLoadingFaces());

    AsyncBench toggled;
    REQUIRE(toggled.Build(false));
    toggled.font.SetAsyncFaceLoading(true);
    REQUIRE(toggled.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(label.IsTextPending());
    toggled.gate.CompleteAll();
    toggled.font.SetAsyncFaceLoading(false);
    REQUIRE(toggled.shaper->ShapeStyled(label, "H", AsyncStyle));
    CHECK(!label.IsTextPending() && toggled.gate.begun == 1);
    CHECK(toggled.font.BeginFrame() && !toggled.font.IsLoadingFaces());
}

} // namespace rocks::ui::font_text_async_tests
