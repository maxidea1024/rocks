#include "../Private/EditedFontFiles.h"
#include "../Private/EditedFontSource.h"
#include "../Private/FontFacePreviewPanel.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextLabel.h>

// FontFace 미리보기 탭이다(Docs/Design/Font 17.8절): 거리장을 켠 face는 방식마다 한 줄이고, 고친
// 값이 줄에 바로 나타난다. 쓸 수 없으면 한 줄이나 까닭을 보인다. 놓으면 글꼴이 남지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_preview_panel_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontFacePreviewPanel;
using editor::FontFacePreviewRow;
using editor::FontFacePreviewRowBit;
using font_face_test::FontFaceBench;
using font_face_test::ShellText;
using font_face_test::ShowsText;

namespace {

constexpr uint32 ReferenceOnly = FontFacePreviewRowBit(FontFacePreviewRow::Reference);

struct PanelBench {
    PanelBench(AssetEnv& env, const char* projectTag, const char* engineTag,
               const char* fontPath = font_import_test::RobotoPath,
               StringView name = "Title.ttf") noexcept
        : bench(env, projectTag, engineTag), text(env.allocator), source(env.allocator),
          files(env.allocator) {
        ready = bench.ready && text.ready && bench.OpenTitle(fontPath, name) && Show(&text.font);
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Release();
        }
    }

    // 창을 새로 연다.
    bool Show(ui::FontText* font) noexcept {
        auto made = SharedPtr<FontFacePreviewPanel>::TryMake(
            bench.allocator, bench.allocator, bench.shaper,
            editor::FontFacePreviewPanelArgs{.document = bench.document,
                                             .face = bench.face,
                                             .asset = bench.asset,
                                             .packages = &bench.Packages(),
                                             .text = font,
                                             .source = &source,
                                             .files = &files});
        if (!made) {
            return false;
        }

        panel = Move(made.Value());
        if (!panel->Initialize()) {
            return false;
        }

        Frame();
        return true;
    }

    // 프레임 하나를 돈다: 바뀐 글꼴을 글자에 반영하고 줄을 맞춘다.
    void Frame() noexcept {
        (void)text.font.BeginFrame();
        panel->Refresh();
    }

    // 줄의 글자를 그리는 face다. 없으면 null이다.
    const text::FontFaceDesc* RowFace(FontFacePreviewRow row) const noexcept {
        const ui::UiFontState state = source.Find(panel->RowFont(row));
        return state.status == ui::UiAssetStatus::Ready && state.spec != nullptr
                   ? &state.spec->defaultTypeface[0].face
                   : nullptr;
    }

    FontFaceBench bench;
    // 소스보다 나중에 부순다.
    ShellText text;
    editor::EditedFontSource source;
    editor::EditedFontFiles files;
    SharedPtr<FontFacePreviewPanel> panel;
    bool ready = false;
};

} // namespace

// 거리장이 꺼진 face는 글 한 줄이다. 켜면 근사를 뺀 일곱 줄이고, 되돌리면 다시 한 줄이다.
TEST(FontFacePreviewPanel_RowsFollowTheFace) {
    AssetEnv env;
    PanelBench at(env, "font-panel-rows", "font-panel-rows-engine");
    REQUIRE(at.ready);
    FontFacePreviewPanel& panel = *at.panel;
    CHECK(panel.ShownRows() == ReferenceOnly && !panel.CanChooseRows() &&
          !panel.ShowsProjectNote() && panel.Problem().IsEmpty());
    const ui::TextLabel* const reference = panel.RowSample(FontFacePreviewRow::Reference);
    REQUIRE(reference != nullptr);
    CHECK(reference->GetText() == "The quick brown fox jumps over the lazy dog");
    CHECK(reference->GetVisibility() == ui::Visibility::Visible &&
          panel.RowName(FontFacePreviewRow::Reference)->GetVisibility() ==
              ui::Visibility::Collapsed);

    REQUIRE(at.bench.SetBool("distanceField.enabled", true));
    at.Frame();
    CHECK(panel.ShownRows() == editor::InitialFontFacePreviewRows && panel.CanChooseRows());
    for (usize index = 0; index < editor::FontFacePreviewRowCount; ++index) {
        const auto row = static_cast<FontFacePreviewRow>(index);
        const text::FontFaceDesc* const face = at.RowFace(row);
        if ((panel.ShownRows() & FontFacePreviewRowBit(row)) == 0) {
            CHECK(face == nullptr && panel.RowSample(row) == nullptr);
            continue;
        }

        REQUIRE(face != nullptr && panel.RowSample(row) != nullptr);
        CHECK(face->distanceField.isFixed &&
              face->distanceField.fixedRaster ==
                  editor::FontFacePreviewRaster(row, face->distanceField));
        CHECK(panel.RowSample(row)->GetText() == reference->GetText() &&
              panel.RowName(row)->GetVisibility() == ui::Visibility::Visible);
    }

    // 해상도를 고치면 그 줄만 바뀐다.
    REQUIRE(at.bench.SetUnsigned("distanceField.msdfPpem.medium", 44));
    at.Frame();
    REQUIRE(at.RowFace(FontFacePreviewRow::MsdfMedium) != nullptr);
    CHECK(at.RowFace(FontFacePreviewRow::MsdfMedium)->distanceField.fixedRaster.distanceFieldPpem ==
          44);
    CHECK(panel.RowName(FontFacePreviewRow::MsdfMedium)->GetText() == "MSDF Medium (44 px/em)");

    REQUIRE(at.bench.Undo() && at.bench.Undo());
    at.Frame();
    CHECK(panel.ShownRows() == ReferenceOnly && !panel.CanChooseRows());
    CHECK(panel.RowSample(FontFacePreviewRow::MsdfMedium)->GetVisibility() ==
          ui::Visibility::Collapsed);
}

TEST(FontFacePreviewPanel_ChoosesRows) {
    AssetEnv env;
    PanelBench at(env, "font-panel-choose", "font-panel-choose-engine");
    REQUIRE(at.ready && at.bench.SetBool("distanceField.enabled", true));
    at.Frame();
    FontFacePreviewPanel& panel = *at.panel;
    panel.ToggleRow(FontFacePreviewRow::ApproximateSdfMedium);
    panel.ToggleRow(FontFacePreviewRow::Reference);
    at.Frame();
    const uint32 expected = (editor::InitialFontFacePreviewRows & ~ReferenceOnly) |
                            FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfMedium);
    CHECK(panel.ChosenRows() == expected && panel.ShownRows() == expected);
    REQUIRE(at.RowFace(FontFacePreviewRow::ApproximateSdfMedium) != nullptr);
    CHECK(at.RowFace(FontFacePreviewRow::ApproximateSdfMedium)->distanceField.fixedRaster.mode ==
          text::FontRasterMode::SdfApproximation);

    // 거리장을 끄면 뺀 Reference라도 한 줄은 보인다. 고른 것은 기억한다.
    REQUIRE(at.bench.Undo());
    at.Frame();
    CHECK(panel.ShownRows() == ReferenceOnly && panel.ChosenRows() == expected);
}

// 프로젝트가 거리장을 끄면 비트맵 한 줄과 안내다.
TEST(FontFacePreviewPanel_ProjectSetting) {
    AssetEnv env;
    PanelBench at(env, "font-panel-project", "font-panel-project-engine");
    REQUIRE(at.ready && at.bench.SetBool("distanceField.enabled", true));
    at.text.font.SetRasterPolicy({.enabled = false});
    at.Frame();
    FontFacePreviewPanel& panel = *at.panel;
    CHECK(panel.ShownRows() == ReferenceOnly && panel.ShowsProjectNote() && !panel.CanChooseRows());
    at.text.font.SetRasterPolicy({.enabled = true});
    at.Frame();
    CHECK(panel.ShownRows() == editor::InitialFontFacePreviewRows && !panel.ShowsProjectNote());
}

// 비트맵뿐인 글꼴은 켜도 한 줄이다(프로젝트 설정 탓이 아니므로 안내도 없다).
TEST(FontFacePreviewPanel_BitmapOnlyFont) {
    AssetEnv env;
    PanelBench at(env, "font-panel-bitmap", "font-panel-bitmap-engine", font_import_test::EmojiPath,
                  "Title.ttf");
    REQUIRE(at.ready && at.bench.SetBool("distanceField.enabled", true));
    at.Frame();
    CHECK(at.panel->ShownRows() == ReferenceOnly && !at.panel->ShowsProjectNote() &&
          !at.panel->CanChooseRows());
    at.text.font.SetRasterPolicy({.enabled = false});
    at.Frame();
    CHECK(!at.panel->ShowsProjectNote() && at.panel->Problem().IsEmpty());
}

TEST(FontFacePreviewPanel_TextAndSize) {
    AssetEnv env;
    PanelBench at(env, "font-panel-text", "font-panel-text-engine");
    REQUIRE(at.ready);
    FontFacePreviewPanel& panel = *at.panel;
    CHECK(panel.PreviewSize() == editor::InitialFontFacePreviewSize);
    const ui::TextLabel* const sample = panel.RowSample(FontFacePreviewRow::Reference);
    REQUIRE(sample != nullptr);
    panel.SetPreviewText("Hi");
    CHECK(sample->GetText() == "Hi" && sample->ShapedGlyphs().Size() == 2);
    panel.SetPreviewSize(editor::MaxFontFacePreviewSize + 1);
    CHECK(panel.PreviewSize() == editor::MaxFontFacePreviewSize);
    panel.SetPreviewSize(0);
    CHECK(panel.PreviewSize() == editor::MinFontFacePreviewSize);
    // 빈 글도 받는다.
    panel.SetPreviewText("");
    CHECK(sample->GetText().IsEmpty());
    // 다시 맞춰도 고친 글이 남는다.
    panel.SetPreviewText("Kept");
    at.Frame();
    CHECK(sample->GetText() == "Kept");
}

// 파일의 하위 face를 고르고, face가 적은 파일로 바꾸면 있는 번호로 돌아온다.
TEST(FontFacePreviewPanel_SubFaces) {
    AssetEnv env;
    PanelBench at(env, "font-panel-faces", "font-panel-faces-engine",
                  font_import_test::CollectionPath, "Title.ttc");
    REQUIRE(at.ready);
    FontFacePreviewPanel& panel = *at.panel;
    CHECK(panel.SubFace() == 0);
    panel.SelectSubFace(1);
    at.Frame();
    REQUIRE(at.RowFace(FontFacePreviewRow::Reference) != nullptr);
    CHECK(panel.SubFace() == 1 && at.RowFace(FontFacePreviewRow::Reference)->subFaceIndex == 1);
    panel.SelectSubFace(9);
    at.Frame();
    CHECK(panel.SubFace() == 1);

    REQUIRE(at.bench.Reimport(font_import_test::OpenTypePath, "Other.otf"));
    at.Frame();
    REQUIRE(at.RowFace(FontFacePreviewRow::Reference) != nullptr);
    CHECK(panel.SubFace() == 0 && at.RowFace(FontFacePreviewRow::Reference)->subFaceIndex == 0 &&
          panel.Problem().IsEmpty());
}

// 글자 경로가 받지 않는 설정이면 그 까닭을 보이고, 고치면 돌아온다.
TEST(FontFacePreviewPanel_InvalidSetting) {
    AssetEnv env;
    PanelBench at(env, "font-panel-invalid", "font-panel-invalid-engine");
    REQUIRE(at.ready);
    // 편집 명령은 필드의 범위로 막으므로, 손으로 고친 파일처럼 값을 바로 둔다.
    auto* const face = asset_test::Pointer<FontFace>(at.bench.Registry(), at.bench.face);
    REQUIRE(face != nullptr);
    face->ascentOverride = 101;
    at.Frame();
    CHECK(at.panel->ShownRows() == 0 && !at.panel->CanChooseRows());
    CHECK(ShowsText(at.panel->Problem(), "The ascent override must be between -100 and 100."));
    face->ascentOverride = 0;
    at.Frame();
    CHECK(at.panel->ShownRows() == ReferenceOnly && at.panel->Problem().IsEmpty());
}

// 셸 밖이면 안내만 보인다.
TEST(FontFacePreviewPanel_WithoutShellText) {
    AssetEnv env;
    PanelBench at(env, "font-panel-plain", "font-panel-plain-engine");
    REQUIRE(at.ready);
    at.panel->Release();
    REQUIRE(at.Show(nullptr));
    CHECK(at.panel->ShownRows() == 0 &&
          ShowsText(at.panel->Problem(), "The preview is not available here."));
    CHECK(at.source.AttachedWindows() == 0);
}

// 창 여럿이 소스 하나를 나눠 쓰고, 놓으면 글꼴이 남지 않는다.
TEST(FontFacePreviewPanel_ReleaseLeavesNothing) {
    AssetEnv env;
    PanelBench at(env, "font-panel-release", "font-panel-release-engine");
    REQUIRE(at.ready && at.bench.SetBool("distanceField.enabled", true));
    at.Frame();
    CHECK(at.panel->Initialize().Error() == ErrorCode::AlreadyExists);
    const SharedPtr<FontFacePreviewPanel> first = at.panel;
    REQUIRE(at.Show(&at.text.font));
    CHECK(at.source.AttachedWindows() == 2);
    const usize both = at.source.RowCount();
    first->Release();
    first->Release();
    CHECK(at.source.AttachedWindows() == 1 && at.source.RowCount() < both);
    // 놓은 창은 문서가 바뀌어도 아무것도 하지 않는다.
    REQUIRE(at.bench.SetInteger("strikeHeightPercent", 40));
    first->Refresh();
    first->SetPreviewText("Late");
    first->SetPreviewSize(40);
    CHECK(first->ShownRows() == 0);
    at.Frame();
    CHECK(at.panel->ShownRows() == editor::InitialFontFacePreviewRows);
    at.panel->Release();
    CHECK(at.source.AttachedWindows() == 0 && at.source.RowCount() == 0);
}

} // namespace font_face_preview_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
