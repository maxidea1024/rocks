#include "TextCheckTestSupport.h"

#include <LocalizationTools/TextAcceptCommandlet.h>
#include <Platform/File.h>

// text-accept(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — text-accept, 10.3절
// "text-accept(LZ3i4)"): 확정 전 항목과 needs-review 항목만 대상, 거절 까닭, 항목 검사 오류는 거절·
// 경고는 통과, 확정 필드 셋과 나머지 보존, text-sync 모양, --all-unaccepted, 검사 뒤 바뀐 번역문,
// 원문을 합칠 수 없음, 사용법 오류.
using namespace rocks;

namespace text_accept_command_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

constexpr StringView KoreanAlpha = "Engine/Content/Localization/ko/Alpha.json5";
constexpr StringView KoreanUi = "Engine/Content/Localization/ko/Ui.json5";
constexpr StringView ZedKoreanFolder = "Engine/Plugins/Tools/Zed/Content/Localization/ko";

// 검사용 읽기 다음 다시 읽기가 언어 파일을 여는 차례다(첫 번째는 InspectCultureFiles).
constexpr usize AcceptReadBackOpen = 2;

// 사용법 시험 한 번의 인자 수 상한이다(--root와 셋).
constexpr usize UsageArgsCapacity = 4;

// text-accept를 부르고 종료 코드를 돌려준다. files가 있으면 그 파일 시스템으로 읽고 쓴다.
int32 RunAccept(Span<const StringView> args, CapturedOutput& captured,
                platform::FileSystem* files = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextAcceptCommand(files, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 끝줄을 본다(다르면 출력 전체를 보여 준다).
void ExpectEnd(const CapturedOutput& captured, StringView end) {
    CHECK(captured.err.View().EndsWith(end, StringComparison::CaseSensitive));
    if (!captured.err.View().EndsWith(end, StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 줄마다 출력에 있는지 본다(없는 줄은 보여 준다).
void ExpectLines(StringView text, Span<const StringView> lines) {
    for (const StringView line : lines) {
        CHECK(text.Contains(line, StringComparison::CaseSensitive));
        if (!text.Contains(line, StringComparison::CaseSensitive)) {
            printf("missing: %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
        }
    }
}

// `"<필드>": "<값>"` 조각이다(text-sync가 쓰는 모양).
String FieldText(StringView field, StringView value) {
    StringBuilder<256> text(TextAllocator());
    text.Append("\"").Append(field).Append("\": \"").Append(value).Append("\"");
    CHECK(text.Status());
    String out(TextAllocator());
    CHECK(out.TryAssign(text.View()));
    return out;
}

// 확정 전 Alpha.Hello("안녕 {Name}"), 확정한 Alpha.Bye, 번역 없는 Common.Ok인 ko 저장소 꼴이다.
void MakeUnacceptedRepository(const CommandScratch& scratch, const String& root) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append(
        "    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
}

// 언어 파일 하나의 몇 번째 읽기 열기 직전에 그 파일을 바꾸는 실제 파일 시스템 wrapper다(검사와
// 다시 읽기 사이에 번역자가 고친 것과 같다).
class EditingFileSystem final : public platform::FileSystem {
public:
    EditingFileSystem(const CommandScratch& scratch, StringView relative, StringView bytes,
                      usize editAtOpen) noexcept
        : scratch_(scratch), relative_(relative), bytes_(bytes), editAtOpen_(editAtOpen) {
    }

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        if (mode == platform::FileOpenMode::ReadExisting &&
            StringView(path, pathBytes).EndsWith(relative_, StringComparison::CaseSensitive)) {
            ++opens_;
            if (opens_ == editAtOpen_) {
                scratch_.Write(relative_, bytes_);
            }
        }

        return inner_.Open(path, pathBytes, mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return inner_.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return inner_.Stat(path, pathBytes, info);
    }

    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override {
        return inner_.DirectoryExists(path, pathBytes, exists);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return inner_.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        return inner_.Move(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        return inner_.Replace(from, fromBytes, to, toBytes);
    }

    platform::FileStatus SyncDirectory(const char* path, usize pathBytes) noexcept override {
        return inner_.SyncDirectory(path, pathBytes);
    }

    usize Opens() const noexcept {
        return opens_;
    }

private:
    platform::FileSystem& inner_ = platform::PhysicalFileSystem();
    const CommandScratch& scratch_;
    StringView relative_;
    StringView bytes_;
    usize editAtOpen_ = 0;
    usize opens_ = 0;
};

} // namespace

// 낡은 원문 위에서 고친 확정 전 항목 하나를 확정한다: translatedFrom·state·accepted만 바뀌고 다른
// 항목은 그대로이며, 쓴 파일은 text-sync가 같은 확정 내용으로 쓴 파일과 바이트가 같다. 다음
// text-check에서 확정 전이 없다.
TEST(TextAccept_AcceptsHandEditedEntry) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append("    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Hello"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    CHECK(captured.out.View() ==
          "accepted Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n");
    ExpectEnd(captured, "text-accept: 1 accepted, 0 refused\n");

    // text-sync가 확정한 내용으로 쓴 파일과 같다(필드 순서·들여쓰기까지). 원문에 없는 항목을 하나
    // 더 두어 text-sync가 그 파일을 다시 쓰게 한다(바뀐 것이 없으면 쓰지 않는다).
    CommandScratch expected;
    const String expectedRoot = RootArgument(expected);
    MakeCleanRepository(expected);
    Sync(expectedRoot);
    StringBuilder<1024> accepted(TextAllocator());
    AppendAccepted(accepted, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(accepted, "Alpha.Bye", "잘 가", "Bye");
    AppendAccepted(accepted, "Alpha.Old", "옛", "Old");
    WriteKorean(expected, "Alpha", accepted.View());
    Sync(expectedRoot);
    const String after = scratch.Read(KoreanAlpha);
    CHECK(after.View() == expected.Read(KoreanAlpha).View());
    if (after.View() != expected.Read(KoreanAlpha).View()) {
        const String synced = expected.Read(KoreanAlpha);
        printf("--- accepted\n%.*s--- synced\n%.*s", static_cast<int>(after.View().ByteCount()),
               after.View().Data(), static_cast<int>(synced.View().ByteCount()),
               synced.View().Data());
    }

    const StringView checkArgs[] = {root.View()};
    CapturedOutput check;
    CHECK(RunCheck(Span<const StringView>(checkArgs), check) == TextCheckCommandSuccess);
    CHECK(check.out.View() == "text-check ko: 3 texts, current 2, stale 0, new 1, unaccepted 0, "
                              "rejected 0, waived 0\n");
}

// 대상이 아닌 항목의 값은 그대로 다시 쓴다: 객체가 아닌 항목, 정한 순서 밖 필드(이름 순).
TEST(TextAccept_KeepsOtherEntriesAndFields) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeUnacceptedRepository(scratch, root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append(
        "    \"Alpha.Odd\": 5,\n"
        "    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\" },\n"
        "    \"Alpha.Bye\": { zzz: 1, text: \"잘 가\", aaa: 2, translatedFrom: \"Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Hello"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    const String after = scratch.Read(KoreanAlpha);
    const StringView file = after.View();
    CHECK(file.Contains("\"Alpha.Odd\": 5", StringComparison::CaseSensitive));
    const usize from = file.Find("\"translatedFrom\": \"Bye\"", StringComparison::CaseSensitive);
    const usize first = file.Find("\"aaa\": 2", StringComparison::CaseSensitive);
    const usize last = file.Find("\"zzz\": 1", StringComparison::CaseSensitive);
    CHECK(from != StringView::NotFound);
    CHECK(first != StringView::NotFound);
    CHECK(last != StringView::NotFound);
    CHECK(from < first);
    CHECK(first < last);
    if (from == StringView::NotFound || first == StringView::NotFound ||
        last == StringView::NotFound) {
        printf("--- accepted\n%.*s", static_cast<int>(file.ByteCount()), file.Data());
    }
}

// 쓸 수 없는 값(Infinity)이 있는 파일은 쓰지 않고 그 파일의 대상을 거절한다.
TEST(TextAccept_UnwritableFileIsRefused) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeUnacceptedRepository(scratch, root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append(
        "    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\" },\n"
        "    \"Alpha.Odd\": { text: \"a\", maxChars: Infinity },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    const String before = scratch.Read(KoreanAlpha);

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Hello"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandFailed);
    const StringView lines[] = {
        "Engine/Content/Localization/ko/Alpha.json5: error: the file has a value text-accept "
        "cannot write back (NaN, Infinity or nesting that is too deep); fix it by hand\n",
        ": error: text 'Alpha.Hello' is not accepted because its file cannot be written back\n",
    };
    ExpectLines(captured.err.View(), Span<const StringView>(lines));
    ExpectEnd(captured, "text-accept: 0 accepted, 1 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == before.View());
}

// text-sync가 확인을 요청한 확정 항목(state: needs-review)도 대상이고 state가 translated가 된다.
TEST(TextAccept_AcceptsNeedsReviewEntry) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    alpha
        .Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\", state: "
                "\"needs-review\", accepted: \"")
        .Append(TextAcceptanceHash("잘 가").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Bye"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    ExpectEnd(captured, "text-accept: 1 accepted, 0 refused\n");
    const String after = scratch.Read(KoreanAlpha);
    CHECK(!after.View().Contains("needs-review", StringComparison::CaseSensitive));

    const StringView strictArgs[] = {root.View(), "--strict", "--cultures=ko"};
    CapturedOutput strict;
    RunCheck(Span<const StringView>(strictArgs), strict);
    CHECK(!strict.err.View().Contains("needs review", StringComparison::CaseSensitive));
}

// 대상이 아닌 키는 까닭과 함께 거절한다: 원문에 없음, 번역 없음, 이미 확정, 낡음(손대지 않음), 거부
// 상태.
TEST(TextAccept_RefusalReasons) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);

    // 번역이 없는 항목(state: new)이다.
    const StringView freshArgs[] = {root.View(), "--culture=ko", "--key=Common.Ok"};
    CapturedOutput fresh;
    CHECK(RunAccept(Span<const StringView>(freshArgs), fresh) == TextAcceptCommandFailed);
    CHECK(fresh.err.View().Contains(": error: text 'Common.Ok' has no ko translation\n",
                                    StringComparison::CaseSensitive));

    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append("    \"Alpha.Hello\": { text: 5, translatedFrom: \"Hello {Name}\" },\n");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "Okay");
    WriteKorean(scratch, "Ui", ui.View());

    struct Refusal {
        StringView key;
        StringView message;
    };
    const Refusal refusals[] = {
        {"--key=Gone.Key",
         "text-accept: error: text 'Gone.Key' is not in the source language files\n"},
        {"--key=Alpha.Bye", ": error: text 'Alpha.Bye' is already accepted\n"},
        {"--key=Common.Ok", ": error: text 'Common.Ok' is stale and was not edited; translate it "
                            "again against the new source\n"},
        {"--key=Alpha.Hello", ": error: text 'Alpha.Hello' cannot be accepted (rejected); see the "
                              "errors above\n"},
    };
    for (const Refusal& refusal : refusals) {
        const StringView args[] = {root.View(), "--culture=ko", refusal.key};
        CapturedOutput captured;
        CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandFailed);
        CHECK(captured.err.View().Contains(refusal.message, StringComparison::CaseSensitive));
        ExpectEnd(captured, "text-accept: 0 accepted, 1 refused\n");
    }
}

// 거부 상태 이름(duplicate·unknown key·source rejected)과 언어 항목이 없는 키의 거절이다.
TEST(TextAccept_RejectedStateNames) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    alpha.Append("    \"Gone.Key\": { text: \"x\", translatedFrom: \"x\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Ui", ui.View());
    const StringView english = "Engine/Content/Localization/en/Alpha.json5";
    String bytes = scratch.Read(english);
    auto replaced = bytes.TryReplace("\"source\": \"Hello {Name}\"", "\"note\": \"Hello\"",
                                     StringComparison::CaseSensitive);
    CHECK(replaced && replaced.Value() == 1);
    scratch.Write(english, bytes.View());

    struct Refusal {
        StringView key;
        StringView message;
    };
    const Refusal refusals[] = {
        {"--key=Alpha.Bye", ": error: text 'Alpha.Bye' cannot be accepted (duplicate); see the "
                            "errors above\n"},
        {"--key=Gone.Key", ": error: text 'Gone.Key' cannot be accepted (unknown key); see the "
                           "errors above\n"},
        {"--key=Alpha.Hello", ": error: text 'Alpha.Hello' cannot be accepted (source rejected); "
                              "see the errors above\n"},
        {"--key=Common.Ok", "text-accept: error: text 'Common.Ok' has no ko translation\n"},
    };
    for (const Refusal& refusal : refusals) {
        const StringView args[] = {root.View(), "--culture=ko", refusal.key};
        CapturedOutput captured;
        CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandFailed);
        CHECK(captured.err.View().Contains(refusal.message, StringComparison::CaseSensitive));
        if (!captured.err.View().Contains(refusal.message, StringComparison::CaseSensitive)) {
            Show(captured);
        }

        ExpectEnd(captured, "text-accept: 0 accepted, 1 refused\n");
    }
}

// 항목 검사 오류가 있는 대상은 확정하지 않고(파일 그대로), 경고는 확정을 막지 않는다.
TEST(TextAccept_FindingErrorsRefuseWarningsPass) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append(
        "    \"Alpha.Hello\": { text: \"안녕 {Nom}\", translatedFrom: \"Hello {Name}\" },\n"
        "    \"Alpha.Bye\": { text: \"잘 가 {Name}\", translatedFrom: \"Bye\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
    const String before = scratch.Read(KoreanAlpha);

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Hello"};
    CapturedOutput refused;
    CHECK(RunAccept(Span<const StringView>(args), refused) == TextAcceptCommandFailed);
    const StringView lines[] = {
        ": error: text 'Alpha.Hello' uses argument 'Nom' that the source text does not have",
        ": warning: text 'Alpha.Hello' does not use argument 'Name' of the source text\n",
        ": error: text 'Alpha.Hello' is not accepted because of the errors above\n",
    };
    ExpectLines(refused.err.View(), Span<const StringView>(lines));
    ExpectEnd(refused, "text-accept: 0 accepted, 1 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == before.View());

    // 경고(원문에 없는 인자는 오류이므로 경고만 나는 번역으로 바꾼다)는 통과한다.
    alpha.Clear();
    alpha.Append("    \"Alpha.Hello\": { text: \"안녕\", translatedFrom: \"Hello {Name}\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    Sync(root);
    CapturedOutput passed;
    CHECK(RunAccept(Span<const StringView>(args), passed) == TextAcceptCommandSuccess);
    CHECK(passed.err.View().Contains(": warning: text 'Alpha.Hello' does not use argument 'Name'",
                                     StringComparison::CaseSensitive));
    ExpectEnd(passed, "text-accept: 1 accepted, 0 refused\n");
}

// --all-unaccepted는 여러 파일·루트의 대상을 모두 확정한다(파일 순). 대상이 없으면 성공이다.
TEST(TextAccept_AllUnacceptedAcrossFilesAndRoots) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", "{}\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/ZedMod.Build.cs", "// rules\n");
    scratch.Write("Engine/Plugins/Tools/Zed/Source/ZedMod/Zed.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    scratch.MakeFolder(ZedKoreanFolder);
    MakeUnacceptedRepository(scratch, root);
    StringBuilder<512> ui(TextAllocator());
    ui.Append("    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\" },\n");
    WriteKorean(scratch, "Ui", ui.View());
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/ko/ZedMod.json5",
                  "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"ZedMod\",\n  texts: {\n"
                  "    \"Zed.Name\": { text: \"제드\", translatedFrom: \"Zed\" },\n  },\n}\n");
    Sync(root);

    // 언어 태그는 정규화한다(KO는 ko).
    const StringView args[] = {root.View(), "--culture=KO", "--all-unaccepted"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandSuccess);
    CHECK(captured.out.View() ==
          "accepted Alpha.Hello (Engine/Content/Localization/ko/Alpha.json5)\n"
          "accepted Common.Ok (Engine/Content/Localization/ko/Ui.json5)\n"
          "accepted Zed.Name (Engine/Plugins/Tools/Zed/Content/Localization/ko/ZedMod.json5)\n");
    ExpectEnd(captured, "text-accept: 3 accepted, 0 refused\n");
    CHECK(scratch.Read(KoreanUi).View().Contains(
        FieldText("accepted", TextAcceptanceHash("확인").View()).View(),
        StringComparison::CaseSensitive));

    CapturedOutput again;
    CHECK(RunAccept(Span<const StringView>(args), again) == TextAcceptCommandSuccess);
    CHECK(again.out.View() == "text-accept ko: nothing to accept\n");
    ExpectEnd(again, "text-accept: 0 accepted, 0 refused\n");
}

// 검사한 뒤 다시 읽을 때 번역문이 바뀌었으면 확정하지 않는다(그사이 번역자가 고친 것은 남긴다).
TEST(TextAccept_ChangedAfterCheckIsRefused) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    MakeUnacceptedRepository(scratch, root);
    constexpr StringView edited =
        "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Alpha\",\n  texts: {\n"
        "    \"Alpha.Hello\": { text: \"안녕하세요 {Name}\", translatedFrom: \"Hello {Name}\" },\n"
        "  },\n}\n";
    EditingFileSystem files(scratch, KoreanAlpha, edited, AcceptReadBackOpen);

    const StringView args[] = {root.View(), "--culture=ko", "--key=Alpha.Hello"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured, &files) == TextAcceptCommandFailed);
    CHECK(files.Opens() == AcceptReadBackOpen);
    CHECK(captured.err.View().Contains(": error: text 'Alpha.Hello' changed after it was checked; "
                                       "run text-accept again\n",
                                       StringComparison::CaseSensitive));
    ExpectEnd(captured, "text-accept: 0 accepted, 1 refused\n");
    CHECK(captured.out.View().IsEmpty());
    CHECK(scratch.Read(KoreanAlpha).View() == edited);

    // 번역문은 같아도 머리(domain)가 바뀌었으면 거절한다.
    MakeUnacceptedRepository(scratch, root);
    constexpr StringView renamed =
        "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"Other\",\n  texts: {\n"
        "    \"Alpha.Hello\": { text: \"안녕 {Name}\", translatedFrom: \"Hello {Name}\" },\n"
        "  },\n}\n";
    EditingFileSystem header(scratch, KoreanAlpha, renamed, AcceptReadBackOpen);
    CapturedOutput headerChanged;
    CHECK(RunAccept(Span<const StringView>(args), headerChanged, &header) ==
          TextAcceptCommandFailed);
    CHECK(headerChanged.err.View().Contains(": error: text 'Alpha.Hello' changed after it was "
                                            "checked; run text-accept again\n",
                                            StringComparison::CaseSensitive));
    CHECK(scratch.Read(KoreanAlpha).View() == renamed);
}

// 원문 파일 둘의 같은 키가 다른 원문이면 아무것도 확정하지 않는다.
TEST(TextAccept_SourceMergeFailureAcceptsNothing) {
    CommandScratch scratch;
    const String root = RootArgument(scratch);
    scratch.Write("Engine/Plugins/Tools/Zed/Zed.rocksplugin", "{}\n");
    MakeUnacceptedRepository(scratch, root);
    scratch.Write("Engine/Plugins/Tools/Zed/Content/Localization/en/Zed.json5",
                  "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Zed\",\n  texts: {\n"
                  "    \"Alpha.Hello\": { source: \"Hi {Name}\" },\n  },\n}\n");
    const String before = scratch.Read(KoreanAlpha);

    const StringView args[] = {root.View(), "--culture=ko", "--all-unaccepted"};
    CapturedOutput captured;
    CHECK(RunAccept(Span<const StringView>(args), captured) == TextAcceptCommandFailed);
    CHECK(captured.err.View().Contains("text-accept: error: the source language files could not "
                                       "be merged; run text-check to see the conflicting texts\n",
                                       StringComparison::CaseSensitive));
    ExpectEnd(captured, "text-accept: 0 accepted, 1 refused\n");
    CHECK(scratch.Read(KoreanAlpha).View() == before.View());
}

TEST(TextAccept_UsageErrors) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    const String root = RootArgument(scratch);
    struct Misuse {
        StringView first;
        StringView second;
        StringView third;
        StringView reason;
    };
    const Misuse misuses[] = {
        {"--key=Alpha.Hello", "", "", "--culture is required"},
        {"--culture=en", "--key=Alpha.Hello", "", "--culture must not name the source language en"},
        {"--culture=k!", "--key=Alpha.Hello", "", "--culture has an invalid culture tag"},
        {"--culture=ko", "", "", "give exactly one of --key and --all-unaccepted"},
        {"--culture=ko", "--key=Alpha.Hello", "--all-unaccepted",
         "give exactly one of --key and --all-unaccepted"},
        {"--culture=ko", "--key=A", "--key=B", "an option is given twice"},
        {"--culture=ko", "--culture=ja", "--key=A", "an option is given twice"},
        {"--culture=ko", "--all-unaccepted", "--all-unaccepted", "--all-unaccepted is given twice"},
        {"--culture=ko", "--key=bad key!", "", "--key is not a text key"},
        {"--culture=ko", "--key=", "", "an option has an empty value"},
        {"--culture=ko", "--keys=A", "", "unknown argument"},
    };
    for (const Misuse& misuse : misuses) {
        StringView args[UsageArgsCapacity] = {root.View()};
        usize count = 1;
        const StringView given[] = {misuse.first, misuse.second, misuse.third};
        for (const StringView arg : given) {
            if (!arg.IsEmpty()) {
                args[count] = arg;
                ++count;
            }
        }

        CapturedOutput captured;
        CHECK(RunAccept(Span<const StringView>(args, count), captured) == TextAcceptCommandUsage);
        CHECK(captured.err.View().Contains(misuse.reason, StringComparison::CaseSensitive));
        CHECK(captured.err.View().Contains("usage: text-accept --culture=",
                                           StringComparison::CaseSensitive));
        if (!captured.err.View().Contains(misuse.reason, StringComparison::CaseSensitive)) {
            Show(captured);
        }
    }
}

} // namespace text_accept_command_tests_file
