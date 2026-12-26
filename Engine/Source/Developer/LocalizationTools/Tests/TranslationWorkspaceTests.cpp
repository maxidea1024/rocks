#include "TextMetadataTestSupport.h"

#include <LocalizationTools/TranslationWorkspace.h>

// 번역 패널의 화면 없는 작업 모델이다(Docs/Design/Localization 7.10절 "LZ18a 구현 규칙", 10장 "번역
// 패널 모델(LZ18a)"): 언어 목록과 루트, 상태 일곱의 행과 수, 저장한 파일의 고정 글자와 text-check
// 통과, 새 항목·새 파일·메타데이터 파일, 검수 표시, 지움, 바뀐 것 없음, 검사 거부, 거부·중복 항목과
// 거부된 파일, 언어 폴더 없음, 그사이 바뀐 파일, 다시 쓸 수 없는 파일, 읽기 실패 뒤 앞 내용 유지.
using namespace rocks;

namespace translation_workspace_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;
using namespace rocks::textmetadatatest;

namespace {

constexpr StringView AlphaFile = "Engine/Content/Localization/ko/Alpha.json5";
constexpr StringView UiFile = "Engine/Content/Localization/ko/Ui.json5";
constexpr StringView AlphaSourceFile = "Engine/Content/Localization/en/Alpha.json5";
constexpr StringView EngineFolder = "Engine";

// 언어 파일을 여는 차례다: 첫 번째는 Open, 두 번째는 저장 직전의 다시 읽기다.
constexpr usize WorkspaceReadBackOpen = 2;

// 폴더를 내려가는 상한(TextToolCommand의 32)을 넘는 깊이다.
constexpr usize WorkspaceTooDeepFolders = 34;

CultureTag Korean() {
    auto parsed = CultureTag::Parse("ko");
    CHECK(parsed);
    return parsed.Value();
}

// scratch의 엔진(project가 있으면 그 프로젝트도)을 workspace에 정한다.
void UseScratch(TranslationWorkspace& workspace, const CommandScratch& scratch,
                StringView project = StringView()) {
    const String engine = scratch.Path(EngineFolder);
    String projectPath(TextAllocator());
    if (!project.IsEmpty()) {
        projectPath = scratch.Path(project);
    }

    CHECK(workspace.SetDirectories(engine.View(), projectPath.View()));
}

TextSourceState StateOf(const TranslationWorkspace& workspace, StringView key) {
    const usize row = workspace.Find(key);
    CHECK(row != IndexNone);
    return row == IndexNone ? TextSourceState::Rejected : workspace.Rows()[row].state;
}

// key의 번역문이다(언어 항목이나 번역문이 없으면 빈 값).
StringView TextOf(const TranslationWorkspace& workspace, StringView key) {
    const usize row = workspace.Find(key);
    if (row == IndexNone || workspace.Rows()[row].entry == IndexNone) {
        return StringView();
    }

    return workspace.Inspection().entries[workspace.Rows()[row].entry].text;
}

bool SaveIs(TranslationWorkspace& workspace, StringView key, StringView text,
            TranslationWriteResult expected,
            TranslationReview review = TranslationReview::Translated) {
    const usize row = workspace.Find(key);
    if (row == IndexNone) {
        return false;
    }

    auto saved = workspace.Save(row, text, review);
    return saved && saved.Value() == expected;
}

bool ClearIs(TranslationWorkspace& workspace, StringView key, TranslationWriteResult expected) {
    const usize row = workspace.Find(key);
    if (row == IndexNone) {
        return false;
    }

    auto cleared = workspace.Clear(row);
    return cleared && cleared.Value() == expected;
}

// 언어 폴더의 파일이 도구 규칙을 지키는지 text-check로 본다.
void ExpectCheckClean(const String& root) {
    const StringView args[] = {root.View()};
    CapturedOutput captured;
    const int32 code = RunCheck(Span<const StringView>(args), captured);
    CHECK(code == TextCheckCommandSuccess);
    if (code != TextCheckCommandSuccess) {
        Show(captured);
    }
}

} // namespace

// 언어 목록은 모든 루트의 폴더 합집합(태그 순)이고 원문·pseudo·정규화하지 않은 이름은 빠진다.
// 디렉터리를 정하지 않았거나 연 언어가 없으면 NotReady다. 언어가 없는 저장소는 빈 목록이다.
TEST(TranslationWorkspace_ListsCulturesOfEveryRoot) {
    CommandScratch scratch;
    TranslationWorkspace workspace;
    auto early = workspace.RefreshCultures();
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    auto unopened = workspace.Reload();
    CHECK(!unopened && unopened.Error() == ErrorCode::NotReady);
    auto empty = workspace.SetDirectories("", "");
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);

    scratch.MakeFolder("Engine/Content/Localization/en");
    UseScratch(workspace, scratch);
    CHECK(workspace.RefreshCultures());
    CHECK(workspace.Cultures().IsEmpty());

    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.MakeFolder("Engine/Content/Localization/en-XA");
    scratch.MakeFolder("Engine/Content/Localization/ja_JP");
    scratch.MakeFolder("Engine/Plugins/Tools/Zed/Content/Localization/fr");
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.MakeFolder("Game/Content/Localization/de");
    scratch.MakeFolder("Game/Content/Localization/ko");
    UseScratch(workspace, scratch, "Game");
    CHECK(workspace.RefreshCultures());
    REQUIRE(workspace.Cultures().Size() == 3);
    CHECK(workspace.Cultures()[0].View() == "de");
    CHECK(workspace.Cultures()[1].View() == "fr");
    CHECK(workspace.Cultures()[2].View() == "ko");
    CHECK(workspace.Culture().IsEmpty());
}

// 행은 원문마다 하나(키 byte 순)이고 상태는 text-status 분류다. 번역 없는 항목(state: new)도 행의
// 항목이다.
TEST(TranslationWorkspace_RowsFollowTheStatusRules) {
    CommandScratch scratch;
    MakeMetaRepository(scratch, RootArgument(scratch));
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕", "Hello {Name}");
    alpha
        .Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\", state: "
                "\"reviewed\", accepted: \"")
        .Append(TextAcceptanceHash("잘 가").View())
        .Append("\" },\n");
    AppendAccepted(alpha, "Common.Ok", "{Bad} 확인", "OK");
    WriteKorean(scratch, "Alpha", alpha.View());
    WriteKorean(scratch, "Ui", "");

    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(workspace.Culture().View() == "ko");
    REQUIRE(workspace.Rows().Size() == 9);
    CHECK(workspace.Rows().Size() == workspace.Inspection().sources.Size());
    for (usize row = 0; row < workspace.Rows().Size(); ++row) {
        CHECK(workspace.Find(workspace.Inspection().sources[row].key) == row);
    }

    CHECK(workspace.Find("Alpha.Missing") == IndexNone);
    CHECK(StateOf(workspace, "Alpha.Hello") == TextSourceState::Translated);
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::Reviewed);
    CHECK(StateOf(workspace, "Common.Ok") == TextSourceState::Rejected);
    CHECK(StateOf(workspace, LoopKey) == TextSourceState::Translated);
    CHECK(StateOf(workspace, LightKey) == TextSourceState::NeedsReview);
    CHECK(StateOf(workspace, RadiusKey) == TextSourceState::New);
    CHECK(StateOf(workspace, SpeedKey) == TextSourceState::Unaccepted);
    CHECK(StateOf(workspace, IntensityKey) == TextSourceState::Stale);
    CHECK(workspace.Count(TextSourceState::Translated) == 3);
    CHECK(workspace.Count(TextSourceState::Reviewed) == 1);
    CHECK(workspace.Count(TextSourceState::NeedsReview) == 1);
    CHECK(workspace.Count(TextSourceState::Stale) == 1);
    CHECK(workspace.Count(TextSourceState::Unaccepted) == 1);
    CHECK(workspace.Count(TextSourceState::New) == 1);
    CHECK(workspace.Count(TextSourceState::Rejected) == 1);

    // 항목 검사 오류로 거부된 글은 이 패널에서 고칠 수 있다(막힌 행이 아니다).
    const TranslationRow& ok = workspace.Rows()[workspace.Find("Common.Ok")];
    CHECK(!ok.blocked);
    CHECK(workspace.Rows()[workspace.Find(RadiusKey)].entry != IndexNone);
    CHECK(TextOf(workspace, SpeedKey) == "속도");

    // 영역은 text-status와 같고 이름순이다.
    const Span<const String> areas = workspace.Areas();
    REQUIRE(areas.Size() == 4);
    CHECK(areas[0].View() == "Alpha");
    CHECK(areas[1].View() == "Common");
    CHECK(areas[2].View() == "Meta.Animation");
    CHECK(areas[3].View() == "Meta.Lighting");
    CHECK(workspace.Rows()[workspace.Find("Alpha.Bye")].area == 0);
    CHECK(ok.area == 1);
    CHECK(workspace.Rows()[workspace.Find(LoopKey)].area == 2);
    CHECK(workspace.Rows()[workspace.Find(SpeedKey)].area == 3);
    for (const TranslationRow& row : workspace.Rows()) {
        CHECK(!row.noCultureFolder);
    }
}

// 저장한 파일의 글자를 고정한다: 확정 네 필드를 정한 순서로 쓰고 다른 항목은 그대로다. 저장한
// 저장소는 text-check를 통과하고, 같은 글을 다시 저장하면 쓰지 않는다.
TEST(TranslationWorkspace_SavesAcceptedText) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    scratch.Write(AlphaFile,
                  "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Alpha\",\n  texts: {\n"
                  "    \"Alpha.Bye\": { state: \"new\" },\n"
                  "  },\n}\n");

    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(SaveIs(workspace, "Alpha.Bye", "잘 가", TranslationWriteResult::Written));
    CHECK(workspace.Problem().IsEmpty());
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::Translated);

    // 언어 항목이 없던 원문은 원문 파일과 같은 이름의 파일에 새 항목으로 쓴다(키 순).
    CHECK(SaveIs(workspace, "Alpha.Hello", "안녕 {Name}", TranslationWriteResult::Written,
                 TranslationReview::Reviewed));
    CHECK(StateOf(workspace, "Alpha.Hello") == TextSourceState::Reviewed);
    const String saved = scratch.Read(AlphaFile);
    StringBuilder<1024> expected(TextAllocator());
    expected
        .Append("{\n  \"format\": 1,\n  \"culture\": \"ko\",\n  \"domain\": \"Alpha\",\n"
                "  \"texts\": {\n    \"Alpha.Bye\": {\n      \"text\": \"잘 가\",\n"
                "      \"translatedFrom\": \"Bye\",\n      \"state\": \"translated\",\n"
                "      \"accepted\": \"")
        .Append(TextAcceptanceHash("잘 가").View())
        .Append("\"\n    },\n    \"Alpha.Hello\": {\n      \"text\": \"안녕 {Name}\",\n"
                "      \"translatedFrom\": \"Hello {Name}\",\n      \"state\": \"reviewed\",\n"
                "      \"accepted\": \"")
        .Append(TextAcceptanceHash("안녕 {Name}").View())
        .Append("\"\n    }\n  }\n}\n");
    CHECK(expected.Status());
    CHECK(saved.View() == expected.View());
    if (saved.View() != expected.View()) {
        printf("--- saved\n%.*s", static_cast<int>(saved.View().ByteCount()), saved.View().Data());
    }

    // Ui 언어 파일은 없었다 — 새로 만든다.
    const String uiPath = scratch.Path(UiFile);
    (void)platform::PhysicalFileSystem().Delete(uiPath.View().Data(), uiPath.View().ByteCount());
    REQUIRE(workspace.Reload());
    CHECK(SaveIs(workspace, "Common.Ok", "확인", TranslationWriteResult::Written));
    CHECK(StateOf(workspace, "Common.Ok") == TextSourceState::Translated);
    CHECK(workspace.Count(TextSourceState::New) == 0);

    // 같은 글을 다시 저장하면 쓰지 않고, 검수 표시만 달라도 쓴다.
    CHECK(SaveIs(workspace, "Common.Ok", "확인", TranslationWriteResult::Unchanged));
    CHECK(SaveIs(workspace, "Common.Ok", "확인", TranslationWriteResult::Written,
                 TranslationReview::Reviewed));
    CHECK(StateOf(workspace, "Common.Ok") == TextSourceState::Reviewed);
    ExpectCheckClean(root);
}

// 메타데이터 문구: 확정 전·낡은 번역을 그대로 저장하면 확정이 되고, 그 언어의 Meta 폴더가 없으면
// 만든다. 글자 그대로의 문구라 중괄호를 서식으로 보지 않는다.
TEST(TranslationWorkspace_SavesMetadataText) {
    CommandScratch scratch;
    MakeMetaRepository(scratch, RootArgument(scratch));
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));

    // 모델이 가리키는 글을 그대로 넘겨도 된다(확정 단추가 하는 일이다).
    CHECK(
        SaveIs(workspace, SpeedKey, TextOf(workspace, SpeedKey), TranslationWriteResult::Written));
    CHECK(SaveIs(workspace, IntensityKey, TextOf(workspace, IntensityKey),
                 TranslationWriteResult::Written));
    CHECK(
        SaveIs(workspace, LightKey, TextOf(workspace, LightKey), TranslationWriteResult::Written));
    CHECK(StateOf(workspace, SpeedKey) == TextSourceState::Translated);
    CHECK(StateOf(workspace, IntensityKey) == TextSourceState::Translated);
    CHECK(StateOf(workspace, LightKey) == TextSourceState::Translated);
    CHECK(TextOf(workspace, SpeedKey) == "속도");

    const String folder = scratch.Path(MetaKoreanFolder);
    CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder.View().Data(),
                                        folder.View().ByteCount()));
    REQUIRE(workspace.Reload());
    CHECK(StateOf(workspace, HelpKey) == TextSourceState::New);
    CHECK(SaveIs(workspace, HelpKey, "{Any} 글자", TranslationWriteResult::Written));
    CHECK(StateOf(workspace, HelpKey) == TextSourceState::Translated);
    CHECK(scratch.Read(MetaKoreanLighting)
              .View()
              .Contains("{Any} 글자", StringComparison::CaseSensitive));
}

// 지우면 번역 필드를 빼고 state를 new로 쓴다. 번역문이 없으면 쓰지 않는다.
TEST(TranslationWorkspace_ClearsText) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<512> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(ClearIs(workspace, "Alpha.Hello", TranslationWriteResult::Unchanged));
    CHECK(ClearIs(workspace, "Alpha.Bye", TranslationWriteResult::Written));
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::New);
    CHECK(ClearIs(workspace, "Alpha.Bye", TranslationWriteResult::Unchanged));
    const String saved = scratch.Read(AlphaFile);
    CHECK(saved.View().Contains("\"Alpha.Bye\": {\n      \"state\": \"new\"\n    }",
                                StringComparison::CaseSensitive));
    CHECK(!saved.View().Contains("accepted", StringComparison::CaseSensitive));
}

// 항목 검사: 발견은 Findings()에 남고, 오류가 있으면 저장하지 않으며, 경고는 막지 않는다. 검수
// 끝으로 검사하면 원문 복사 경고가 없다. 빈 글은 오류다(지우기는 Clear).
TEST(TranslationWorkspace_ChecksBeforeSaving) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    WriteKorean(scratch, "Alpha", "");
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(workspace.Findings().IsEmpty());
    const usize hello = workspace.Find("Alpha.Hello");
    REQUIRE(hello != IndexNone);
    CHECK(workspace.Check(hello, "안녕 {Other}", TranslationReview::Translated));
    CHECK(workspace.ErrorCount() == 1);
    REQUIRE(!workspace.Findings().IsEmpty());
    CHECK(workspace.Findings()[0].issue == TranslatedTextIssue::UnknownArgument);

    const String before = scratch.Read(AlphaFile);
    CHECK(SaveIs(workspace, "Alpha.Hello", "안녕 {Other}", TranslationWriteResult::Refused));
    CHECK(workspace.ErrorCount() == 1);
    CHECK(SaveIs(workspace, "Alpha.Hello", "", TranslationWriteResult::Refused));
    CHECK(scratch.Read(AlphaFile).View() == before.View());

    const usize bye = workspace.Find("Alpha.Bye");
    CHECK(workspace.Check(bye, "Bye", TranslationReview::Translated));
    CHECK(workspace.ErrorCount() == 0);
    CHECK(!workspace.Findings().IsEmpty());
    CHECK(workspace.Check(bye, "Bye", TranslationReview::Reviewed));
    CHECK(workspace.Findings().IsEmpty());
    CHECK(SaveIs(workspace, "Alpha.Bye", "Bye", TranslationWriteResult::Written));

    // 저장한 뒤의 발견은 옛 행의 것이라 남기지 않는다.
    CHECK(workspace.Findings().IsEmpty());
}

// 손으로 고쳐야 하는 자리: 필드 검사에서 거부된 항목, 언어 파일 둘에 있는 키, 항목이 없는데 같은
// 범위의 언어 파일이 통째로 거부된 원문이다. 다른 범위(메타데이터)는 막지 않는다.
TEST(TranslationWorkspace_BlocksEntriesThatNeedHandRepair) {
    CommandScratch scratch;
    MakeMetaRepository(scratch, RootArgument(scratch));
    StringBuilder<1024> ui(TextAllocator());
    ui.Append("    \"Common.Ok\": { text: 5 },\n");
    AppendAccepted(ui, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Ui", ui.View());
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    const String before = scratch.Read(UiFile);
    CHECK(SaveIs(workspace, "Common.Ok", "확인", TranslationWriteResult::Blocked));
    CHECK(SaveIs(workspace, "Alpha.Bye", "안녕히", TranslationWriteResult::Blocked));
    CHECK(ClearIs(workspace, "Alpha.Bye", TranslationWriteResult::Blocked));
    CHECK(workspace.Rows()[workspace.Find("Alpha.Bye")].state == TextSourceState::Rejected);
    CHECK(!workspace.Rows()[workspace.Find("Alpha.Hello")].blocked);
    CHECK(scratch.Read(UiFile).View() == before.View());

    scratch.Write(AlphaFile, "{ broken");
    WriteKorean(scratch, "Ui", "");
    REQUIRE(workspace.Reload());
    CHECK(StateOf(workspace, "Alpha.Hello") == TextSourceState::New);
    CHECK(SaveIs(workspace, "Alpha.Hello", "안녕 {Name}", TranslationWriteResult::Blocked));
    CHECK(SaveIs(workspace, RadiusKey, "반지름", TranslationWriteResult::Written));
}

// 원문의 루트에 언어 폴더가 없으면 쓰지 않고 폴더도 만들지 않는다. 언어 폴더가 하나도 없는 언어도
// 열린다.
TEST(TranslationWorkspace_NeverAddsALanguage) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    auto french = CultureTag::Parse("fr");
    REQUIRE(french);
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(french.Value()));
    CHECK(workspace.Count(TextSourceState::New) == workspace.Rows().Size());
    for (const TranslationRow& row : workspace.Rows()) {
        CHECK(row.noCultureFolder);
    }

    CHECK(SaveIs(workspace, "Alpha.Bye", "Au revoir", TranslationWriteResult::NoCultureFolder));
    CHECK(workspace.Problem().Contains("Engine/Content/Localization",
                                       StringComparison::CaseSensitive));
    const String folder = scratch.Path("Engine/Content/Localization/fr");
    bool exists = true;
    CHECK(platform::PhysicalFileSystem().DirectoryExists(folder.View().Data(),
                                                         folder.View().ByteCount(), exists));
    CHECK(!exists);

    // 읽은 뒤에 언어 폴더가 사라져도 다시 만들지 않는다(새 파일을 쓸 때).
    scratch.MakeFolder("Engine/Content/Localization/fr");
    REQUIRE(workspace.Reload());
    CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder.View().Data(),
                                        folder.View().ByteCount()));
    auto saved =
        workspace.Save(workspace.Find("Alpha.Bye"), "Au revoir", TranslationReview::Translated);
    CHECK(!saved && saved.Error() == ErrorCode::NotFound);
    CHECK(!workspace.Problem().IsEmpty());
    CHECK(platform::PhysicalFileSystem().DirectoryExists(folder.View().Data(),
                                                         folder.View().ByteCount(), exists));
    CHECK(!exists);
}

// 읽은 뒤 저장 전에 그 항목이 바뀌면 쓰지 않는다. 다시 읽으면 저장된다. 같은 파일의 다른 항목만
// 바뀌었으면 그 변경을 지킨 채 쓴다.
TEST(TranslationWorkspace_RefusesAChangedFile) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n");
    constexpr StringView Edited =
        "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Alpha\",\n  texts: {\n"
        "    \"Alpha.Bye\": { text: \"안녕히\", translatedFrom: \"Bye\" },\n  },\n}\n";
    EditingFileSystem files(scratch, AlphaFile, Edited, WorkspaceReadBackOpen);
    TranslationWorkspace workspace(files);
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(SaveIs(workspace, "Alpha.Bye", "잘 가", TranslationWriteResult::Changed));
    CHECK(files.Opens() == WorkspaceReadBackOpen);
    CHECK(scratch.Read(AlphaFile).View() == Edited);
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::New);

    REQUIRE(workspace.Reload());
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::Unaccepted);
    CHECK(SaveIs(workspace, "Alpha.Bye", "잘 가", TranslationWriteResult::Written));

    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n");
    REQUIRE(workspace.Reload());
    StringBuilder<512> other(TextAllocator());
    AppendAccepted(other, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    other.Append("    \"Alpha.Bye\": { state: \"new\" },\n");
    WriteKorean(scratch, "Alpha", other.View());
    CHECK(SaveIs(workspace, "Alpha.Bye", "잘 가", TranslationWriteResult::Written));
    CHECK(StateOf(workspace, "Alpha.Hello") == TextSourceState::Translated);

    // 읽은 파일이 사라졌으면 바뀐 것이다(새 파일로 되살리지 않는다).
    const String path = scratch.Path(AlphaFile);
    CHECK(platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
    CHECK(SaveIs(workspace, "Alpha.Bye", "안녕히", TranslationWriteResult::Changed));
    CHECK(scratch.Read(AlphaFile).View() == "<missing>");
}

// 다시 쓸 수 없는 값(NaN)이 있는 파일은 그대로 둔다.
TEST(TranslationWorkspace_KeepsAnUnwritableFile) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\", extra: NaN },\n");
    const String before = scratch.Read(AlphaFile);
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    CHECK(SaveIs(workspace, "Alpha.Hello", "안녕 {Name}", TranslationWriteResult::Unwritable));
    CHECK(scratch.Read(AlphaFile).View() == before.View());
}

// 보일 경로는 엔진·프로젝트 디렉터리의 부모를 뗀다. 이름의 앞부분만 같은 폴더와 다른 곳은 그대로다.
TEST(TranslationWorkspace_ShortensShownPaths) {
    TranslationWorkspace workspace;
    CHECK(workspace.ShortPath("C:/work/rocks/a.json5") == "C:/work/rocks/a.json5");
    REQUIRE(workspace.SetDirectories("C:/work/rocks/Engine", "D:/games/Demo"));
    CHECK(workspace.ShortPath("C:/work/rocks/Engine/Content/a.json5") == "Engine/Content/a.json5");
    CHECK(workspace.ShortPath("D:/games/Demo/Content/a.json5") == "Demo/Content/a.json5");
    CHECK(workspace.ShortPath("C:/work/rocks-next/a.json5") == "C:/work/rocks-next/a.json5");
    CHECK(workspace.ShortPath("E:/a.json5") == "E:/a.json5");
    CHECK(workspace.ShortPath("C:/work/rocks/") == "C:/work/rocks/");
    CHECK(workspace.ShortPath("").IsEmpty());
}

// 닫으면 행·영역·검사 결과가 비고 언어 목록은 남는다. 다시 열 수 있고, 두 번 닫아도 된다.
TEST(TranslationWorkspace_Closes) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n");
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    const usize rows = workspace.Rows().Size();
    REQUIRE(workspace.Check(workspace.Find("Alpha.Bye"), "", TranslationReview::Translated));
    workspace.Close();
    workspace.Close();
    CHECK(workspace.Culture().IsEmpty() && workspace.Rows().IsEmpty());
    CHECK(workspace.Areas().IsEmpty() && workspace.Findings().IsEmpty());
    CHECK(workspace.Count(TextSourceState::New) == 0 && workspace.Cultures().Size() == 1);
    auto reloaded = workspace.Reload();
    CHECK(!reloaded && reloaded.Error() == ErrorCode::NotReady);
    REQUIRE(workspace.Open(Korean()));
    CHECK(workspace.Rows().Size() == rows);
}

// 읽기에 실패하면 앞 내용을 그대로 두고 까닭을 알린다: 원문 언어·빈 태그, 원문 파일끼리 다른 원문,
// 너무 깊은 플러그인 폴더. 쓴 뒤 다시 읽기의 실패도 오류이고, 파일은 새 것이다.
TEST(TranslationWorkspace_KeepsContentsWhenReadingFails) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    Sync(RootArgument(scratch));
    WriteKorean(scratch, "Alpha", "    \"Alpha.Bye\": { state: \"new\" },\n");
    TranslationWorkspace workspace;
    UseScratch(workspace, scratch);
    REQUIRE(workspace.Open(Korean()));
    const usize rows = workspace.Rows().Size();
    const auto keeps = [&workspace, rows](const Result<void>& read, ErrorCode error) noexcept {
        return !read && read.Error() == error && workspace.Culture().View() == "ko" &&
               workspace.Rows().Size() == rows && !workspace.Problem().IsEmpty() &&
               workspace.Cultures().Size() == 1;
    };
    auto english = CultureTag::Parse("en");
    REQUIRE(english);
    CHECK(keeps(workspace.Open(english.Value()), ErrorCode::InvalidArgument));
    CHECK(keeps(workspace.Open(CultureTag()), ErrorCode::InvalidArgument));

    // 다른 원문 파일에 같은 키의 다른 원문이 있다.
    const String source = scratch.Read(AlphaSourceFile);
    scratch.Write("Engine/Content/Localization/en/Beta.json5",
                  "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Beta\",\n  texts: {\n"
                  "    \"Alpha.Bye\": { source: \"Farewell\" },\n  },\n}\n");
    CHECK(keeps(workspace.Reload(), ErrorCode::AlreadyExists));
    CHECK(workspace.Problem().Contains("text-check", StringComparison::CaseSensitive));

    // 저장은 되지만 다시 읽기가 실패한다.
    auto saved =
        workspace.Save(workspace.Find("Alpha.Bye"), "잘 가", TranslationReview::Translated);
    CHECK(!saved && saved.Error() == ErrorCode::AlreadyExists);
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::New);
    CHECK(scratch.Read(AlphaFile).View().Contains("잘 가", StringComparison::CaseSensitive));
    const String beta = scratch.Path("Engine/Content/Localization/en/Beta.json5");
    CHECK(platform::PhysicalFileSystem().Delete(beta.View().Data(), beta.View().ByteCount()));
    CHECK(source.View() == scratch.Read(AlphaSourceFile).View());

    // 폴더가 너무 깊으면 플러그인을 다 찾지 못한다(원문이 빠졌을 수 있다).
    StringBuilder<256> deep(TextAllocator());
    deep.Append("Engine/Plugins/Deep");
    for (usize depth = 0; depth < WorkspaceTooDeepFolders; ++depth) {
        deep.Append("/d");
    }

    CHECK(deep.Status());
    scratch.MakeFolder(deep.View());
    CHECK(keeps(workspace.Reload(), ErrorCode::CorruptData));
    CHECK(workspace.Problem().Contains("Engine/Plugins/Deep", StringComparison::CaseSensitive));
    CHECK(keeps(workspace.RefreshCultures(), ErrorCode::CorruptData));
    const String deepRoot = scratch.Path("Engine/Plugins/Deep");
    CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), deepRoot.View().Data(),
                                        deepRoot.View().ByteCount()));
    REQUIRE(workspace.Reload());
    CHECK(workspace.Problem().IsEmpty());
    CHECK(StateOf(workspace, "Alpha.Bye") == TextSourceState::Translated);
}

} // namespace translation_workspace_tests_file
