#include <Core/Text/Json.h>
#include <TestSupport/FileLink.h>
#include <stdio.h>
#include "SparksToolsTestSupport.h"

// `sparks --json`·`ids --retire`·훑기의 링크 거부 시험이다(Docs/Design/ScriptRuntime/
// 36-EI6f4.ko.md 32.112절 f4-D1·f4-D2·f4-D3 — EI6f4a): JSON 줄의 순서·필드, 진단 위치·빠른 수정,
// result 필드, 사용법 오류, 은퇴 양성·음성(아무것도 쓰지 않음), 링크 거부.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_tools_json_retire_tests_file {

using namespace rocks::test::sparks_tools;

namespace {

constexpr StringView EngineSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object" },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

constexpr StringView FullManifest = "{ name: \"Game\", sparks: 1, profile: \"full\" }\n";

// 필드 셋(Lost는 뒤에서 지운다)을 가진 원문이다.
constexpr StringView DoorSource = R"(class Door : ScriptableComponent {
    @save var Open = false;
    @save var Lost = 1;
}
)";

// Lost를 지운 원문이다(manifest의 Lost 항목이 S1005가 된다).
constexpr StringView DoorWithoutLost = R"(class Door : ScriptableComponent {
    @save var Open = false;
}
)";

// Lost를 지우고 타입 오류를 더한 원문이다(모듈이 판정되지 않아 S1005가 나지 않는다).
constexpr StringView DoorBroken = R"(class Door : ScriptableComponent {
    @save var Open = false;
    fn Bad() { let x: int = true; }
}
)";

constexpr StringView LostEntry = "field:Game/Doors/Door.Door.Lost";
constexpr StringView LostKey = "Game/Doors/Door.Door.Lost";
constexpr StringView Lost2Entry = "field:Game/Doors/Door.Door.Lost2";
constexpr StringView Lost2Key = "Game/Doors/Door.Door.Lost2";

// Lost·Lost2를 가진 원문이다(DoorWithoutLost로 바꾸면 S1005가 둘 난다).
constexpr StringView DoorTwoLost = R"(class Door : ScriptableComponent {
    @save var Open = false;
    @save var Lost = 1;
    @save var Lost2 = 2;
}
)";

// 다른 모듈의 타입 오류다.
constexpr StringView OtherBroken = R"(fn Bad() {
    let x: int = true;
}
)";

// 둘째 패키지(Other)다.
constexpr StringView OtherManifest = "{ name: \"Other\", sparks: 1, profile: \"full\" }\n";

// 둘째 패키지의 Gate다(Lost를 지우면 S1005).
constexpr StringView GateSource = R"(class Gate : ScriptableComponent {
    @save var Open = false;
    @save var Lost = 1;
}
)";

constexpr StringView GateWithoutLost = R"(class Gate : ScriptableComponent {
    @save var Open = false;
}
)";

constexpr StringView GateLostEntry = "field:Other/Gates/Gate.Gate.Lost";
constexpr StringView GateLostKey = "Other/Gates/Gate.Gate.Lost";

// 출력의 줄을 나눈다(끝 LF 뒤 빈 줄은 없다).
Array<StringView> SplitLines(Allocator& allocator, StringView text) noexcept {
    Array<StringView> lines(allocator);
    usize begin = 0;
    for (usize at = 0; at < text.ByteCount(); ++at) {
        if (text.Data()[at] == '\n') {
            CHECK(lines.TryPushBack(StringView(text.Data() + begin, at - begin)));
            begin = at + 1;
        }
    }

    CHECK(begin == text.ByteCount()); // 마지막 줄도 LF로 끝난다
    return lines;
}

// JSON 줄 하나를 읽은 문서다.
class JsonLine final {
public:
    JsonLine(Allocator& allocator, StringView line) noexcept : document_(allocator) {
        parsed_ = document_.Parse(line).Succeeded() && document_.Root().IsObject();
    }

    bool Parsed() const noexcept {
        return parsed_;
    }

    StringView Text(StringView key) const noexcept {
        const JsonValue value = document_.Root().Find(key);
        return value.IsValid() && value.IsString() ? value.GetString() : StringView();
    }

    bool Has(StringView key) const noexcept {
        return document_.Root().Find(key).IsValid();
    }

    int64 Number(StringView key) const noexcept {
        const JsonValue value = document_.Root().Find(key);
        return value.IsValid() && value.IsNumber() && value.TryGetInt64()
                   ? value.TryGetInt64().Value()
                   : -1;
    }

    JsonValue Value(StringView key) const noexcept {
        return document_.Root().Find(key);
    }

private:
    JsonDocument document_;
    bool parsed_ = false;
};

bool ReadText(Allocator& allocator, StringView path, String& out) noexcept {
    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    Array<char> bytes(allocator);
    const bool ok = file.Size(size) && bytes.TryResize(static_cast<usize>(size)) &&
                    (size == 0 || file.ReadExact(bytes.Data(), bytes.Size()).status);
    const bool closed = static_cast<bool>(file.Close());
    return ok && closed && out.TryAssign(StringView(bytes.Data(), bytes.Size()));
}

// manifest의 (kind, name) 항목이 은퇴했는지다. 값 -1은 항목 없음.
int32 RetiredState(Allocator& allocator, StringView manifest, StringView kind,
                   StringView name) noexcept {
    JsonDocument document(allocator);
    if (!document.Parse(manifest).Succeeded()) {
        return -1;
    }

    const JsonValue entries = document.Root().Find("entries");
    for (usize index = 0; index < entries.Size(); ++index) {
        const JsonValue item = entries.At(index);
        if (item.Find("kind").GetString() == kind && item.Find("name").GetString() == name) {
            return item.Find("retired").GetBool() ? 1 : 0;
        }
    }

    return -1;
}

// Door 패키지를 쓰고 `ids`로 ID를 발급한 장면이다.
struct RetireScene {
    explicit RetireScene(Allocator& allocator) noexcept
        : allocator(allocator), temp(allocator), schema(allocator), folder(allocator),
          manifest(allocator), shown(allocator) {
    }

    bool Prepare(StringView source = DoorSource) noexcept {
        if (!temp.Write("Schema/Engine.sparkbind.json", EngineSchema) ||
            !temp.Write("Pkg/SparksPackage.json5", FullManifest) ||
            !temp.Write("Pkg/Doors/Door.spark", source)) {
            return false;
        }

        schema = temp.PathOf("Schema");
        folder = temp.PathOf("Pkg");
        manifest = temp.PathOf("Pkg/Game.rocksids.json");
        shown = Slashed(allocator, folder.View());
        const StringView arguments[] = {"ids", "--schema", schema.View(), folder.View()};
        BufferOutput output(allocator);
        return RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output) ==
               ExitSuccess;
    }

    bool WriteSource(StringView source) noexcept {
        return temp.Write("Pkg/Doors/Door.spark", source);
    }

    int32 Run(Span<const StringView> arguments, BufferOutput& output) noexcept {
        return RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output);
    }

    String ManifestText() noexcept {
        String text(allocator);
        CHECK(ReadText(allocator, manifest.View(), text));
        return text;
    }

    Allocator& allocator;
    TempFolder temp;
    String schema;
    String folder;
    String manifest;
    String shown;
};

} // namespace

TEST(SparksTools_JsonCheckWritesDiagnosticLines) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    // 파일 전체 진단(모듈 경로가 소문자 — S1108)도 둔다. 다른 패키지(Zed)에 두어 Pkg의
    // S1005는 은퇴할 수 있다(같은 패키지 모듈에 진단이 있으면 action이 없다 — 32.117).
    REQUIRE(scene.temp.Write("Zed/SparksPackage.json5", OtherManifest));
    REQUIRE(scene.temp.Write("Zed/lower.spark", "fn F() {}\n"));
    const String zed = scene.temp.PathOf("Zed");
    const StringView arguments[] = {
        "check", "--json", "--schema", scene.schema.View(), scene.folder.View(), zed.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitFailure);
    CHECK(output.error.IsEmpty());
    const Array<StringView> lines = SplitLines(allocator, output.output.View());
    REQUIRE(lines.Size() == 6);

    // 진행: load(모름), compile 경계 둘(모듈 둘).
    const JsonLine load(allocator, lines[0]);
    REQUIRE(load.Parsed());
    CHECK(load.Text("kind") == "progress");
    CHECK(load.Text("stage") == "load");
    CHECK(load.Number("done") == 0);
    CHECK(load.Number("total") == 0);
    const JsonLine compileBegin(allocator, lines[1]);
    CHECK(compileBegin.Text("stage") == "compile");
    CHECK(compileBegin.Number("done") == 0);
    CHECK(compileBegin.Number("total") == 2);
    const JsonLine compileEnd(allocator, lines[2]);
    CHECK(compileEnd.Text("stage") == "compile");
    CHECK(compileEnd.Number("done") == 2);

    // 진단은 경로 byte 순이다: Pkg/Game.rocksids.json(S1005) < Zed/lower.spark(S1108).
    const JsonLine lost(allocator, lines[3]);
    REQUIRE(lost.Parsed());
    CHECK(lost.Text("kind") == "diagnostic");
    CHECK(lost.Text("code") == "S1005");
    CHECK(lost.Text("name") == "data-id-lost");
    // path는 절대 경로·`/` 구분이다(TempFolder 뿌리는 작업 폴더 기준 상대 경로다).
    const StringView path = lost.Text("path");
    auto root = Path::Root(path);
    REQUIRE(root);
    CHECK(root.Value() != PathRoot::Relative);
    CHECK(path.EndsWith("/Pkg/Game.rocksids.json", StringComparison::CaseSensitive));
    bool backslash = false;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        backslash = backslash || path.Data()[at] == '\\';
    }

    CHECK(!backslash);
    CHECK(lost.Number("line") > 0);
    CHECK(lost.Number("column") > 0);
    CHECK(lost.Number("endLine") == lost.Number("line"));
    CHECK(lost.Number("endColumn") > lost.Number("column"));
    CHECK(!lost.Text("message").IsEmpty());
    CHECK(!lost.Text("explanation").IsEmpty());
    CHECK(!lost.Text("fix").IsEmpty());
    const JsonValue actions = lost.Value("actions");
    REQUIRE(actions.IsValid());
    REQUIRE(actions.IsArray());
    REQUIRE(actions.Size() == 1);
    CHECK(actions.At(0).Find("kind").GetString() == "retireId");
    CHECK(actions.At(0).Find("entry").GetString() == LostEntry);

    // 진단 범위가 manifest의 그 name 값이다(열은 code point, 끝은 닫는 따옴표 뒤).
    const String manifestText = scene.ManifestText();
    const Array<StringView> manifestLines = SplitLines(allocator, manifestText.View());
    REQUIRE(static_cast<usize>(lost.Number("line")) <= manifestLines.Size());
    const StringView line = manifestLines[static_cast<usize>(lost.Number("line")) - 1];
    const usize column = static_cast<usize>(lost.Number("column")) - 1;
    const usize width = static_cast<usize>(lost.Number("endColumn") - lost.Number("column"));
    REQUIRE(column + width <= line.ByteCount());
    StringBuilder<128> quoted(allocator);
    REQUIRE(quoted.TryAppendFormat("\"{}\"", LostKey));
    CHECK(StringView(line.Data() + column, width) == quoted.View());

    const JsonLine fileLevel(allocator, lines[4]);
    CHECK(fileLevel.Text("code") == "S1108");
    CHECK(!fileLevel.Has("line"));
    CHECK(!fileLevel.Has("column"));
    CHECK(!fileLevel.Has("endLine"));
    CHECK(!fileLevel.Has("endColumn"));
    CHECK(!fileLevel.Has("actions"));

    const JsonLine result(allocator, lines[5]);
    REQUIRE(result.Parsed());
    CHECK(result.Text("kind") == "result");
    CHECK(result.Text("command") == "check");
    CHECK(result.Number("diagnostics") == 2);
    CHECK(result.Number("modules") == 2);
    CHECK(result.Number("exit") == ExitFailure);
    CHECK(!result.Has("written"));
    CHECK(!result.Has("issued"));

    // 같은 명령의 글 출력에는 JSON이 없다.
    const StringView textArguments[] = {"check", "--schema", scene.schema.View(),
                                        scene.folder.View(), zed.View()};
    BufferOutput text(allocator);
    CHECK(scene.Run(textArguments, text) == ExitFailure);
    CHECK(text.output.View().StartsWith(scene.shown.View()));
    CHECK(text.output.View().EndsWith("2 errors in 2 modules\n", StringComparison::CaseSensitive));
}

// 진단 없이 본문에서 끝난 실패(출력 폴더 잠금)도 result를 쓰고, 그 exit가 1이다(ScriptRuntime
// 36장 32.120절 M1 — 진단 수로는 성공과 가를 수 없다).
TEST(SparksTools_JsonBuildResultCarriesTheExitCode) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.temp.Write("Out/Modules/.lock", ""));
    // 잠금은 관리 출력(`--program`)일 때만 잡는다.
    const String out = scene.temp.PathOf("Out/Modules");
    const String program = scene.temp.PathOf("Out/Program.sparkprogram.json");
    const StringView arguments[] = {
        "build",    "--json",    "--schema",     scene.schema.View(), "--out",
        out.View(), "--program", program.View(), scene.folder.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitFailure);
    CHECK(output.error.View().Contains("another Sparks compile is using the folder"));
    const Array<StringView> lines = SplitLines(allocator, output.output.View());
    REQUIRE(!lines.IsEmpty());
    const JsonLine result(allocator, lines[lines.Size() - 1]);
    REQUIRE(result.Parsed());
    CHECK(result.Text("kind") == "result");
    CHECK(result.Text("command") == "build");
    CHECK(result.Number("diagnostics") == 0);
    CHECK(result.Number("exit") == ExitFailure);
}

TEST(SparksTools_JsonBuildReportsWritesAndProgram) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    const String out = scene.temp.PathOf("Out/Modules");
    const String program = scene.temp.PathOf("Out/Program.sparkprogram.json");
    const StringView arguments[] = {
        "build",    "--json",    "--schema",     scene.schema.View(), "--out",
        out.View(), "--program", program.View(), scene.folder.View()};
    for (uint32 round = 0; round < 2; ++round) {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitSuccess);
        CHECK(output.error.IsEmpty());
        const Array<StringView> lines = SplitLines(allocator, output.output.View());
        // load, compile ×2, write 0/1·1/1, result.
        REQUIRE(lines.Size() == 6);
        const JsonLine writeBegin(allocator, lines[3]);
        CHECK(writeBegin.Text("stage") == "write");
        CHECK(writeBegin.Number("done") == 0);
        CHECK(writeBegin.Number("total") == 1);
        const JsonLine writeEnd(allocator, lines[4]);
        CHECK(writeEnd.Text("stage") == "write");
        CHECK(writeEnd.Number("done") == 1);
        const JsonLine result(allocator, lines[5]);
        CHECK(result.Text("command") == "build");
        CHECK(result.Number("diagnostics") == 0);
        CHECK(result.Number("modules") == 1);
        CHECK(result.Number("exit") == ExitSuccess);
        CHECK(result.Number("written") == (round == 0 ? 1 : 0));
        CHECK(result.Text("program") ==
              (round == 0 ? StringView("changed") : StringView("unchanged")));
        CHECK(result.Number("removed") == 0);
        CHECK(!result.Has("issued"));
    }

    // 진단이 있는 build는 진단과 written 0의 result다.
    REQUIRE(scene.WriteSource(DoorBroken));
    BufferOutput broken(allocator);
    CHECK(scene.Run(arguments, broken) == ExitFailure);
    const Array<StringView> lines = SplitLines(allocator, broken.output.View());
    // load, compile ×2, 진단(하나 이상 — 수는 컴파일러가 정한다), result. write 단계는 없다.
    REQUIRE(lines.Size() >= 5);
    const usize diagnostics = lines.Size() - 4;
    for (usize index = 3; index < lines.Size() - 1; ++index) {
        const JsonLine diagnostic(allocator, lines[index]);
        CHECK(diagnostic.Text("kind") == "diagnostic");
        CHECK(!diagnostic.Has("actions"));
    }

    const JsonLine result(allocator, lines[lines.Size() - 1]);
    CHECK(result.Text("kind") == "result");
    CHECK(result.Number("diagnostics") == static_cast<int64>(diagnostics));
    CHECK(result.Number("written") == 0);
    CHECK(!result.Has("program"));
}

TEST(SparksTools_JsonAndRetireUsage) {
    SystemAllocator allocator;
    struct Case {
        StringView first;
        StringView second;
        StringView third;
        StringView message;
    };
    const Case cases[] = {
        {"dump", "--ast", "--json", "'--json' is only for 'check', 'build' and 'ids'"},
        {"check", "--json", "--json", "'--json' is given twice"},
        {"check", "--retire", "field:A/B.C.D", "'--retire' is only for 'ids'"},
        {"ids", "--retire", "Game/B.C.D", "'--retire' needs <kind>:<name>"},
        {"ids", "--retire", "rpc:Game/B.C.D", "'--retire' needs <kind>:<name>"},
        {"ids", "--retire", "field:", "'--retire' needs <kind>:<name>"},
    };
    for (const Case& entry : cases) {
        const StringView arguments[] = {entry.first, entry.second, entry.third, "Pkg"};
        BufferOutput output(allocator);
        CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output) ==
              ExitUsage);
        CHECK(output.output.IsEmpty());
        StringBuilder<256> expected(allocator);
        REQUIRE(expected.TryAppendFormat("sparks: {}", entry.message));
        CHECK(output.error.View().StartsWith(expected.View()));
    }

    const StringView twice[] = {"ids", "--retire", LostEntry, "--retire", LostEntry, "Pkg"};
    BufferOutput output(allocator);
    CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), twice, output) == ExitUsage);
    CHECK(output.error.View().StartsWith("sparks: '--retire' names one ID twice"));
}

TEST(SparksTools_IdsRetiresLostId) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", LostKey) == 0);
    REQUIRE(scene.WriteSource(DoorWithoutLost));

    // 은퇴 없는 ids는 S1005로 멈춘다(지금 그대로).
    const StringView plain[] = {"ids", "--schema", scene.schema.View(), scene.folder.View()};
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(plain, output) == ExitFailure);
        CHECK(output.output.View().EndsWith("1 errors in 1 modules\n",
                                            StringComparison::CaseSensitive));
    }

    const StringView arguments[] = {"ids",      "--retire",          LostEntry,
                                    "--schema", scene.schema.View(), scene.folder.View()};
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitSuccess);
        CHECK(output.error.IsEmpty());
        // 고친 S1005는 출력에서 빠진다.
        StringBuilder<512> expected(allocator);
        REQUIRE(expected.TryAppendFormat(
            "0 errors in 1 modules\n{}/Game.rocksids.json: 0 new, 0 renamed, 1 retired\n",
            scene.shown.View()));
        CHECK(output.output.View() == expected.View());
    }

    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", LostKey) == 1);
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field",
                       "Game/Doors/Door.Door.Open") == 0);
    {
        const StringView check[] = {"check", "--schema", scene.schema.View(), scene.folder.View()};
        BufferOutput output(allocator);
        CHECK(scene.Run(check, output) == ExitSuccess);
        CHECK(output.output.View() == "0 errors in 1 modules\n");
    }

    // 이미 은퇴한 항목은 거부한다(쓰지 않는다).
    {
        const String before = scene.ManifestText();
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitFailure);
        CHECK(output.output.IsEmpty());
        CHECK(output.error.View().EndsWith(
            "Game.rocksids.json: cannot retire field Game/Doors/Door.Door.Lost: it is already "
            "retired\n",
            StringComparison::CaseSensitive));
        CHECK(scene.ManifestText().View() == before.View());
    }
}

TEST(SparksTools_IdsRetireJsonResult) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    const StringView arguments[] = {"ids",
                                    "--json",
                                    "--retire",
                                    LostEntry,
                                    "--schema",
                                    scene.schema.View(),
                                    scene.folder.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitSuccess);
    const Array<StringView> lines = SplitLines(allocator, output.output.View());
    // load, compile ×2, issue 0/1·1/1, result(고친 S1005는 diagnostic 줄이 없다).
    REQUIRE(lines.Size() == 6);
    const JsonLine issueBegin(allocator, lines[3]);
    CHECK(issueBegin.Text("stage") == "issue");
    CHECK(issueBegin.Number("done") == 0);
    CHECK(issueBegin.Number("total") == 1);
    const JsonLine issueEnd(allocator, lines[4]);
    CHECK(issueEnd.Number("done") == 1);
    const JsonLine result(allocator, lines[5]);
    CHECK(result.Text("command") == "ids");
    CHECK(result.Number("diagnostics") == 0);
    CHECK(result.Number("exit") == ExitSuccess);
    CHECK(result.Number("issued") == 0);
    CHECK(result.Number("renamed") == 0);
    CHECK(result.Number("retired") == 1);
}

TEST(SparksTools_IdsRetireRefusals) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    const String before = scene.ManifestText();
    struct Case {
        StringView entry;
        StringView reason;
    };
    const Case cases[] = {
        {"field:Game/Doors/Door.Door.Nope", "there is no such entry"},
        {"subobject:Game/Doors/Door.Door.Lost", "there is no such entry"},
        {"field:Game/Doors/Door.Door.Open",
         "it is not reported as lost (still declared, named by @formerly, or its module has "
         "errors)"},
        {"field:Other/Doors/Door.Door.Lost", "there is no such entry"},
    };
    for (const Case& entry : cases) {
        // 맞는 항목과 함께 주어도 하나가 틀리면 아무것도 쓰지 않는다.
        const StringView arguments[] = {
            "ids",       "--retire", LostEntry,           "--retire",
            entry.entry, "--schema", scene.schema.View(), scene.folder.View()};
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitFailure);
        CHECK(output.output.IsEmpty());
        StringBuilder<512> expected(allocator);
        usize colon = 0;
        while (entry.entry.Data()[colon] != ':') {
            ++colon;
        }

        REQUIRE(expected.TryAppendFormat(
            "cannot retire {} {}: {}\n", StringView(entry.entry.Data(), colon),
            StringView(entry.entry.Data() + colon + 1, entry.entry.ByteCount() - colon - 1),
            entry.reason));
        CHECK(output.error.View().EndsWith(expected.View(), StringComparison::CaseSensitive));
        CHECK(scene.ManifestText().View() == before.View());
    }

    // 모듈에 다른 오류가 있으면 판정하지 않아 S1005가 없다 — 은퇴할 수 없다.
    REQUIRE(scene.WriteSource(DoorBroken));
    const StringView broken[] = {"ids",      "--retire",          LostEntry,
                                 "--schema", scene.schema.View(), scene.folder.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(broken, output) == ExitFailure);
    CHECK(output.error.View().EndsWith("it is not reported as lost (still declared, named by "
                                       "@formerly, or its module has errors)\n",
                                       StringComparison::CaseSensitive));
    CHECK(scene.ManifestText().View() == before.View());
}

TEST(SparksTools_WalkRefusesLinks) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.temp.Write("Elsewhere/Extra.spark", "fn G() {}\n"));
    const String target = scene.temp.PathOf("Elsewhere");
    const String folderLink = scene.temp.PathOf("Pkg/Linked");
    const test::FileLinkResult folderMade =
        test::CreateDirectoryLink(folderLink.CStr(), target.CStr());
    if (folderMade == test::FileLinkResult::Unavailable) {
        printf("NOTE: SparksTools_WalkRefusesLinks: links cannot be made on this host\n");
        return;
    }

    REQUIRE(folderMade == test::FileLinkResult::Created);
    const StringView arguments[] = {"check", "--schema", scene.schema.View(), scene.folder.View()};
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitFailure);
        CHECK(output.output.IsEmpty());
        StringBuilder<512> expected(allocator);
        REQUIRE(expected.TryAppendFormat(
            "{}/Linked: the Sparks tools do not follow links inside a Sparks package\n",
            scene.shown.View()));
        CHECK(output.error.View() == expected.View());
    }

    // 숨은 이름의 링크는 보지 않는다.
    const String hidden = scene.temp.PathOf("Pkg/.cache");
    REQUIRE(platform::PhysicalFileSystem().Move(folderLink.Data(), folderLink.ByteCount(),
                                                hidden.Data(), hidden.ByteCount(), false));
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitSuccess);
    }

    // 파일 링크(`.spark`)도 거부한다.
    const String source = scene.temp.PathOf("Pkg/Doors/Door.spark");
    const String fileLink = scene.temp.PathOf("Pkg/Doors/Alias.spark");
    const test::FileLinkResult fileMade = test::CreateFileLink(fileLink.CStr(), source.CStr());
    if (fileMade == test::FileLinkResult::Unavailable) {
        printf("NOTE: SparksTools_WalkRefusesLinks: file links cannot be made on this host\n");
        return;
    }

    REQUIRE(fileMade == test::FileLinkResult::Created);
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitFailure);
    StringBuilder<512> expected(allocator);
    REQUIRE(expected.TryAppendFormat(
        "{}/Doors/Alias.spark: the Sparks tools do not follow links inside a Sparks package\n",
        scene.shown.View()));
    CHECK(output.error.View() == expected.View());
}

TEST(SparksTools_WalkNotesLinksOutsidePackages) {
    SystemAllocator allocator;
    TempFolder temp(allocator);
    REQUIRE(temp.Write("Schema/Engine.sparkbind.json", EngineSchema));
    REQUIRE(temp.Write("Proj/Scripts/SparksPackage.json5", FullManifest));
    REQUIRE(temp.Write("Proj/Scripts/Doors/Door.spark", DoorWithoutLost));
    // 따라가면 패키지 밖 모듈 오류가 나는 폴더다(링크를 따라가지 않음을 보인다).
    REQUIRE(temp.Write("Elsewhere/Extra.spark", "fn G() {}\n"));
    const String target = temp.PathOf("Elsewhere");
    const String link = temp.PathOf("Proj/Content");
    const test::FileLinkResult made = test::CreateDirectoryLink(link.CStr(), target.CStr());
    if (made == test::FileLinkResult::Unavailable) {
        printf("NOTE: SparksTools_WalkNotesLinksOutsidePackages: links cannot be made on this "
               "host\n");
        return;
    }

    REQUIRE(made == test::FileLinkResult::Created);
    const String schema = temp.PathOf("Schema");
    const String project = temp.PathOf("Proj");
    const StringView arguments[] = {"check", "--schema", schema.View(), project.View()};
    BufferOutput output(allocator);
    CHECK(RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output) == ExitSuccess);
    CHECK(output.output.View() == "0 errors in 1 modules\n");
    const String shown = Slashed(allocator, project.View());
    StringBuilder<512> expected(allocator);
    REQUIRE(expected.TryAppendFormat(
        "sparks: note: {}/Content: a link outside the Sparks packages is not followed\n",
        shown.View()));
    CHECK(output.error.View() == expected.View());
}

TEST(SparksTools_IdsRetireWithOtherDiagnostics) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare(DoorTwoLost));
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    // 다른 패키지 모듈의 타입 오류(Door 모듈은 오류 없이 판정되어 S1005 둘이 난다 — 같은 패키지의
    // 오류는 은퇴를 막는다, SparksTools_IdsRetireRefusesWithErrorsInItsPackage).
    REQUIRE(scene.temp.Write("Broken/SparksPackage.json5", OtherManifest));
    REQUIRE(scene.temp.Write("Broken/Other.spark", OtherBroken));
    const String broken = scene.temp.PathOf("Broken");
    const String before = scene.ManifestText();

    // 쓰기 실패(잠금)면 은퇴하지 않았으므로 그 S1005가 출력에 남는다.
    REQUIRE(scene.temp.Write("Pkg/Game.rocksids.json.lock", ""));
    const StringView arguments[] = {"ids",
                                    "--json",
                                    "--retire",
                                    LostEntry,
                                    "--schema",
                                    scene.schema.View(),
                                    scene.folder.View(),
                                    broken.View()};
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitFailure);
        CHECK(output.error.View().Contains("the manifest is locked by another tool"));
        CHECK(scene.ManifestText().View() == before.View());
        const Array<StringView> lines = SplitLines(allocator, output.output.View());
        usize lost = 0;
        usize diagnostics = 0;
        for (const StringView line : lines) {
            const JsonLine parsed(allocator, line);
            diagnostics += parsed.Text("kind") == "diagnostic" ? 1 : 0;
            lost += parsed.Text("code") == "S1005" ? 1 : 0;
        }

        CHECK(lost == 2);
        const JsonLine result(allocator, lines[lines.Size() - 1]);
        CHECK(result.Text("kind") == "result");
        CHECK(result.Number("diagnostics") == static_cast<int64>(diagnostics));
        CHECK(result.Number("retired") == 0);
        CHECK(result.Number("issued") == 0);
    }

    REQUIRE(platform::PhysicalFileSystem().Delete(
        scene.temp.PathOf("Pkg/Game.rocksids.json.lock").Data(),
        scene.temp.PathOf("Pkg/Game.rocksids.json.lock").ByteCount()));

    // 은퇴는 남은 진단과 무관하게 쓴다(종료 1 — 남은 진단, 발급은 하지 않는다).
    {
        BufferOutput output(allocator);
        CHECK(scene.Run(arguments, output) == ExitFailure);
        CHECK(output.error.IsEmpty());
        const Array<StringView> lines = SplitLines(allocator, output.output.View());
        usize lost = 0;
        usize diagnostics = 0;
        for (const StringView line : lines) {
            const JsonLine parsed(allocator, line);
            if (parsed.Text("kind") == "diagnostic") {
                ++diagnostics;
                lost += parsed.Text("code") == "S1005" ? 1 : 0;
                CHECK(!parsed.Text("message").Contains("Door.Door.Lost'"));
            }
        }

        CHECK(lost == 1); // Lost2만 남는다
        const JsonLine result(allocator, lines[lines.Size() - 1]);
        CHECK(result.Number("diagnostics") == static_cast<int64>(diagnostics));
        CHECK(result.Number("retired") == 1);
        CHECK(result.Number("issued") == 0);
    }

    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", LostKey) == 1);
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", Lost2Key) == 0);
}

TEST(SparksTools_IdsRetiresTwoLostIds) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare(DoorTwoLost));
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    const StringView arguments[] = {
        "ids",     "--retire", Lost2Entry,          "--retire",
        LostEntry, "--schema", scene.schema.View(), scene.folder.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitSuccess);
    StringBuilder<512> expected(allocator);
    REQUIRE(expected.TryAppendFormat(
        "0 errors in 1 modules\n{}/Game.rocksids.json: 0 new, 0 renamed, 2 retired\n",
        scene.shown.View()));
    CHECK(output.output.View() == expected.View());
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", LostKey) == 1);
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", Lost2Key) == 1);

    // 할 일이 없는 ids --json의 result도 발급 수(0)를 싣는다.
    const StringView again[] = {"ids", "--json", "--schema", scene.schema.View(),
                                scene.folder.View()};
    BufferOutput json(allocator);
    CHECK(scene.Run(again, json) == ExitSuccess);
    const Array<StringView> lines = SplitLines(allocator, json.output.View());
    const JsonLine result(allocator, lines[lines.Size() - 1]);
    CHECK(result.Text("command") == "ids");
    CHECK(result.Number("issued") == 0);
    CHECK(result.Number("renamed") == 0);
    CHECK(result.Number("retired") == 0);
}

TEST(SparksTools_IdsRetireRefusesWithErrorsInItsPackage) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.WriteSource(DoorWithoutLost));
    // 같은 패키지 모듈에 오류가 있으면 그 모듈의 `@formerly`가 판정되지 않으므로(옮긴 선언일 수
    // 있다) S1005가 나도 은퇴하지 않는다(32.116절 M1).
    REQUIRE(scene.temp.Write("Pkg/Other.spark", OtherBroken));
    const String before = scene.ManifestText();
    const StringView arguments[] = {"ids",      "--retire",          LostEntry,
                                    "--schema", scene.schema.View(), scene.folder.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitFailure);
    StringBuilder<512> expected(allocator);
    REQUIRE(expected.TryAppendFormat(
        "{}/Game.rocksids.json: cannot retire field {}: a module of its package has errors (an "
        "@formerly there is not judged)\n",
        scene.shown.View(), LostKey));
    CHECK(output.error.View() == expected.View());
    CHECK(scene.ManifestText().View() == before.View());

    // 거부될 은퇴는 빠른 수정으로 내놓지 않는다(32.117절 S2): S1005에 actions가 없다.
    const StringView check[] = {"check", "--json", "--schema", scene.schema.View(),
                                scene.folder.View()};
    BufferOutput json(allocator);
    CHECK(scene.Run(check, json) == ExitFailure);
    usize lost = 0;
    for (const StringView line : SplitLines(allocator, json.output.View())) {
        const JsonLine parsed(allocator, line);
        if (parsed.Text("code") == "S1005") {
            ++lost;
            CHECK(!parsed.Has("actions"));
        }
    }

    CHECK(lost == 1);
}

TEST(SparksTools_IdsRetirePartialWriteReopensUnwritten) {
    SystemAllocator allocator;
    RetireScene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.temp.Write("Gates/SparksPackage.json5", OtherManifest));
    REQUIRE(scene.temp.Write("Gates/Gates/Gate.spark", GateSource));
    const String gates = scene.temp.PathOf("Gates");
    const String gateManifest = scene.temp.PathOf("Gates/Other.rocksids.json");
    {
        const StringView issue[] = {"ids", "--schema", scene.schema.View(), scene.folder.View(),
                                    gates.View()};
        BufferOutput output(allocator);
        REQUIRE(scene.Run(issue, output) == ExitSuccess);
    }

    REQUIRE(scene.WriteSource(DoorWithoutLost));
    REQUIRE(scene.temp.Write("Gates/Gates/Gate.spark", GateWithoutLost));
    // 쓰기는 manifest 진단 경로 byte 순이라 Gates/…가 Pkg/… 앞이다. 뒤에 쓰는 Pkg manifest를 잠가
    // 앞 Gates만 쓰이게 한다.
    REQUIRE(scene.temp.Write("Pkg/Game.rocksids.json.lock", ""));
    const StringView arguments[] = {
        "ids",         "--json",   "--retire",          LostEntry,           "--retire",
        GateLostEntry, "--schema", scene.schema.View(), scene.folder.View(), gates.View()};
    BufferOutput output(allocator);
    CHECK(scene.Run(arguments, output) == ExitFailure);
    CHECK(output.error.View().Contains("the manifest is locked by another tool"));
    const Array<StringView> lines = SplitLines(allocator, output.output.View());
    usize diagnostics = 0;
    for (const StringView line : lines) {
        const JsonLine parsed(allocator, line);
        if (parsed.Text("kind") == "diagnostic") {
            ++diagnostics;
            // 쓴 Gates의 S1005는 닫히고 쓰지 못한 Door의 S1005만 다시 열린다.
            CHECK(parsed.Text("code") == "S1005");
            CHECK(parsed.Text("message").Contains("Door.Door.Lost"));
        }
    }

    CHECK(diagnostics == 1);
    const JsonLine result(allocator, lines[lines.Size() - 1]);
    CHECK(result.Number("diagnostics") == 1);
    CHECK(result.Number("retired") == 1);
    String gateText(allocator);
    REQUIRE(ReadText(allocator, gateManifest.View(), gateText));
    CHECK(RetiredState(allocator, gateText.View(), "field", GateLostKey) == 1);
    CHECK(RetiredState(allocator, scene.ManifestText().View(), "field", LostKey) == 0);
}

} // namespace sparks_tools_json_retire_tests_file
