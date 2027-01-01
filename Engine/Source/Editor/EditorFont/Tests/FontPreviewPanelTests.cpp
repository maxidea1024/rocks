#include "../Private/EditedFontFiles.h"
#include "../Private/EditedFontSource.h"
#include "../Private/CompositeFontEdits.h"
#include "../Private/FontEditorPreferences.h"
#include "../Private/FontMetricLabel.h"
#include "../Private/FontPreviewPanel.h"
#include "../Private/FontPreviewSurface.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// Font 창의 미리보기다(Docs/Design/Font 17.8절): entry마다 자기 face로만 그리는 한 줄이고, 저장하지
// 않은 편집이 바로 보인다. 그릴 수 없는 줄은 까닭을 보인다. metric 표시는 그린 글자에서 잰다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_preview_panel_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontMetricKind;
using editor::FontMetricShape;
using editor::FontPreviewColor;
using editor::FontPreviewPanel;
using font_face_test::ShellText;
using font_face_test::ShowsText;
using font_test::FontBench;

namespace {

struct PreviewBench {
    PreviewBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), text(env.allocator), source(env.allocator),
          files(env.allocator), app(env.allocator),
          edits(env.allocator, {.document = font.document,
                                .commands = &font.faces.commands,
                                .packages = &font.Packages(),
                                .font = font.font}) {
        app.SetClock(clock.Function());
        ready = font.ready && text.ready && Show(&text.font);
    }

    ~PreviewBench() noexcept {
        if (panel) {
            panel->Release();
        }

        app.SetRoot({});
        app.Shutdown();
    }

    bool Show(ui::FontText* shell) noexcept {
        Allocator& allocator = font.faces.allocator;
        auto made = SharedPtr<FontPreviewPanel>::TryMake(allocator, allocator, font.faces.shaper);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!made || !root) {
            return false;
        }

        panel = Move(made.Value());
        if (!panel->Initialize({.document = font.document,
                                .font = font.font,
                                .packages = &font.Packages(),
                                .text = shell,
                                .source = &source,
                                .files = &files,
                                .preferences = &preferences}) ||
            !root.Value()->TryAddChild(SharedPtr<ui::Element>(panel))) {
            return false;
        }

        app.SetRoot(SharedPtr<ui::Element>(root.Value()));
        Frames();
        return true;
    }

    void Frames() noexcept {
        for (int frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            (void)text.font.BeginFrame();
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root({800, 400}, {}), 1));
        }
    }

    void Changed() noexcept {
        panel->Invalidate();
        Frames();
    }

    FontBench font;
    // 소스보다 나중에 부순다.
    ShellText text;
    editor::EditedFontSource source;
    editor::EditedFontFiles files;
    editor::FontEditorPreferences preferences;
    ui::ManualClock clock;
    ui::Application app;
    editor::CompositeFontEdits edits;
    SharedPtr<FontPreviewPanel> panel;
    bool ready = false;
};

} // namespace

TEST(FontPreviewPanel_RowsFollowEntries) {
    AssetEnv env;
    PreviewBench at(env, "font-preview-rows", "font-preview-rows-engine");
    REQUIRE(at.ready);
    FontPreviewPanel& panel = *at.panel;
    REQUIRE(panel.RowCount() == 1 && panel.Problem().IsEmpty());
    CHECK(panel.RowProblem(0).IsEmpty() && panel.RowName(0)->GetText() == "Default" &&
          !panel.RowSample(0)->ShapedGlyphs().IsEmpty());

    // face가 없는 entry는 까닭을 보인다. face를 넣으면 저장하지 않아도 그린다.
    const auto added = at.edits.AddEntry({});
    REQUIRE(added);
    at.Changed();
    REQUIRE(panel.RowCount() == 2);
    CHECK(!panel.RowProblem(1).IsEmpty() &&
          panel.RowSample(1)->GetVisibility() == ui::Visibility::Collapsed &&
          panel.RowSample(1)->ShapedGlyphs().IsEmpty());
    editor::TypefaceEntryRef entry{.index = 1, .seen = at.font.View().families[0].entries[1]};
    REQUIRE(at.edits.SetEntryFace(entry, at.font.faces.face));
    at.Changed();
    CHECK(panel.RowProblem(1).IsEmpty() &&
          panel.RowSample(1)->GetVisibility() == ui::Visibility::Visible &&
          panel.RowSample(1)->ShapedGlyphs().Size() == panel.RowSample(0)->ShapedGlyphs().Size());

    // 없는 하위 face다.
    entry.seen.face = at.font.faces.face;
    REQUIRE(at.edits.SetEntrySubFace(entry, 7));
    at.Changed();
    CHECK(!panel.RowProblem(1).IsEmpty() && panel.RowProblem(0).IsEmpty());
    REQUIRE(at.font.Undo());

    // 이름만 고치면 글꼴은 그대로다.
    at.Changed();
    const uint64 revision = at.source.Revision();
    REQUIRE(at.edits.RenameEntry(entry, "Bold"));
    at.Changed();
    CHECK(panel.RowName(1)->GetText() == "Bold" && at.source.Revision() == revision);

    // entry가 모두 없어지면 줄 대신 까닭이다.
    REQUIRE(at.edits.RemoveEntry({.index = 1, .seen = at.font.View().families[0].entries[1]}));
    REQUIRE(at.edits.RemoveEntry({.index = 0, .seen = at.font.View().families[0].entries[0]}));
    at.Changed();
    CHECK(panel.RowCount() == 0 && !panel.Problem().IsEmpty());
    // 소스의 줄은 FontText가 글꼴을 놓을 때 없어진다.
    at.text.font.ReleaseUnusedFonts();
    CHECK(at.source.RowCount() == 0);
}

// 다른 창에서 고친 FontFace도 보인다.
TEST(FontPreviewPanel_ShowsFaceEdits) {
    AssetEnv env;
    PreviewBench at(env, "font-preview-face", "font-preview-face-engine");
    REQUIRE(at.ready);
    const uint64 revision = at.source.Revision();
    REQUIRE(at.font.faces.SetBool("distanceField.enabled", true));
    at.Changed();
    CHECK(at.source.Revision() != revision && at.panel->RowProblem(0).IsEmpty());
}

TEST(FontPreviewPanel_TextScaleAndMetrics) {
    AssetEnv env;
    PreviewBench at(env, "font-preview-metrics", "font-preview-metrics-engine");
    REQUIRE(at.ready);
    FontPreviewPanel& panel = *at.panel;
    panel.SetPreviewText("A b");
    at.Frames();
    const editor::FontMetricLabel& sample = *panel.RowSample(0);
    CHECK(sample.GetText() == "A b");
    const float small = sample.GetGeometry().size.x;
    panel.SetPreviewScale(100.0f);
    at.Frames();
    CHECK(panel.PreviewScale() == editor::MaxFontPreviewScale &&
          sample.GetGeometry().size.x > small * 8.0f);
    panel.SetPreviewScale(0.0f);
    CHECK(panel.PreviewScale() == editor::MinFontPreviewScale);

    CHECK(!panel.DrawsMetrics() && panel.MetricKey()->GetVisibility() == ui::Visibility::Collapsed);
    panel.SetDrawsMetrics(true);
    at.Changed();
    CHECK(sample.DrawsMetrics() && panel.MetricKey()->GetVisibility() != ui::Visibility::Collapsed);
    Array<FontMetricShape> shapes(env.allocator);
    REQUIRE(sample.CollectMetrics(shapes));
    usize counts[4] = {};
    Box2<float> line{};
    float baseline = 0.0f;
    for (const FontMetricShape& shape : shapes) {
        ++counts[static_cast<usize>(shape.kind)];
        if (shape.kind == FontMetricKind::Line) {
            line = shape.box;
        } else if (shape.kind == FontMetricKind::Baseline) {
            baseline = shape.box.min.y;
            CHECK(shape.box.min.y == shape.box.max.y);
        }
    }

    // 빈칸은 그릴 것이 없다.
    CHECK(counts[static_cast<usize>(FontMetricKind::Glyph)] == 2 &&
          counts[static_cast<usize>(FontMetricKind::Baseline)] == 1 &&
          counts[static_cast<usize>(FontMetricKind::Line)] == 1);
    CHECK(baseline > line.min.y && baseline < line.max.y);
    for (const FontMetricShape& shape : shapes) {
        // A와 b는 기준선 위에 서고 줄 안에 든다.
        if (shape.kind == FontMetricKind::Glyph) {
            CHECK(shape.box.min.y >= line.min.y && shape.box.max.y <= baseline + 1.5f &&
                  shape.box.max.y >= baseline - 1.5f);
        }
    }
}

// 색은 사용자 설정이고, 팝업에서 고르면 바탕이 바로 따른다.
TEST(FontPreviewPanel_PicksColors) {
    AssetEnv env;
    PreviewBench at(env, "font-preview-colors", "font-preview-colors-engine");
    REQUIRE(at.ready);
    FontPreviewPanel& panel = *at.panel;
    CHECK(panel.Surface()->Background() == LinearColor(0, 0, 0, 1) &&
          panel.Surface()->Foreground() == LinearColor(1, 1, 1, 1));
    CHECK(panel.ColorPopup().Picker() == nullptr);
    panel.OpenColorPicker(FontPreviewColor::Background);
    at.Frames();
    REQUIRE(panel.ColorPopup().Picker() != nullptr);
    REQUIRE(at.preferences.SetColor(FontPreviewColor::Background, LinearColor(1, 0, 0, 1)));
    at.Frames();
    CHECK(panel.Surface()->Background() == LinearColor(1, 0, 0, 1) &&
          panel.Surface()->Foreground() == LinearColor(1, 1, 1, 1));
    panel.Release();
    CHECK(panel.ColorPopup().Picker() == nullptr && at.source.AttachedWindows() == 0);
}

// 셸 밖이면 안내 글이다.
TEST(FontPreviewPanel_WithoutShellText) {
    AssetEnv env;
    PreviewBench at(env, "font-preview-plain", "font-preview-plain-engine");
    REQUIRE(at.ready);
    at.panel->Release();
    REQUIRE(at.Show(nullptr));
    CHECK(at.panel->RowCount() == 0 && !at.panel->Problem().IsEmpty() &&
          at.source.AttachedWindows() == 0);
}

} // namespace font_preview_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
