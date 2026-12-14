#include <TestSupport/Test.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

#include <stdio.h>

// text-sync 명령(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙" — 루트와 모듈 찾기·명령, 10.3절
// "text-sync 명령(LZ3h3)"): 임시 저장소 꼴에서 모듈 찾기·제외 규칙과 출력 golden, --check, 사용법·
// 오류 종료 코드, 저장소의 생성 파일이 코드와 맞는지.
using namespace rocks;

namespace text_sync_command_tests_file {

namespace {

constexpr StringView Today = "--date=2026-12-15";

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct CommandScratch {
    CommandScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-textsynccmd-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~CommandScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    String Path(StringView relative) const {
        String path(TextAllocator());
        CHECK(path.TryAssign(View()));
        CHECK(path.TryAppend("/"));
        CHECK(path.TryAppend(relative));
        return path;
    }

    void Write(StringView relative, StringView bytes) const {
        const String path = Path(relative);
        usize slash = 0;
        for (usize index = 0; index < path.View().ByteCount(); ++index) {
            slash = path.View().Data()[index] == '/' ? index : slash;
        }

        CHECK(
            platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(), slash));
        platform::File file;
        CHECK(file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                        platform::FileOpenMode::CreateAlways));
        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        CHECK(written.status);
        CHECK(file.Close());
    }

    void MakeFolder(StringView relative) const {
        const String path = Path(relative);
        CHECK(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(),
                                          path.View().ByteCount()));
    }

    // 파일 내용이다. 없으면 "<missing>"이다.
    String Read(StringView relative) const {
        Array<uint8> bytes(TextAllocator());
        bool existed = false;
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), Path(relative).View(), 1u << 20, bytes,
                            existed));
        String text(TextAllocator());
        CHECK(text.TryAssign(
            existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                    : StringView("<missing>")));
        return text;
    }

    char root[160]{};
    usize length = 0;
};

// 명령 출력을 모은다.
struct CapturedOutput {
    CapturedOutput() : out(TextAllocator()), err(TextAllocator()) {
    }

    static Result<void> Write(void* context, CommandletStream stream, StringView text) noexcept {
        auto& self = *static_cast<CapturedOutput*>(context);
        return (stream == CommandletStream::Output ? self.out : self.err).TryAppend(text);
    }

    String out;
    String err;
};

// 명령을 부르고 종료 코드를 돌려준다.
int32 RunCommand(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextSyncCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// `--root=<scratch>`다.
String RootArgument(const CommandScratch& scratch,
                    StringView option = "--root=", StringView relative = StringView()) {
    String argument(TextAllocator());
    CHECK(argument.TryAssign(option));
    CHECK(argument.TryAppend(scratch.View()));
    if (!relative.IsEmpty()) {
        CHECK(argument.TryAppend("/"));
        CHECK(argument.TryAppend(relative));
    }

    return argument;
}

// 엔진·엔진 플러그인·프로젝트·프로젝트 플러그인과 제외 규칙을 담은 저장소 꼴이다.
void MakeRepository(const CommandScratch& scratch) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Config");
    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello\");\nauto b = Invariant(\"id\");\n");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Notes.txt", "Loc(\"Alpha.Txt\", \"no\")\n");
    scratch.Write("Core/Source/Runtime/Alpha/Tests/AlphaTests.cpp",
                  "auto t = Loc(\"Alpha.Test\", \"Test\");\n");
    scratch.Write("Core/Source/Runtime/Alpha/Nested/Nested.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Nested/Private/Nested.inl",
                  "auto n = Loc(\"Nested.Text\", \"Nested\");\n");
    scratch.Write("Engine/Source/ThirdParty/Lib/Lib.Build.cs", rules);
    scratch.Write("Engine/Source/ThirdParty/Lib/Lib.cpp", "auto l = Loc(\"Lib.Text\", \"Lib\");\n");
    scratch.Write("Engine/Source/Editor/Beta/Beta.Build.cs", rules);
    scratch.Write("Engine/Source/Editor/Beta/Public/Beta.h",
                  "inline Text Title() { return Loc(\"Beta.Title\", \"{Count, plural, one {# item} "
                  "other {# items}}\"); }\n");
    scratch.Write("Engine/Source/Editor/Beta/Extras/Other.cpp",
                  "auto o = Loc(\"Beta.Extra\", \"Extra\");\n");
    scratch.Write("Programs/TextBench/TextBench.Build.cs", rules);
    scratch.Write("Programs/TextBench/Private/Main.cpp", "auto x = Loc(Keys::key, \"x\");\n");
    scratch.Write("Programs/ToolTests/ToolTests.Build.cs", rules);
    scratch.Write("Programs/ToolTests/ToolTests.cpp", "auto s = Loc(\"ToolTests.X\", \"x\");\n");
    scratch.Write("Engine/Source/Editor/BetaTestFixtures/BetaTestFixtures.Build.cs", rules);
    scratch.Write("Engine/Source/Editor/BetaTestFixtures/Fixture.cpp",
                  "auto f = Loc(\"Fixture.X\", \"x\");\n");
    scratch.Write("Programs/Tool/Tool.Build.cs", rules);
    scratch.Write("Programs/Tool/Private/Mac/Main.mm", "auto r = Loc(\"Tool.Run\", \"Run\");\n");
    scratch.Write("Engine/Plugins/Group/Zed/Zed.rocksplugin", "{}\n");
    scratch.Write("Engine/Plugins/Group/Zed/Source/ZedMod/ZedMod.Build.cs", rules);
    scratch.Write("Engine/Plugins/Group/Zed/Source/ZedMod/ZedMod.cpp",
                  "auto z = Loc(\"Zed.Name\", \"Zed\");\n");
    scratch.Write("Engine/Plugins/Zgroup/Aplug/Aplug.rocksplugin", "{}\n");
    scratch.Write("Engine/Plugins/Zgroup/Aplug/Source/AMod/AMod.Build.cs", rules);
    scratch.Write("Engine/Plugins/Zgroup/Aplug/Source/AMod/A.cpp",
                  "auto a = Loc(\"Ap.Name\", \"Ap\");\n");
    scratch.Write("Engine/Plugins/Group/Odd/Other.rocksplugin", "{}\n");
    scratch.Write("Engine/Plugins/Group/Odd/Source/OddMod/OddMod.Build.cs", rules);
    scratch.Write("Engine/Plugins/Group/Odd/Source/OddMod/Odd.cpp",
                  "auto d = Loc(\"Odd.X\", \"x\");\n");
    scratch.Write("Proj/Source/Game/Game.Build.cs", rules);
    scratch.Write("Proj/Source/Game/Game.cpp", "auto g = Loc(\"Game.Start\", \"Start\");\n");
    scratch.Write("Proj/Plugins/Pp/Pp.rocksplugin", "{}\n");
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/PpMod.Build.cs", rules);
    scratch.Write("Proj/Plugins/Pp/Source/PpMod/Pp.cpp", "auto p = Loc(\"Pp.X\", \"X\");\n");
}

} // namespace

TEST(TextSyncCommand_FindsModulesAndWritesFiles) {
    CommandScratch scratch;
    MakeRepository(scratch);
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", "Proj");
    const StringView args[] = {root.View(), project.View(), Today};
    CapturedOutput first;
    CHECK(RunCommand(Span<const StringView>(args), first) == TextSyncCommandSuccess);
    CHECK(first.err.View().IsEmpty());
    CHECK(first.out.View() ==
          "wrote Engine/Content/Localization/en/Alpha.json5\n"
          "wrote Engine/Content/Localization/en/Beta.json5\n"
          "wrote Engine/Content/Localization/en/Nested.json5\n"
          "wrote Engine/Content/Localization/en/Tool.json5\n"
          "wrote Engine/Content/Localization/ko/Alpha.json5\n"
          "wrote Engine/Content/Localization/ko/Beta.json5\n"
          "wrote Engine/Content/Localization/ko/Nested.json5\n"
          "wrote Engine/Content/Localization/ko/Tool.json5\n"
          "wrote Engine/Plugins/Zgroup/Aplug/Content/Localization/en/AMod.json5\n"
          "wrote Engine/Plugins/Group/Zed/Content/Localization/en/ZedMod.json5\n"
          "wrote Content/Localization/en/Game.json5\n"
          "wrote Plugins/Pp/Content/Localization/en/PpMod.json5\n"
          "Engine/Content/Localization ko: added 4, needs-review 0, renamed 0, "
          "retired 0, dropped 0, revived 0\n"
          "text-sync: 8 modules, 8 texts, 12 written, 0 removed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Beta.json5")
              .View()
              .Contains("\"args\": {\n        \"Count\": \"number\"\n      }"));

    // 그대로면 --check가 바뀜 없음으로 끝난다. 경고(줄 없는 진단)는 알리되 종료 코드는 0이다.
    scratch.MakeFolder("Engine/Content/Localization/ko_KR");
    const StringView checkArgs[] = {root.View(), project.View(), Today, "--check"};
    CapturedOutput same;
    CHECK(RunCommand(Span<const StringView>(checkArgs), same) == TextSyncCommandSuccess);
    constexpr StringView folderWarning =
        "Engine/Content/Localization/ko_KR: warning: the folder name is not a normalized culture "
        "tag; it is not synchronized (and not read at run time)\n";
    CHECK(same.err.View() == folderWarning);
    CHECK(same.out.View() == "text-sync: 8 modules, 8 texts, 0 written, 0 removed\n");

    // 원문을 바꾸면 --check는 쓸 파일을 알리고 1로 끝나며 파일은 그대로다.
    const String before = scratch.Read("Engine/Content/Localization/en/Alpha.json5");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello there\");\n");
    CapturedOutput changed;
    CHECK(RunCommand(Span<const StringView>(checkArgs), changed) == TextSyncCommandFailed);
    CHECK(changed.out.View() == "would write Engine/Content/Localization/en/Alpha.json5\n"
                                "text-sync: 8 modules, 8 texts, 1 written, 0 removed\n");
    String expectedErr(TextAllocator());
    CHECK(expectedErr.TryAssign(folderWarning));
    CHECK(expectedErr.TryAppend(
        "text-sync: the translation files do not match the code; run text-sync\n"));
    CHECK(changed.err.View() == expectedErr.View());
    CHECK(scratch.Read("Engine/Content/Localization/en/Alpha.json5").View() == before.View());
}

TEST(TextSyncCommand_ErrorsChangeNothing) {
    CommandScratch scratch;
    MakeRepository(scratch);
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), Today};
    CapturedOutput first;
    CHECK(RunCommand(Span<const StringView>(args), first) == TextSyncCommandSuccess);
    const String english = scratch.Read("Engine/Content/Localization/en/Alpha.json5");
    const String korean = scratch.Read("Engine/Content/Localization/ko/Alpha.json5");
    CHECK(korean.View().Contains("Alpha.Hello"));

    // lexer 오류가 있으면 동기화하지 않는다: 읽지 못한 파일의 키가 사라진 것으로 보고 번역을
    // 은퇴시키지 않는다.
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp", "auto b = Loc(name, \"x\");\n");
    CapturedOutput scanned;
    CHECK(RunCommand(Span<const StringView>(args), scanned) == TextSyncCommandFailed);
    CHECK(scanned.out.View().IsEmpty());
    CHECK(scanned.err.View() ==
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:1:14: error: argument 1 (key) of Loc is "
          "not a string literal\n"
          "text-sync: 1 errors in code texts; no file was changed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Alpha.json5").View() == english.View());
    CHECK(scratch.Read("Engine/Content/Localization/ko/Alpha.json5").View() == korean.View());
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello\");\n");

    // 같은 키 다른 원문은 동기화 진단이다(모든 자리 — domain 이름 순).
    scratch.Write("Core/Source/Runtime/Alpha/Private/Bad.cpp",
                  "auto b = Loc(\"Nested.Text\", \"Other\");\n");
    CapturedOutput merged;
    CHECK(RunCommand(Span<const StringView>(args), merged) == TextSyncCommandFailed);
    CHECK(merged.out.View().IsEmpty());
    CHECK(merged.err.View().StartsWith(
        "Core/Source/Runtime/Alpha/Private/Bad.cpp:1:10: error: text key 'Nested.Text' is used "
        "with different source texts",
        StringComparison::CaseSensitive));
    CHECK(merged.err.View().Contains(
        "Core/Source/Runtime/Alpha/Nested/Private/Nested.inl:1:10: error: "));
    CHECK(merged.err.View().EndsWith(
        "text-sync: 2 errors in the texts or translation files; no file was changed\n",
        StringComparison::CaseSensitive));
    CHECK(scratch.Read("Engine/Content/Localization/en/Alpha.json5").View() == english.View());
    CHECK(scratch.Read("Engine/Content/Localization/ko/Alpha.json5").View() == korean.View());
}

TEST(TextSyncCommand_UsageErrors) {
    CommandScratch scratch;
    MakeRepository(scratch);
    const String root = RootArgument(scratch);
    const String noEngine = RootArgument(scratch, "--root=", "Proj");
    const String noProject = RootArgument(scratch, "--project=", "NoSuchProject");
    const StringView unknown[] = {root.View(), Today, "--force"};
    const StringView twice[] = {root.View(), Today, "--check", "--check"};
    const StringView rootTwice[] = {root.View(), root.View(), Today};
    const StringView missingProject[] = {root.View(), noProject.View(), Today};
    const StringView badDate[] = {root.View(), "--date=2026-02-30"};
    const StringView emptyValue[] = {root.View(), "--project="};
    const StringView missingEngine[] = {noEngine.View(), Today};
    const Span<const StringView> cases[] = {
        Span<const StringView>(unknown),       Span<const StringView>(twice),
        Span<const StringView>(rootTwice),     Span<const StringView>(badDate),
        Span<const StringView>(emptyValue),    Span<const StringView>(missingEngine),
        Span<const StringView>(missingProject)};
    for (const Span<const StringView> args : cases) {
        CapturedOutput captured;
        CHECK(RunCommand(args, captured) == TextSyncCommandUsage);
        CHECK(captured.out.View().IsEmpty());
        CHECK(captured.err.View().Contains("usage: text-sync"));
    }
}

// 저장소의 생성 원문 언어 파일이 지금 코드의 Loc 호출과 맞는다(Loc을 고친 뒤 text-sync를 돌렸다).
TEST(TextSyncCommand_RepositoryFilesMatchTheCode) {
    const StringView args[] = {Today, "--check"};
    CapturedOutput captured;
    CHECK(RunCommand(Span<const StringView>(args), captured) == TextSyncCommandSuccess);
    CHECK(captured.err.View().IsEmpty());
    if (!captured.err.View().IsEmpty()) {
        printf("%.*s%.*s", static_cast<int>(captured.out.View().ByteCount()),
               captured.out.View().Data(), static_cast<int>(captured.err.View().ByteCount()),
               captured.err.View().Data());
    }
}

} // namespace text_sync_command_tests_file
