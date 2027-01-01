#include "FontTextTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>

// 한 양식의 글도 글꼴의 기준선을 레이블에 알리고, 빈칸은 글리프를 내지 않는다(Docs/Design/
// UiToolkit/27-RichText.ko.md 27.5절).

namespace rocks::ui {

TEST(UiWindowHost_FontTextTellsTheBaseline) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(fonttexttest::InitializeRoboto(allocator, font));
    constexpr StringView Value = "A b";
    const FontStyle style{.size = 24.0f};
    TextLabel plain(allocator);
    REQUIRE(font.SetText(plain, Value, style));
    CHECK(plain.Baseline() > 0.0f && plain.Baseline() < plain.LineHeight());
    REQUIRE(plain.Layout().Lines().Size() == 1);
    CHECK(plain.Layout().Lines()[0].baseline == plain.Baseline());

    // 빈칸은 폭만 있다.
    REQUIRE(plain.ShapedClusters().Size() == 3);
    CHECK(plain.ShapedClusters()[1].advance > 0.0f && plain.ShapedGlyphs().Size() == 2);
    for (const LabelGlyph& glyph : plain.ShapedGlyphs()) {
        CHECK(glyph.clusterIndex != 1);
    }

    // 여러 양식으로 놓는 길과 기준선, 줄 높이, 글리프 수가 같다.
    const TextShapeRun runs[] = {{.byteEnd = Value.ByteCount(), .font = style}};
    TextLabel mixed(allocator);
    REQUIRE(font.ShapeRuns(mixed, Value, runs, {.defaultFont = style}));
    CHECK(mixed.Baseline() == plain.Baseline() && mixed.LineHeight() == plain.LineHeight() &&
          mixed.ShapedGlyphs().Size() == plain.ShapedGlyphs().Size());
}

} // namespace rocks::ui
