#include "../Private/FontPageDetails.h"
#include "../Private/FontPageTile.h"
#include "../Private/PrebakedTextSample.h"
#include "PrebakedWindowBench.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/CheckBox.h>

// 미리 구운 글꼴의 Font 창이다(Docs/Design/Font 17.4·17.7·17.8절): 탭 넷, 페이지 고르기와 그
// 세부, 손질과 실행 취소를 따르는 텍스처, 구운 글자의 미리보기, 종류가 바뀌면 다시 만들기.
#if ROCKS_WITH_EDITOR_DATA

namespace prebaked_font_window_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontPageView;
using font_test::PrebakedWindowBench;

namespace {

// 첫 페이지의 알파 하나를 고친다.
bool EditFirstPage(PrebakedWindowBench& at) noexcept {
    Allocator& allocator = at.baked.font.faces.allocator;
    const Array<FontPageView>& pages = at.baked.Pages();
    if (pages.IsEmpty()) {
        return false;
    }

    editor::FontPageUpdate update(allocator);
    update.pixels = at.baked.Pixels(pages[0]);
    if (update.pixels.Size() < 4) {
        return false;
    }

    update.pixels[3] = static_cast<uint8>(update.pixels[3] ^ 0x55);
    Array<editor::FontPageUpdate> updates(allocator);
    return updates.TryPushBack(Move(update)) &&
           editor::UpdateFontPages(at.Editing().History(), at.baked.font.Packages(), pages.View(),
                                   Move(updates));
}

// 문서가 닫힌다는 통지 안에서 창을 놓는다(셸이 닫히는 패키지의 창에 하는 일).
struct ReleasesOnClosing final : editor::AssetEditingListener {
    void OnDocumentClosing(editor::AssetDocument&) noexcept override {
        window->Release();
        ++calls;
    }

    editor::FontEditorWindow* window = nullptr;
    int calls = 0;
};

} // namespace

TEST(PrebakedFontWindow_TabsAndSelfCheck) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-tabs", "prebaked-window-tabs-engine");
    REQUIRE(at.ready && at.window->IsPrebaked());
    ui::DockManager& docks = *at.window->Docks();
    CHECK(docks.IsOpen(editor::FontEditorTexturePagesTab) &&
          docks.IsOpen(editor::FontEditorPreviewTab) &&
          docks.IsOpen(editor::FontEditorDetailsTab) &&
          docks.IsOpen(editor::FontEditorPageDetailsTab));
    // 이 종류에 없는 탭은 Window 메뉴에도 나오지 않는다.
    CHECK(!docks.FindTabInfo(editor::FontEditorCompositeFontTab) && !at.window->Panel() &&
          !at.window->Import());
    REQUIRE(at.details.layouts.Size() == 1);
    CHECK(at.details.layouts[0].type == ObjectTypeIdOf<Font>());
    editor::PanelSelfCheckContext context;
    context.drawFrames = Delegate<bool()>::CreateLambda([&at]() noexcept {
        at.Frames();
        return true;
    });
    CHECK(at.window->SelfCheck(context));

    // 놓으면 두 세부와 올린 텍스처가 모두 놓인다.
    const usize live = at.text.renderer.LiveTextures();
    at.window->Release();
    CHECK(at.details.released == 2 && at.source.AttachedWindows() == 0 &&
          at.text.renderer.LiveTextures() < live);
}

TEST(PrebakedFontWindow_PageDetailsFollowTheChoice) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-page", "prebaked-window-page-engine");
    REQUIRE(at.ready && at.Pages().Pages().Size() == 1);
    // 처음에는 고른 페이지가 없다.
    CHECK(!at.Pages().ChosenIndex() && at.window->PageDetails().Document() == nullptr);
    const FontPageView page = at.Pages().Pages()[0];
    REQUIRE(at.Pages().Choose(0));
    at.Frames();
    editor::AssetDocument* const document = at.Editing().FindDocument(page.asset);
    REQUIRE(document != nullptr);
    CHECK(at.window->PageDetails().Document() == document && at.details.document == document &&
          at.details.object == page.texture);

    // 텍스처 편집기의 창이 닫히며 문서를 닫으면 대상을 비우고 다음 프레임에 다시 연다.
    REQUIRE(at.Editing().CloseDocument(*document));
    CHECK(at.window->PageDetails().Document() == nullptr && at.details.document == nullptr);
    at.Frames();
    CHECK(at.window->PageDetails().Document() != nullptr &&
          at.window->PageDetails().Document() == at.Editing().FindDocument(page.asset) &&
          at.details.object == page.texture);

    at.window->Release();
    CHECK(at.window->PageDetails().Document() == nullptr);
    // 놓은 창은 문서 닫기를 듣지 않는다.
    REQUIRE(at.Editing().CloseDocument(*at.Editing().FindDocument(page.asset)));
}

TEST(PrebakedFontWindow_ReleasesInsideTheClosingNotice) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-close", "prebaked-window-close-engine");
    REQUIRE(at.ready && at.Pages().Choose(0));
    at.Frames();
    ReleasesOnClosing closing;
    closing.window = at.window.Get();
    REQUIRE(at.Editing().AddListener(closing));
    editor::AssetDocument* const document = at.Editing().FindDocument(at.Pages().Pages()[0].asset);
    REQUIRE(document != nullptr && at.Editing().CloseDocument(*document));
    at.Editing().RemoveListener(closing);
    CHECK(closing.calls == 1 && at.details.released == 2);
}

TEST(PrebakedFontWindow_FollowsEditedPages) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-edit", "prebaked-window-edit-engine");
    REQUIRE(at.ready);
    editor::FontPagesPanel& pages = at.Pages();
    CHECK(!pages.HasEditedPages() && pages.GeneralIssues().IsEmpty() && pages.Problem().IsEmpty());
    Array<AssetId> companions(env.allocator);
    REQUIRE(at.window->AppendCompanions(companions) && companions.Size() == 1);
    CHECK(companions[0] == pages.Pages()[0].asset);

    const FontPageView before = pages.Pages()[0];
    const usize live = at.text.renderer.LiveTextures();
    REQUIRE(EditFirstPage(at));
    at.Frames();
    CHECK(pages.HasEditedPages() && !(pages.Pages()[0] == before) &&
          at.text.renderer.LiveTextures() == live);
    REQUIRE(at.baked.font.Undo());
    at.Frames();
    CHECK(!pages.HasEditedPages() && pages.Pages()[0] == before &&
          at.text.renderer.LiveTextures() == live);
}

TEST(PrebakedFontWindow_PreviewDrawsBakedCharacters) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-preview", "prebaked-window-preview-engine");
    REQUIRE(at.ready);
    editor::FontPreviewPanel& preview = *at.window->Preview();
    preview.SetPreviewText("AB C");
    at.Frames();
    const editor::PrebakedTextSample* const sample = preview.PrebakedSample();
    REQUIRE(sample != nullptr && preview.RowCount() == 0 && preview.Problem().IsEmpty());
    // 굽지 않은 빈칸은 없는 문자의 칸(U+007F)으로 그린다. 그 칸은 늘 굽는다.
    REQUIRE(sample->Glyphs().Size() == 4);
    const Vec2 size = sample->Glyphs()[0].size;
    CHECK(sample->Glyphs()[0].resource != ui::NoUiTexture &&
          sample->Glyphs()[1].position.x > sample->Glyphs()[0].position.x);
    preview.SetPreviewScale(2.0f);
    at.Frames();
    REQUIRE(sample->Glyphs().Size() == 4);
    CHECK(sample->Glyphs()[0].size.x == size.x * 2.0f &&
          sample->Glyphs()[0].size.y == size.y * 2.0f);
    // On Demand에만 있는 칸이다.
    CHECK(preview.MetricsBox()->GetVisibility() == ui::Visibility::Collapsed);
}

// 종류가 바뀌면 창에 내용을 다시 만들게 한다. 다시 만든 내용은 새 종류의 탭을 갖는다.
TEST(PrebakedFontWindow_RebuildsWhenTheTypeChanges) {
    AssetEnv env;
    PrebakedWindowBench at(env, "prebaked-window-type", "prebaked-window-type-engine");
    REQUIRE(at.ready);
    font_test::FontBench& font = at.baked.font;
    REQUIRE(EditFirstPage(at) && at.service.rebuilds == 0);
    REQUIRE(editor::MakeFontOnDemand(*font.document, font.faces.commands, font.font));
    CHECK(at.service.rebuilds > 0);
    // 바꾼 뒤에도 놓기까지는 그대로 그린다.
    at.Frames();
    at.window->Release();
    REQUIRE(at.Build() && at.Show());
    CHECK(!at.window->IsPrebaked() && at.window->Panel() && !at.window->PagesPanel() &&
          at.window->Docks()->IsOpen(editor::FontEditorCompositeFontTab) &&
          !at.window->Docks()->FindTabInfo(editor::FontEditorTexturePagesTab));
    Array<AssetId> companions(env.allocator);
    CHECK(at.window->AppendCompanions(companions) && companions.IsEmpty());

    const int rebuilds = at.service.rebuilds;
    REQUIRE(font.Undo());
    CHECK(at.service.rebuilds > rebuilds);
}

} // namespace prebaked_font_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
