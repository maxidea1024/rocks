#include "TranslationEditorTestSupport.h"

#include <Base/InitializerList.h>

// 번역 패널의 화면 없는 편집 상태다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙", 10장 "번역
// 패널(LZ18b)"): 처음 언어, 탭 수와 거르기, 정렬, 초안, 저장 결과마다의 초안과 목록, 한꺼번에 저장.
using namespace rocks;

namespace translation_editing_tests_file {

using namespace rocks::translation_editor_test;
using editor::TranslationColumn;
using editor::TranslationTab;
using texttooltest::EditingFileSystem;

namespace {

bool SavedAs(const Result<TranslationWriteResult>& saved, TranslationWriteResult expected) {
    return saved && saved.Value() == expected;
}

} // namespace

// 처음 언어는 바란 언어, 목록에 없으면 첫 언어다. 다시 시작하면 연 언어를 지킨다. 언어가 없는
// 저장소도 성공이다.
TEST(TranslationEditing_ChoosesTheFirstLanguage) {
    EditingScene scene;
    REQUIRE(scene.Start("ko"));
    CHECK(scene.editing.Workspace().Culture().View() == "ko");
    REQUIRE(scene.Start("fr"));
    CHECK(scene.editing.Workspace().Culture().View() == "ko");

    EditingScene other;
    REQUIRE(other.Start("ja"));
    CHECK(other.editing.Workspace().Culture().View() == "fr");

    texttooltest::CommandScratch empty;
    WriteTexts(empty, "en", "Alpha", "    \"Alpha.Close\": { source: \"Close\" },\n");
    SystemAllocator allocator;
    editor::TranslationEditing none(allocator, platform::PhysicalFileSystem());
    REQUIRE(none.Start(empty.Path("Engine").View(), StringView(), "ko"));
    CHECK(none.Workspace().Cultures().IsEmpty() && none.Shown().IsEmpty());
    CHECK(none.CompletedPercent() == 100);
}

namespace {

// 저장소의 언어 폴더 둘을 지운다(원문 폴더는 남는다).
bool RemoveCultureFolders(const EditingScene& scene) {
    for (const StringView culture : {StringView("Engine/Content/Localization/ko"),
                                     StringView("Engine/Content/Localization/fr")}) {
        const String folder = scene.scratch.Path(culture);
        if (!platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder.View().Data(),
                                           folder.View().ByteCount())) {
            return false;
        }
    }

    return true;
}

} // namespace

// 언어 폴더가 모두 없어진 뒤 다시 시작하면 앞 행과 고름이 빈다. 초안은 남아 폴더가 돌아오면
// 이어진다.
TEST(TranslationEditing_ClosesTheLanguageWhenEveryFolderIsGone) {
    EditingScene scene;
    REQUIRE(scene.Start());
    const usize apple = scene.Row("Beta.Apple");
    REQUIRE(scene.editing.Select(apple));
    REQUIRE(scene.editing.SetDraft(apple, "사과"));
    REQUIRE(RemoveCultureFolders(scene));
    REQUIRE(scene.Start());
    CHECK(scene.editing.Workspace().Cultures().IsEmpty());
    CHECK(scene.editing.Workspace().Culture().IsEmpty());
    CHECK(scene.editing.Shown().IsEmpty() && scene.Row("Beta.Apple") == IndexNone);
    CHECK(scene.editing.SelectedRow() == IndexNone);
    CHECK(scene.editing.TabCount(TranslationTab::All) == 0);
    CHECK(scene.editing.DraftCount() == 1 && scene.editing.OpenDraftCount() == 0);

    // 폴더가 돌아오면 초안을 이어서 저장한다.
    scene.scratch.MakeFolder("Engine/Content/Localization/ko");
    REQUIRE(scene.Start());
    CHECK(scene.editing.EditedText(scene.Row("Beta.Apple")) == "사과");
    auto saved = scene.editing.SaveAllDrafts();
    CHECK(saved && saved.Value().saved == 1 && saved.Value().left == 0);
}

// 닫힌 동안 Save All은 초안의 언어를 열어 저장하고, 돌아갈 언어가 없으므로 그 언어에 머문다.
TEST(TranslationEditing_SavesDraftsWhileNoLanguageIsOpen) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Apple"), "사과"));
    REQUIRE(RemoveCultureFolders(scene));
    REQUIRE(scene.Start());
    scene.scratch.MakeFolder("Engine/Content/Localization/ko");
    auto saved = scene.editing.SaveAllDrafts();
    CHECK(saved && saved.Value().saved == 1 && saved.Value().left == 0);
    CHECK(scene.editing.Workspace().Culture().View() == "ko");
    CHECK(scene.editing.SavedText(scene.Row("Beta.Apple")) == "사과");
}

// 탭의 수는 거르기와 무관하고, 탭·영역·찾기는 함께 걸린다. 틀린 식은 앞 결과를 그대로 둔다.
TEST(TranslationEditing_FiltersRows) {
    EditingScene scene;
    REQUIRE(scene.Start());
    CHECK(scene.editing.TabCount(TranslationTab::All) == 6);
    CHECK(scene.editing.TabCount(TranslationTab::Untranslated) == 3);
    CHECK(scene.editing.TabCount(TranslationTab::NeedsReview) == 1);
    CHECK(scene.editing.TabCount(TranslationTab::Completed) == 2);
    CHECK(scene.editing.CompletedPercent() == 33);
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Close,Alpha.Hello,Alpha.Open,Alpha.Save,Beta.Apple,Beta.Zebra");

    REQUIRE(scene.editing.SetTab(TranslationTab::Untranslated));
    CHECK(scene.ShownKeys().View() == "Alpha.Hello,Beta.Apple,Beta.Zebra");
    REQUIRE(scene.editing.SetArea("Beta"));
    CHECK(scene.ShownKeys().View() == "Beta.Apple,Beta.Zebra");
    CHECK(scene.editing.TabCount(TranslationTab::Untranslated) == 3);
    REQUIRE(scene.editing.SetSearch("zeb"));
    CHECK(scene.ShownKeys().View() == "Beta.Zebra");

    auto wrong = scene.editing.SetSearch("(zeb");
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.ShownKeys().View() == "Beta.Zebra");
    REQUIRE(scene.editing.SetTab(TranslationTab::All));
    CHECK(scene.ShownKeys().View() == "Beta.Zebra");

    // 영역의 뷰를 그대로 넘겨도 된다. 모르는 영역은 모두다.
    REQUIRE(scene.editing.SetArea(scene.editing.Area()));
    CHECK(scene.editing.Area() == "Beta");
    REQUIRE(scene.editing.SetArea("Gamma"));
    CHECK(scene.editing.Area().IsEmpty());

    const struct {
        StringView search;
        StringView keys;
    } cases[] = {
        {"닫기", "Alpha.Close"},
        {"startup", "Alpha.Hello"},
        {"State=stale", "Alpha.Open"},
        {"Area=Beta AND Source=apple", "Beta.Apple"},
        {"Translation:저장", "Alpha.Save"},
        {"Other=x", ""},
    };
    for (const auto& item : cases) {
        CHECK(scene.editing.SetSearch(item.search));
        CHECK(scene.ShownKeys().View() == item.keys);
    }
}

// 원문은 화면 언어의 순서(apple < Zebra), 상태는 할 일이 먼저다. 같으면 키 순이다.
TEST(TranslationEditing_SortsRows) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetSortOrder({.column = TranslationColumn::Source}));
    CHECK(scene.ShownKeys().View() ==
          "Beta.Apple,Alpha.Close,Alpha.Hello,Alpha.Open,Alpha.Save,Beta.Zebra");
    REQUIRE(scene.editing.SetSortOrder({.column = TranslationColumn::Source, .descending = true}));
    CHECK(scene.ShownKeys().View() ==
          "Beta.Zebra,Alpha.Save,Alpha.Open,Alpha.Hello,Alpha.Close,Beta.Apple");
    REQUIRE(scene.editing.SetSortOrder({.column = TranslationColumn::State}));
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Open,Alpha.Hello,Beta.Apple,Beta.Zebra,Alpha.Close,Alpha.Save");
    REQUIRE(scene.editing.SetArea("Alpha"));
    REQUIRE(scene.editing.SetSortOrder({.column = TranslationColumn::Translation}));
    CHECK(scene.ShownKeys().View() == "Alpha.Hello,Alpha.Close,Alpha.Open,Alpha.Save");
}

// 초안은 저장된 글과 같아지면 사라지고, 언어마다 따로 남으며, 다시 읽어도 남는다. 원문이 사라진
// 키의 초안은 지운다.
TEST(TranslationEditing_KeepsDrafts) {
    EditingScene scene;
    REQUIRE(scene.Start());
    const usize close = scene.Row("Alpha.Close");
    CHECK(!scene.editing.HasDraft(close) && scene.editing.EditedText(close) == "닫기");
    REQUIRE(scene.editing.SetDraft(close, "닫음"));
    CHECK(scene.editing.HasDraft(close) && scene.editing.EditedText(close) == "닫음");
    CHECK(scene.editing.SavedText(close) == "닫기");
    REQUIRE(scene.editing.SetDraft(close, scene.editing.EditedText(close)));
    CHECK(scene.editing.EditedText(close) == "닫음" && scene.editing.DraftCount() == 1);
    REQUIRE(scene.editing.SetDraft(close, "닫기"));
    CHECK(!scene.editing.HasDraft(close));

    // 번역이 없던 행은 빈 글이 저장된 글이다.
    const usize apple = scene.Row("Beta.Apple");
    REQUIRE(scene.editing.SetDraft(apple, "사과"));
    REQUIRE(scene.editing.SetDraft(apple, ""));
    CHECK(scene.editing.DraftCount() == 0);

    REQUIRE(scene.editing.SetDraft(apple, "사과"));
    REQUIRE(scene.editing.SetDraft(close, "닫음"));
    const CultureTag korean = scene.editing.Workspace().Culture();
    REQUIRE(scene.editing.OpenCulture(scene.editing.Workspace().Cultures()[0]));
    CHECK(scene.editing.Workspace().Culture().View() == "fr");
    CHECK(scene.editing.OpenDraftCount() == 0 && scene.editing.DraftCount() == 2);
    CHECK(!scene.editing.HasDraft(scene.Row("Beta.Apple")));
    REQUIRE(scene.editing.OpenCulture(korean));
    CHECK(scene.editing.EditedText(scene.Row("Beta.Apple")) == "사과");
    scene.editing.RevertDraft(scene.Row("Alpha.Close"));
    CHECK(scene.editing.EditedText(scene.Row("Alpha.Close")) == "닫기");

    WriteTexts(scene.scratch, "en", "Beta", "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    REQUIRE(scene.editing.Reload());
    CHECK(scene.editing.DraftCount() == 0 && scene.Row("Beta.Apple") == IndexNone);
}

// 고른 행이 거르기에 맞지 않게 되면 고름을 푼다. 저장해서 탭에 맞지 않게 된 행은 고름이 옮겨질
// 때까지 남는다.
TEST(TranslationEditing_KeepsTheSavedRow) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.Select(scene.Row("Alpha.Close")));
    REQUIRE(scene.editing.SetTab(TranslationTab::Untranslated));
    CHECK(scene.editing.SelectedRow() == IndexNone && scene.editing.NextShown() == IndexNone);

    const usize apple = scene.Row("Beta.Apple");
    REQUIRE(scene.editing.Select(apple));
    CHECK(scene.editing.NextShown() == scene.Row("Beta.Zebra"));
    REQUIRE(scene.editing.SetDraft(apple, "사과"));
    CHECK(scene.ShownKeys().View() == "Alpha.Hello,Beta.Apple,Beta.Zebra");
    CHECK(SavedAs(scene.editing.Save(apple, TranslationReview::Translated),
                  TranslationWriteResult::Written));
    CHECK(scene.editing.DraftCount() == 0);
    CHECK(scene.editing.SavedText(scene.Row("Beta.Apple")) == "사과");
    CHECK(scene.editing.TabCount(TranslationTab::Untranslated) == 2);
    CHECK(scene.ShownKeys().View() == "Alpha.Hello,Beta.Apple,Beta.Zebra");
    CHECK(scene.editing.SelectedRow() == scene.Row("Beta.Apple"));
    REQUIRE(scene.editing.Select(scene.editing.NextShown()));
    CHECK(scene.ShownKeys().View() == "Alpha.Hello,Beta.Zebra");
    CHECK(scene.editing.NextShown() == IndexNone);
}

// 초안 없이 저장하면 지금 글을 확정한다(낡은 번역). 검사에 걸리면 초안이 남고, 지우면 초안도
// 지운다.
TEST(TranslationEditing_SavesAndClears) {
    EditingScene scene;
    REQUIRE(scene.Start());
    CHECK(SavedAs(scene.editing.Save(scene.Row("Alpha.Open"), TranslationReview::Reviewed),
                  TranslationWriteResult::Written));
    CHECK(scene.editing.Workspace().Rows()[scene.Row("Alpha.Open")].state ==
          TextSourceState::Reviewed);

    const usize hello = scene.Row("Alpha.Hello");
    REQUIRE(scene.editing.SetDraft(hello, "안녕 {Other}"));
    REQUIRE(scene.editing.Check(hello));
    CHECK(scene.editing.Workspace().ErrorCount() == 1);
    CHECK(SavedAs(scene.editing.Save(hello, TranslationReview::Translated),
                  TranslationWriteResult::Refused));
    CHECK(scene.editing.EditedText(scene.Row("Alpha.Hello")) == "안녕 {Other}");

    const usize close = scene.Row("Alpha.Close");
    REQUIRE(scene.editing.SetDraft(close, "닫음"));
    CHECK(SavedAs(scene.editing.Clear(close), TranslationWriteResult::Written));
    CHECK(!scene.editing.HasDraft(scene.Row("Alpha.Close")));
    CHECK(scene.editing.EditedText(scene.Row("Alpha.Close")).IsEmpty());
}

// 다른 프로그램이 그 항목을 고쳤으면 쓰지 않고 새 내용을 읽는다. 초안은 남고, 다시 저장하면 쓴다.
TEST(TranslationEditing_ReloadsAChangedFile) {
    texttooltest::CommandScratch scratch;
    MakeTranslationRepository(scratch);
    StringBuilder<1024> edited(TextAllocator());
    edited.Append("{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Alpha\",\n  texts: {\n");
    AppendEntry(edited, "Alpha.Close", "닫아", "Close", "translated");
    edited.Append("  },\n}\n");
    REQUIRE(edited.Status());

    // 첫 열기는 읽기, 두 번째는 저장 직전의 다시 읽기다.
    constexpr usize ReadBackOpen = 2;
    EditingFileSystem files(scratch, AlphaKoreanFile, edited.View(), ReadBackOpen);
    SystemAllocator allocator;
    editor::TranslationEditing editing(allocator, files);
    REQUIRE(editing.Start(scratch.Path("Engine").View(), StringView(), "ko"));
    const usize close = editing.Workspace().Find("Alpha.Close");
    REQUIRE(editing.SetDraft(close, "닫음"));
    CHECK(SavedAs(editing.Save(close, TranslationReview::Translated),
                  TranslationWriteResult::Changed));
    CHECK(editing.SavedText(close) == "닫아" && editing.EditedText(close) == "닫음");
    // 바뀐 번역을 보이기 전에는 다시 눌러도 쓰지 않는다.
    CHECK(editing.SavedTextChanged(close) && !editing.SourceChanged(close));
    CHECK(SavedAs(editing.Save(close, TranslationReview::Translated),
                  TranslationWriteResult::Changed));
    REQUIRE(editing.MarkDraftSeen(close));
    CHECK(editing.SavedTextChanged(close));
    CHECK(SavedAs(editing.Save(close, TranslationReview::Translated),
                  TranslationWriteResult::Written));
    CHECK(editing.SavedText(close) == "닫음" && editing.DraftCount() == 0);
}

// 쓸 수 없는 행은 초안을 받지 않는다(언어 폴더가 없는 루트).
TEST(TranslationEditing_RefusesUnwritableRows) {
    EditingScene scene;
    REQUIRE(scene.Start());
    CHECK(scene.editing.IsWritable(scene.Row("Beta.Apple")));
    auto japanese = CultureTag::Parse("ja");
    REQUIRE(japanese);
    REQUIRE(scene.editing.OpenCulture(japanese.Value()));
    const usize apple = scene.Row("Beta.Apple");
    CHECK(!scene.editing.IsWritable(apple));
    auto refused = scene.editing.SetDraft(apple, "りんご");
    CHECK(!refused && refused.Error() == ErrorCode::PermissionDenied);
    CHECK(scene.editing.DraftCount() == 0);
}

// Save All은 쓸 수 있는 것을 모두 쓰고 처음 남은 것을 고른다. 탭에 맞지 않아도 보인다.
TEST(TranslationEditing_SavesEveryDraft) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetTab(TranslationTab::Completed));
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Zebra"), "얼룩말"));
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Hello"), "안녕 {Other}"));
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Close"), "닫음"));
    auto saved = scene.editing.SaveDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 2 && saved.Value().left == 1);
    REQUIRE(saved.Value().firstLeft);
    CHECK(*saved.Value().firstLeft == TranslationWriteResult::Refused);
    CHECK(scene.editing.SelectedRow() == scene.Row("Alpha.Hello"));
    CHECK(scene.ShownKeys().View() == "Alpha.Close,Alpha.Hello,Alpha.Save,Beta.Zebra");
    CHECK(scene.editing.OpenDraftCount() == 1);
}

// 모든 언어를 저장하면 처음 언어로 돌아온다. 남는 것이 있으면 그 언어에서 멈춘다.
TEST(TranslationEditing_SavesEveryLanguage) {
    EditingScene scene;
    REQUIRE(scene.Start());
    const CultureTag korean = scene.editing.Workspace().Culture();
    auto french = CultureTag::Parse("fr");
    REQUIRE(french);
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Zebra"), "얼룩말"));
    REQUIRE(scene.editing.OpenCulture(french.Value()));
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Zebra"), "Zèbre"));
    REQUIRE(scene.editing.OpenCulture(korean));
    auto saved = scene.editing.SaveAllDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 2 && saved.Value().left == 0);
    CHECK(scene.editing.Workspace().Culture() == korean && scene.editing.DraftCount() == 0);
    CHECK(scene.scratch.Read("Engine/Content/Localization/fr/Beta.json5")
              .View()
              .Contains("Zèbre", StringComparison::CaseSensitive));

    REQUIRE(scene.editing.OpenCulture(french.Value()));
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Hello"), "Bonjour {Other}"));
    REQUIRE(scene.editing.OpenCulture(korean));
    saved = scene.editing.SaveAllDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().left == 1);
    CHECK(scene.editing.Workspace().Culture() == french.Value());
    CHECK(scene.editing.SelectedRow() == scene.Row("Alpha.Hello"));
}

// 화면에서 고른 문구: 보이는 행은 거르기를 남기고, 가려진 행은 거르기를 풀고 고른다. 여러 부분이면
// 찾기 식이 그 키들만 보인다. 없는 키는 아무것도 바꾸지 않는다.
TEST(TranslationEditing_RevealsPickedTexts) {
    EditingScene scene;
    REQUIRE(scene.Start());
    editor::TranslationEditing& editing = scene.editing;
    REQUIRE(editing.SetArea("Beta"));
    REQUIRE(editing.SetSearch("apple"));
    const StringView shown[] = {"Beta.Apple"};
    auto found = editing.Reveal(shown, "ko");
    REQUIRE(found);
    CHECK(found.Value() == 1 && editing.SelectedRow() == scene.Row("Beta.Apple"));
    CHECK(editing.Area() == "Beta" && editing.Search() == "apple");

    const StringView unknown[] = {"Beta.Nothing"};
    found = editing.Reveal(unknown, "ko");
    REQUIRE(found);
    CHECK(found.Value() == 0 && editing.SelectedRow() == scene.Row("Beta.Apple"));
    CHECK(editing.Area() == "Beta" && editing.Search() == "apple");

    const StringView hidden[] = {"Alpha.Open"};
    found = editing.Reveal(hidden, "ko");
    REQUIRE(found);
    CHECK(found.Value() == 1 && editing.SelectedRow() == scene.Row("Alpha.Open"));
    CHECK(editing.Tab() == TranslationTab::All && editing.Area().IsEmpty());
    CHECK(editing.Search().IsEmpty() && editing.Shown().Size() == 6);

    // 읽은 뒤에 생긴 문구는 다시 읽어 찾는다. 앞글자가 같은 다른 키(Gamma.NewFile)와 겹친 부분은
    // 빠지고, 모르는 부분은 세지 않는다.
    WriteTexts(scene.scratch, "en", "Gamma",
               "    \"Gamma.New\": { source: \"New {Name}\" },\n"
               "    \"Gamma.NewFile\": { source: \"New File\" },\n");
    REQUIRE(editing.SetTab(TranslationTab::Completed));
    const StringView parts[] = {"Gamma.New"};
    found = editing.Reveal(parts, "ko");
    REQUIRE(found);
    CHECK(found.Value() == 1 && editing.SelectedRow() == scene.Row("Gamma.New"));
    const StringView many[] = {"Gamma.New", "Beta.Apple", "Gamma.New", "Beta.Nothing"};
    found = editing.Reveal(many, "ko");
    REQUIRE(found);
    CHECK(found.Value() == 2 && editing.SelectedRow() == scene.Row("Gamma.New"));
    CHECK(scene.ShownKeys().View() == "Beta.Apple,Gamma.New");
    CHECK(editing.Search() == "Key=+Gamma.New OR Key=+Beta.Apple");
}

// 그 문구를 보인 언어의 폴더가 있으면 언어를 바꾼다. 지역이 붙은 언어는 사슬에서 찾는다. 폴더가
// 없는 언어와 읽을 수 없는 태그는 지금 언어를 남긴다.
TEST(TranslationEditing_RevealsInTheShownLanguage) {
    EditingScene scene;
    REQUIRE(scene.Start("ko-KR"));
    editor::TranslationEditing& editing = scene.editing;
    CHECK(editing.Workspace().Culture().View() == "ko");
    REQUIRE(editing.SetDraft(scene.Row("Beta.Apple"), "사과"));

    const StringView keys[] = {"Beta.Apple"};
    REQUIRE(editing.Reveal(keys, "fr-CA"));
    CHECK(editing.Workspace().Culture().View() == "fr");
    for (const StringView kept : {"en", "", "not a tag"}) {
        REQUIRE(editing.Reveal(keys, kept));
        CHECK(editing.Workspace().Culture().View() == "fr");
    }

    REQUIRE(editing.Reveal(keys, "ko"));
    CHECK(editing.Workspace().Culture().View() == "ko");
    CHECK(editing.EditedText(editing.SelectedRow()) == "사과");
}

// 다른 행의 저장이 파일을 다시 읽어도, 그사이 바뀐 번역과 원문은 보기 전에 덮어쓰지 않는다.
TEST(TranslationEditing_KeepsUnseenChanges) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Close"), "닫음"));
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Hello"), "안녕 {Name}"));
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Apple"), "사과"));
    StringBuilder<1024> korean(TextAllocator());
    AppendEntry(korean, "Alpha.Close", "닫기", "Close", "translated");
    AppendEntry(korean, "Alpha.Hello", "반가워 {Name}", "Hello {Name}", "translated");
    WriteTexts(scene.scratch, "ko", "Alpha", korean.View());
    WriteTexts(scene.scratch, "en", "Beta",
               "    \"Beta.Apple\": { source: \"green apple\" },\n"
               "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    auto saved = scene.editing.SaveDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 1 && saved.Value().left == 2 && saved.Value().unreadable == 0);
    CHECK(saved.Value().firstLeft ==
          Optional<TranslationWriteResult>(TranslationWriteResult::Changed));
    const usize hello = scene.Row("Alpha.Hello");
    CHECK(scene.editing.SelectedRow() == hello);
    CHECK(scene.editing.SavedText(hello) == "반가워 {Name}");
    CHECK(scene.editing.EditedText(hello) == "안녕 {Name}");
    const usize apple = scene.Row("Beta.Apple");
    CHECK(scene.editing.SourceChanged(apple) && scene.editing.DraftSource(apple) == "apple");
    CHECK(!scene.editing.SavedTextChanged(apple));

    // 본 것만 쓴다.
    REQUIRE(scene.editing.MarkDraftSeen(apple));
    saved = scene.editing.SaveAllDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 1 && saved.Value().left == 1);
    CHECK(scene.editing.SavedText(scene.Row("Beta.Apple")) == "사과");
    CHECK(scene.editing.HasDraft(scene.Row("Alpha.Hello")));

    // 되돌리면 바뀐 번역이 보이고, 새 초안의 기준은 그것이다.
    scene.editing.RevertDraft(hello);
    REQUIRE(scene.editing.SetDraft(hello, "안녕 {Name}"));
    CHECK(!scene.editing.SavedTextChanged(hello));
    CHECK(SavedAs(scene.editing.Save(hello, TranslationReview::Translated),
                  TranslationWriteResult::Written));
}

// 원문 파일이나 원문 항목에 오류가 있으면 초안을 남긴다. 고치면 다시 보인다. 원문이 정말 사라지면
// 지우고 센다.
TEST(TranslationEditing_KeepsDraftsOfRejectedSources) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Apple"), "사과"));
    scene.scratch.Write("Engine/Content/Localization/en/Beta.json5", "<<<<<<< HEAD\n");
    REQUIRE(scene.editing.Reload());
    CHECK(scene.Row("Beta.Apple") == IndexNone && scene.editing.DraftCount() == 1);
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Close"), "닫음"));
    auto saved = scene.editing.SaveAllDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 1 && saved.Value().left == 1 && saved.Value().unreadable == 1);
    CHECK(!saved.Value().firstLeft && saved.Value().problem.IsEmpty());

    WriteTexts(scene.scratch, "en", "Beta",
               "    \"Beta.Apple\": { source: 3 },\n"
               "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    REQUIRE(scene.editing.Reload());
    CHECK(scene.Row("Beta.Zebra") != IndexNone && scene.editing.DraftCount() == 1);
    CHECK(scene.editing.TakeDroppedDrafts() == 0);

    WriteTexts(scene.scratch, "en", "Beta", "    \"Beta.Apple\": { source: \"apple\" },\n");
    REQUIRE(scene.editing.Reload());
    CHECK(scene.editing.EditedText(scene.Row("Beta.Apple")) == "사과");
    WriteTexts(scene.scratch, "en", "Beta", "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    REQUIRE(scene.editing.Reload());
    CHECK(scene.editing.DraftCount() == 0);
    CHECK(scene.editing.TakeDroppedDrafts() == 1 && scene.editing.TakeDroppedDrafts() == 0);
}

// 상태로 정렬해도 저장한 행은 고름이 옮겨질 때까지 제자리에 있다. 다음 행은 다음 할 일이다.
TEST(TranslationEditing_KeepsThePlaceOfTheSavedRow) {
    EditingScene scene;
    REQUIRE(scene.Start());
    editor::TranslationEditing& editing = scene.editing;
    REQUIRE(editing.SetSortOrder({.column = TranslationColumn::State}));
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Open,Alpha.Hello,Beta.Apple,Beta.Zebra,Alpha.Close,Alpha.Save");
    const usize hello = scene.Row("Alpha.Hello");
    REQUIRE(editing.Select(hello));
    REQUIRE(editing.SetDraft(hello, "안녕 {Name}"));
    CHECK(SavedAs(editing.Save(hello, TranslationReview::Translated),
                  TranslationWriteResult::Written));
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Open,Alpha.Hello,Beta.Apple,Beta.Zebra,Alpha.Close,Alpha.Save");
    CHECK(editing.NextShown() == scene.Row("Beta.Apple"));
    const uint32 revision = editing.ShownRevision();
    REQUIRE(editing.Select(editing.NextShown()));
    CHECK(editing.ShownRevision() != revision);
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Open,Beta.Apple,Beta.Zebra,Alpha.Close,Alpha.Hello,Alpha.Save");

    // 첫 행도 같다. 거꾸로 정렬하면 정렬한 자리로 간다.
    const usize open = scene.Row("Alpha.Open");
    REQUIRE(editing.Select(open));
    CHECK(SavedAs(editing.Save(open, TranslationReview::Translated),
                  TranslationWriteResult::Written));
    CHECK(editing.Shown()[0] == scene.Row("Alpha.Open"));
    REQUIRE(editing.SetSortOrder({.column = TranslationColumn::State, .descending = true}));
    CHECK(scene.ShownKeys().View() ==
          "Alpha.Save,Alpha.Open,Alpha.Hello,Alpha.Close,Beta.Zebra,Beta.Apple");

    // 찾기 식에 맞지 않게 고친 행은 정렬을 바꿔도 남는다.
    REQUIRE(editing.SetSearch("닫기"));
    const usize close = scene.Row("Alpha.Close");
    REQUIRE(editing.Select(close));
    REQUIRE(editing.SetDraft(close, "그만"));
    REQUIRE(editing.SetSortOrder({.column = TranslationColumn::Key}));
    CHECK(scene.ShownKeys().View() == "Alpha.Close");
}

// 한꺼번에 저장하다가 파일을 쓰지 못하면 그 까닭을 돌려주고 나머지는 저장한다.
TEST(TranslationEditing_ReportsWhyAFileWasNotWritten) {
    EditingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.editing.SetDraft(scene.Row("Beta.Apple"), "사과"));
    REQUIRE(scene.editing.SetDraft(scene.Row("Alpha.Close"), "닫음"));
    // 쓸 파일의 자리에 폴더가 있다.
    scene.scratch.MakeFolder("Engine/Content/Localization/ko/Beta.json5");
    auto saved = scene.editing.SaveDrafts();
    REQUIRE(saved);
    CHECK(saved.Value().saved == 1 && saved.Value().left == 1 && saved.Value().unreadable == 0);
    CHECK(!saved.Value().firstLeft && !saved.Value().problem.IsEmpty());
    CHECK(scene.editing.HasDraft(scene.Row("Beta.Apple")));
    CHECK(!scene.editing.HasDraft(scene.Row("Alpha.Close")));
}

} // namespace translation_editing_tests_file
