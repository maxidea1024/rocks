#include "FontBakeTestSupport.h"

#include <Base/Compiler.h>
#include <EditorFont/FontEditorIds.h>
#include <TestSupport/Test.h>

// 종류 바꾸기와 다시 굽기다(Docs/Design/Font 17.6절): 잃는 것이 있으면 먼저 묻고, 취소하면 아무것도
// 바뀌지 않으며, 바꾸기와 굽기는 실행 취소 하나다. 구울 수 없는 설정이면 Bake가 꺼진다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_baking_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontBakeDialog;
using font_test::BakeOptions;
using font_test::BakingBench;

namespace {

// 첫 페이지의 알파 하나를 고친다.
bool EditFirstPage(BakingBench& bench) noexcept {
    font_test::PrebakedBench& baked = bench.at.baked;
    const Array<editor::FontPageView>& pages = baked.Pages();
    Array<editor::FontPageUpdate> updates(baked.font.faces.allocator);
    editor::FontPageUpdate update(baked.font.faces.allocator);
    update.pixels =
        pages.IsEmpty() ? Array<uint8>(baked.font.faces.allocator) : baked.Pixels(pages[0]);
    if (update.pixels.Size() < 4) {
        return false;
    }

    update.pixels[3] = static_cast<uint8>(update.pixels[3] ^ 0x55);
    return updates.TryPushBack(Move(update)) &&
           editor::UpdateFontPages(bench.at.Editing().History(), baked.font.Packages(),
                                   pages.View(), Move(updates));
}

// 글꼴의 임포트 기록에 있는 높이다. 읽지 못하면 -1이다.
int32 RecordedHeight(BakingBench& bench, AssetEnv& env) noexcept {
    const auto record = font_test::RecordOf(bench.at.baked.font);
    editor::FontBakeDocument settings(env.allocator);
    return record && settings.Start(env.types, record.Value().options.View())
               ? BakeOptions(settings).height
               : -1;
}

} // namespace

TEST(FontBaking_SwitchesToOnDemand) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-demand", "font-baking-demand-engine");
    REQUIRE(bench.ready && bench.at.baked.IsPrebaked());
    font_test::FontBench& font = bench.at.baked.font;
    const usize undoCount = font.History().UndoCount();
    // 지금 종류를 고르면 묻지 않는다.
    bench.at.window->RequestType(FontCacheType::Prebaked);
    CHECK(!bench.Asks() && !bench.Baking().IsAsking());

    bench.at.window->RequestType(FontCacheType::OnDemand);
    REQUIRE(bench.Asks() && bench.Baking().IsAsking());
    // 묻는 동안에는 다른 일을 시작하지 않는다.
    CHECK(!bench.at.window->CanReimport() && !bench.at.window->CanBake());
    bench.at.window->RequestType(FontCacheType::OnDemand);
    CHECK(bench.modals->opens == 1);
    REQUIRE(bench.Answer(1));
    CHECK(bench.at.baked.IsPrebaked() && font.History().UndoCount() == undoCount &&
          bench.at.window->CanBake());

    bench.at.window->RequestType(FontCacheType::OnDemand);
    REQUIRE(bench.Answer(0));
    CHECK(!bench.at.baked.IsPrebaked() && font.UndoTitle() == editor::FontTypeEditTitle &&
          font.History().UndoCount() == undoCount + 1 && bench.at.service.rebuilds > 0 &&
          bench.at.service.errors == 0);
    REQUIRE(font.Undo());
    CHECK(bench.at.baked.IsPrebaked());
}

TEST(FontBaking_SwitchesToPrebaked) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-prebaked", "font-baking-prebaked-engine");
    REQUIRE(bench.ready);
    font_test::FontBench& font = bench.at.baked.font;
    REQUIRE(editor::MakeFontOnDemand(*font.document, font.faces.commands, font.font) &&
            bench.Rebuild());
    const usize undoCount = font.History().UndoCount();
    // 앞에서 구운 설정으로 시작한다. 물음과 창 어디에서 취소해도 그대로다.
    bench.at.window->RequestType(FontCacheType::Prebaked);
    REQUIRE(bench.Answer(1));
    CHECK(!bench.Baking().IsAsking() && bench.modals->open == 0);
    bench.at.window->RequestType(FontCacheType::Prebaked);
    REQUIRE(bench.Answer(0) && bench.Baking().Dialog() && bench.Dialog().IsOpen());
    CHECK(BakeOptions(*bench.Dialog().Settings()).height == 20 && bench.CanPressBake() &&
          bench.Dialog().Shown().IsEmpty());
    REQUIRE(
        font_test::SetBakeInteger(*bench.Dialog().Settings(), env.allocator, "options.height", 28));
    REQUIRE(bench.Press(FontBakeDialog::CancelButton));
    CHECK(!bench.at.baked.IsPrebaked() && bench.reimport.imports == 0 &&
          font.History().UndoCount() == undoCount && !bench.Baking().IsAsking());

    bench.at.window->RequestType(FontCacheType::Prebaked);
    REQUIRE(bench.Answer(0) && bench.Dialog().IsOpen());
    // 취소한 설정은 남지 않는다.
    CHECK(BakeOptions(*bench.Dialog().Settings()).height == 20);
    REQUIRE(
        font_test::SetBakeInteger(*bench.Dialog().Settings(), env.allocator, "options.height", 28));
    REQUIRE(bench.Press(FontBakeDialog::BakeButton));
    CHECK(bench.reimport.imports == 1 && bench.reimport.last == ErrorCode::None &&
          bench.reimport.lastSource.IsEmpty());
    CHECK(bench.at.baked.IsPrebaked() && !bench.at.baked.Pages().IsEmpty() &&
          RecordedHeight(bench, env) == 28);
    // 묻고 굽는 일 전체가 실행 취소 하나다.
    CHECK(font.UndoTitle() == editor::FontTypeEditTitle &&
          font.History().UndoCount() == undoCount + 1);
    REQUIRE(font.Undo());
    CHECK(!bench.at.baked.IsPrebaked() && RecordedHeight(bench, env) == 20);
}

TEST(FontBaking_AsksBeforeReplacingEditedPages) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-reimport", "font-baking-reimport-engine");
    REQUIRE(bench.ready && bench.at.window->CanReimport());
    bench.at.window->RequestReimport();
    CHECK(bench.reimport.requests == 1 && bench.modals->opens == 0 &&
          bench.reimport.last == ErrorCode::None);

    REQUIRE(EditFirstPage(bench));
    bench.at.Frames();
    REQUIRE(bench.at.Pages().HasEditedPages());
    bench.at.window->RequestReimport();
    REQUIRE(bench.Asks() && bench.Answer(1));
    bench.at.Frames();
    CHECK(bench.reimport.requests == 1 && bench.at.Pages().HasEditedPages());
    bench.at.window->RequestReimport();
    REQUIRE(bench.Answer(0));
    bench.at.Frames();
    CHECK(bench.reimport.requests == 2 && bench.reimport.last == ErrorCode::None &&
          !bench.at.Pages().HasEditedPages());

    bench.reimport.busy = true;
    CHECK(!bench.at.window->CanReimport() && !bench.at.window->CanBake());
    bench.at.window->RequestReimport();
    bench.at.window->RequestBake();
    CHECK(bench.reimport.requests == 2 && bench.modals->open == 0);
}

// 닫힌 탭의 패널은 갱신되지 않는다. 묻기와 명령의 켜짐은 글꼴에서 바로 읽는다.
TEST(FontBaking_SeesPagesWithTheTabClosed) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-closed-tab", "font-baking-closed-tab-engine");
    REQUIRE(bench.ready);
    REQUIRE(bench.at.window->Docks()->CloseTab(editor::FontEditorTexturePagesTab));
    bench.at.Frames();
    REQUIRE(EditFirstPage(bench));
    bench.at.Frames();
    CHECK(!bench.at.Pages().HasEditedPages());
    bench.at.window->RequestReimport();
    REQUIRE(bench.Asks() && bench.Answer(1));
    CHECK(bench.reimport.requests == 0);
    bench.at.window->RequestBake();
    REQUIRE(bench.Baking().Dialog() && bench.Dialog().IsOpen());
    CHECK(!bench.Dialog().Shown().IsEmpty() && !bench.Dialog().Shown().hasError);
    REQUIRE(bench.Press(FontBakeDialog::CancelButton));

    // 탭을 닫은 배치로 다시 연 창이다. 패널은 한 번도 읽지 않았다.
    bench.at.window->Release();
    REQUIRE(bench.at.Build() &&
            bench.at.window->Docks()->CloseTab(editor::FontEditorTexturePagesTab));
    REQUIRE(bench.at.Show());
    CHECK(bench.at.Pages().Pages().IsEmpty());
    CHECK(bench.at.window->CanUpdateAllPages() && bench.at.window->CanExportAllPages());
}

// 파일을 고르는 창을 열지 못하면 까닭을 보인다. 앞에서 고른 파일로는 구울 수 있다.
TEST(FontBaking_ShowsWhyTheFileCouldNotBeChosen) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-browse", "font-baking-browse-engine");
    REQUIRE(bench.ready);
    bench.at.window->RequestBake();
    REQUIRE(bench.Baking().Dialog() && bench.Dialog().IsOpen());
    CHECK(bench.Dialog().Shown().IsEmpty() && bench.CanPressBake());
    // 시스템 대화상자가 없는 앱이다.
    bench.Dialog().Browse();
    CHECK(bench.Dialog().Shown().hasError && bench.CanPressBake());

    const String file = bench.at.baked.font.faces.scene.SourcePath("Title.ttf");
    REQUIRE(bench.Dialog().SetFontFile(file.View()));
    CHECK(bench.Dialog().Shown().IsEmpty() && bench.CanPressBake());
}

TEST(FontBaking_BakesOnlyUsableSettings) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-settings", "font-baking-settings-engine");
    REQUIRE(bench.ready && EditFirstPage(bench));
    bench.at.Frames();
    bench.at.window->RequestBake();
    REQUIRE(bench.Baking().Dialog() && bench.Dialog().IsOpen());
    editor::FontBakeDocument& settings = *bench.Dialog().Settings();
    // 손질한 페이지가 있으면 사라진다고 알린다. 굽는 데는 지장이 없다.
    CHECK(bench.CanPressBake() && !bench.Dialog().Shown().IsEmpty() &&
          !bench.Dialog().Shown().hasError);
    REQUIRE(font_test::SetBakeBool(settings, env.allocator, "options.distanceFieldAlpha", true) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.distanceFieldScale", 64) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.height", 1024));
    CHECK(!bench.CanPressBake() && bench.Dialog().Shown().hasError);
    CHECK(!bench.Press(FontBakeDialog::BakeButton) && bench.Dialog().IsOpen());
    REQUIRE(font_test::SetBakeBool(settings, env.allocator, "options.distanceFieldAlpha", false) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.height", 30));
    CHECK(bench.CanPressBake() && !bench.Dialog().Shown().hasError);
    REQUIRE(bench.Press(FontBakeDialog::BakeButton));
    CHECK(bench.reimport.imports == 1 && bench.reimport.last == ErrorCode::None &&
          RecordedHeight(bench, env) == 30 && bench.at.baked.IsPrebaked());
    // 종류를 바꾼 것이 아니다.
    CHECK(bench.at.baked.font.UndoTitle() != editor::FontTypeEditTitle);
}

TEST(FontBaking_NeedsAFontFile) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-file", "font-baking-file-engine");
    REQUIRE(bench.ready);
    font_test::FontBench& font = bench.at.baked.font;
    bench.reimport.sourceExists = false;
    bench.at.window->RequestBake();
    REQUIRE(bench.Baking().Dialog() && bench.Dialog().IsOpen());
    CHECK(!bench.CanPressBake() && bench.Dialog().Shown().hasError &&
          !bench.Dialog().FontFile().IsEmpty());

    REQUIRE(font.faces.Put(font_import_test::OpenTypePath, "Other.otf"));
    const String file = font.faces.scene.SourcePath("Other.otf");
    REQUIRE(bench.Dialog().SetFontFile(file.View()));
    CHECK(bench.CanPressBake() && bench.Dialog().Shown().IsEmpty() &&
          bench.Dialog().FontFile() == file.View());
    REQUIRE(bench.Press(FontBakeDialog::BakeButton));
    CHECK(bench.reimport.lastSource.View() == file.View() &&
          bench.reimport.last == ErrorCode::None);
    const auto record = font_test::RecordOf(font);
    REQUIRE(record && record.Value().sources.Size() == 1);
    CHECK(record.Value().sources[0].relativePath.View().EndsWith("Other.otf"));
}

// 창을 놓으면 열린 물음과 설정 창이 닫히고, 뒤늦은 답은 아무 일도 하지 않는다.
TEST(FontBaking_ReleaseClosesDialogs) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-release", "font-baking-release-engine");
    REQUIRE(bench.ready);
    bench.at.window->RequestType(FontCacheType::OnDemand);
    REQUIRE(bench.Asks());
    bench.at.window->Release();
    CHECK(bench.modals->open == 0 && bench.at.baked.IsPrebaked());
    bench.modals->Flush();

    REQUIRE(bench.Rebuild());
    bench.at.window->RequestBake();
    REQUIRE(bench.Baking().Dialog() && bench.Dialog().IsOpen());
    const SharedPtr<FontBakeDialog> dialog = bench.Baking().Dialog();
    bench.at.window->Release();
    CHECK(bench.modals->open == 0 && !dialog->IsOpen() && dialog->Settings() == nullptr &&
          bench.reimport.imports == 0);
    CHECK(!bench.at.window->CanBake() && !bench.at.window->CanReimport());
}

TEST(FontBaking_CommandsFollowTheType) {
    AssetEnv env;
    BakingBench bench(env, "font-baking-commands", "font-baking-commands-engine");
    REQUIRE(bench.ready);
    const Guid always[] = {editor::FontReimportCommand, editor::FontBakeSettingsCommand,
                           editor::FontUpdateAllPagesCommand, editor::FontExportAllPagesCommand};
    const Guid chosen[] = {editor::FontUpdatePageCommand, editor::FontExportPageCommand};
    const ui::CommandList* commands = bench.at.window->Commands().Get();
    for (const Guid id : always) {
        CHECK(commands->IsVisible(id) && commands->IsEnabled(id));
    }

    for (const Guid id : chosen) {
        CHECK(commands->IsVisible(id) && !commands->IsEnabled(id));
    }

    REQUIRE(bench.at.Pages().Choose(0));
    bench.at.Frames();
    for (const Guid id : chosen) {
        CHECK(commands->IsEnabled(id));
    }

    // On Demand 글꼴의 창에는 보이지 않고 실행되지도 않는다.
    font_test::FontBench& font = bench.at.baked.font;
    REQUIRE(editor::MakeFontOnDemand(*font.document, font.faces.commands, font.font) &&
            bench.Rebuild());
    commands = bench.at.window->Commands().Get();
    for (const Guid id : always) {
        CHECK(!commands->IsVisible(id) && !commands->IsEnabled(id));
    }

    CHECK(commands->IsVisible(editor::FontBackgroundColorCommand) &&
          commands->IsEnabled(editor::FontBackgroundColorCommand));
}

} // namespace font_baking_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
