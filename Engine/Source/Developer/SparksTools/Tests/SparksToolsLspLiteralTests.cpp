#include "SparksToolsLspTestSupport.h"

// 언어 서버의 검증 리터럴 인자 시험이다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.8절 h3-D1–D3):
// 이름 자동완성(종류·접두·기대 타입 거르기·`@cvar`·사전 절 없음·리터럴이 아닌 자리·textEdit 범위),
// 에셋 경로 자동완성(29.34절 c5-D4: 기대 타입·조상 타입·대소문자 무시 접두·기대 타입 없음)과
// 태그 redirect 수정(범위·적용 뒤 깨끗함·`context.only`), 할당 실패. 사전은 시험 schema 폴더의
// `Engine.sparkdict.json`이다(SparksTestHost/Schema).
using namespace rocks;
namespace sparks_tools_lsp_literal_tests_file {

using namespace rocks::test::sparks_lsp;

namespace {

// 자동완성 사례 하나: 원문의 `|`가 커서 자리다(지우고 보낸다).
struct LspLiteralCase {
    StringView label;
    StringView text;
};

// `@cvar` 필드(스크립트 정의) — game.door.speed는 사전에도 있는 같은 타입 이름이다.
#define LSP_LITERAL_KNOBS                                                                          \
    "open class Knobs : WorldService {\n"                                                          \
    "    @cvar(\"game.local.rate\", Help: \"Rate\") var Rate = 1.5;\n"                             \
    "    @cvar(\"game.local.count\", Help: \"Count\") var Count = 2;\n"                            \
    "    @cvar(\"game.door.speed\", Help: \"Speed\") var Speed = 2.0;\n"                           \
    "}\n\n"

constexpr LspLiteralCase LspLiteralCases[] = {
    {"tag: all", "fn F() {\n    _ = Tag(\"|\");\n}\n"},
    {"tag: prefix after a dot", "fn F() {\n    _ = Tag(\"Damage.F|\");\n}\n"},
    {"tag: ASCII case", "fn F() {\n    _ = Tag(\"da|\");\n}\n"},
    {"tag: middle of the name", "fn F() {\n    _ = Tag(\"Ite|m.Key\");\n}\n"},
    {"action", "fn F() {\n    _ = Action(\"Gameplay.|\");\n}\n"},
    {"cvar: CVarRef<float>",
     LSP_LITERAL_KNOBS "fn F() {\n    let r: CVarRef<float> = CVar(\"|\");\n    _ = r;\n}\n"},
    {"cvar: CVarRef<int>",
     LSP_LITERAL_KNOBS "fn F() {\n    let r: CVarRef<int> = CVar(\"|\");\n    _ = r;\n}\n"},
    {"cvar: no expected type", LSP_LITERAL_KNOBS "fn F() {\n    _ = CVar(\"|\");\n}\n"},
    {"not a literal call", "fn Named(name: string) {\n}\n\nfn F() {\n    Named(\"Da|\");\n}\n"},
    {"second argument", "fn F() {\n    _ = Tag(\"Damage\", \"Da|\");\n}\n"},
    {"interpolation", "fn F() {\n    let x = 1;\n    _ = Tag(\"a${x}|\");\n}\n"},
    {"escape in the prefix", "fn F() {\n    _ = Tag(\"Da\\t|\");\n}\n"},
    {"unclosed string", "fn F() {\n    _ = Tag(\"Item.K|\n}\n"},
    {"verbatim", "fn F() {\n    _ = Tag(@\"St|\");\n}\n"},
    {"UTF-16 columns",
     "fn F() {\n    _ = \"\xED\x95\x9C\xEA\xB8\x80\"; _ = Tag(\"Game.D|\");\n}\n"},
    {"comment", "fn F() {\n    // Tag(\"Da|\n}\n"},
    {"asset: Soft<SoundAsset>",
     "fn F() {\n    let m: Soft<SoundAsset> = Asset(\"/Game/|\");\n    _ = m;\n}\n"},
    {"asset: DataAsset prefix",
     "fn F() {\n    let d: DataAsset = Asset(\"/game/data/l|\");\n    _ = d;\n}\n"},
    {"asset: optional",
     "fn F() {\n    let d: DataAsset? = Asset(\"/Game/Data/R|\");\n    _ = d;\n}\n"},
    {"asset: no expected type", "fn F() {\n    _ = Asset(\"/|\");\n}\n"},
    {"asset: script class", "open class Rules : DataAsset {\n}\n\nfn F() {\n    let r: Rules = "
                            "Asset(\"/Game/|\");\n    _ = r;\n}\n"},
    {"asset: not an asset type", "fn F() {\n    let n: int = Asset(\"/Game/|\");\n    _ = n;\n}\n"},
};

#undef LSP_LITERAL_KNOBS

constexpr StringView LspLiteralGolden = R"(== tag: all
A 12 tag | 1:13-1:13 A
A.B 12 tag | 1:13-1:13 A.B
Damage 12 tag | 1:13-1:13 Damage
Damage.Fire 12 tag | 1:13-1:13 Damage.Fire
Damage.Frost 12 tag | 1:13-1:13 Damage.Frost
Game 12 tag | 1:13-1:13 Game
Game.Door 12 tag | 1:13-1:13 Game.Door
Game.Home 12 tag | 1:13-1:13 Game.Home
Game.Spawn 12 tag | 1:13-1:13 Game.Spawn
Item 12 tag | 1:13-1:13 Item
Item.Key 12 tag | 1:13-1:13 Item.Key
Item.Key.Iron 12 tag | 1:13-1:13 Item.Key.Iron
Status 12 tag | 1:13-1:13 Status
Status.Fire 12 tag | 1:13-1:13 Status.Fire
a 12 tag | 1:13-1:13 a
a.b 12 tag | 1:13-1:13 a.b
== tag: prefix after a dot
Damage.Fire 12 tag | 1:13-1:21 Damage.Fire
Damage.Frost 12 tag | 1:13-1:21 Damage.Frost
== tag: ASCII case
Damage 12 tag | 1:13-1:15 Damage
Damage.Fire 12 tag | 1:13-1:15 Damage.Fire
Damage.Frost 12 tag | 1:13-1:15 Damage.Frost
== tag: middle of the name
Item 12 tag | 1:13-1:16 Item
Item.Key 12 tag | 1:13-1:16 Item.Key
Item.Key.Iron 12 tag | 1:13-1:16 Item.Key.Iron
== action
Gameplay.Jump 12 input action | 1:16-1:25 Gameplay.Jump
Gameplay.Move 12 input action | 1:16-1:25 Gameplay.Move
Gameplay.Reload 12 input action | 1:16-1:25 Gameplay.Reload
== cvar: CVarRef<float>
game.door.speed 12 @cvar float | 7:34-7:34 game.door.speed
game.keeper.rate 12 CVar float | 7:34-7:34 game.keeper.rate
game.local.rate 12 @cvar float | 7:34-7:34 game.local.rate
== cvar: CVarRef<int>
game.local.count 12 @cvar int | 7:32-7:32 game.local.count
r.Shadows 12 CVar int | 7:32-7:32 r.Shadows
== cvar: no expected type
game.door.speed 12 @cvar float | 7:14-7:14 game.door.speed
game.keeper.rate 12 CVar float | 7:14-7:14 game.keeper.rate
game.local.count 12 @cvar int | 7:14-7:14 game.local.count
game.local.rate 12 @cvar float | 7:14-7:14 game.local.rate
r.Shadows 12 CVar int | 7:14-7:14 r.Shadows
== not a literal call
== second argument
== interpolation
== escape in the prefix
== unclosed string
Item.Key 12 tag | 1:13-1:19 Item.Key
Item.Key.Iron 12 tag | 1:13-1:19 Item.Key.Iron
== verbatim
Status 12 tag | 1:14-1:16 Status
Status.Fire 12 tag | 1:14-1:16 Status.Fire
== UTF-16 columns
Game.Door 12 tag | 1:23-1:29 Game.Door
== comment
== asset: Soft<SoundAsset>
/Game/Audio/DoorOpen 12 SoundAsset | 1:37-1:43 /Game/Audio/DoorOpen
/Game/Spin 12 SoundAsset | 1:37-1:43 /Game/Spin
== asset: DataAsset prefix
/Game/Data/Loot 12 DataAsset | 1:30-1:42 /Game/Data/Loot
/Game/Data/LootTable 12 DataAsset | 1:30-1:42 /Game/Data/LootTable
== asset: optional
/Game/Data/Rules 12 DataAsset | 1:31-1:43 /Game/Data/Rules
== asset: no expected type
/Game/Audio/DoorOpen 12 SoundAsset | 1:15-1:16 /Game/Audio/DoorOpen
/Game/Data/Loot 12 DataAsset | 1:15-1:16 /Game/Data/Loot
/Game/Data/LootTable 12 DataAsset | 1:15-1:16 /Game/Data/LootTable
/Game/Data/Rules 12 DataAsset | 1:15-1:16 /Game/Data/Rules
/Game/Spin 12 SoundAsset | 1:15-1:16 /Game/Spin
== asset: script class
== asset: not an asset type
/Game/Audio/DoorOpen 12 SoundAsset | 1:24-1:30 /Game/Audio/DoorOpen
/Game/Data/Loot 12 DataAsset | 1:24-1:30 /Game/Data/Loot
/Game/Data/LootTable 12 DataAsset | 1:24-1:30 /Game/Data/LootTable
/Game/Data/Rules 12 DataAsset | 1:24-1:30 /Game/Data/Rules
/Game/Spin 12 SoundAsset | 1:24-1:30 /Game/Spin
)";

// 원문 text의 byte 위치 at의 LSP 위치(UTF-16 열)다.
LspTestPlace LspLiteralPlace(StringView text, usize at) noexcept {
    LspTestPlace place;
    for (usize index = 0; index < at;) {
        const uint8 lead = static_cast<uint8>(text.Data()[index]);
        const usize bytes = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        if (text.Data()[index] == '\n') {
            ++place.line;
            place.character = 0;
        } else {
            place.character += bytes == 4 ? 2 : 1;
        }

        index += bytes;
    }

    return place;
}

// 자동완성 결과 JSON을 항목마다 "label kind detail | 시작-끝 newText" 줄로 붙인다(filterText가
// label과 같은지도 본다).
void LspLiteralAppendItems(Allocator& allocator, StringView result, String& out) noexcept {
    JsonDocument document(allocator);
    const bool parsed = document.Parse(result).Succeeded();
    const JsonValue items =
        parsed && document.Root().IsObject() ? document.Root().Find("items") : JsonValue();
    if (!items.IsValid() || !items.IsArray()) {
        platform::WriteDiagnostic(result.Data(), result.ByteCount());
        CHECK(false);
        return;
    }

    CHECK(!document.Root().Find("isIncomplete").GetBool());
    for (usize at = 0; at < items.Size(); ++at) {
        const JsonValue item = items.At(at);
        const JsonValue edit = item.Find("textEdit");
        if (!edit.IsValid() || !item.Find("filterText").IsValid()) {
            platform::WriteDiagnostic(result.Data(), result.ByteCount());
            CHECK(false);
            return;
        }

        CHECK(item.Find("filterText").GetString() == item.Find("label").GetString());
        CHECK(edit.Find("newText").GetString() == item.Find("label").GetString());
        StringBuilder<256> line(allocator);
        line.AppendFormat("{} {} {} | {}:{}-{}:{} {}\n", item.Find("label").GetString(),
                          LspNumber(item.Find("kind")), item.Find("detail").GetString(),
                          LspNumber(edit.Find("range").Find("start").Find("line")),
                          LspNumber(edit.Find("range").Find("start").Find("character")),
                          LspNumber(edit.Find("range").Find("end").Find("line")),
                          LspNumber(edit.Find("range").Find("end").Find("character")),
                          edit.Find("newText").GetString());
        CHECK(!line.HasFailed());
        CHECK(out.TryAppend(line.View()));
    }
}

struct LspLiteralWorkspace {
    explicit LspLiteralWorkspace(Allocator& allocator) noexcept
        : folder(allocator), schema(LspSchemaFolder(allocator)), root(folder.UriOf("")),
          main(folder.UriOf("Game/Main.spark")) {
        CHECK(folder.Write("Game/SparksPackage.json5", LspTestFullManifest));
    }

    LspFolder folder;
    String schema;
    String root;
    String main;
};

// 원문 위치 범위의 codeAction 요청 인자다.
String LspLiteralActionParams(Allocator& allocator, StringView uri, LspTestPlace start,
                              LspTestPlace end, StringView extra) noexcept {
    String params(allocator);
    StringBuilder<192> range(allocator);
    range.AppendFormat("\"range\":{{\"start\":{{\"line\":{},\"character\":{}}},\"end\":{{"
                       "\"line\":{},\"character\":{}}}}}",
                       start.line, start.character, end.line, end.character);
    CHECK(!range.HasFailed());
    CHECK(params.TryAppend("{\"textDocument\":{\"uri\":\""));
    CHECK(params.TryAppend(uri));
    CHECK(params.TryAppend("\"},"));
    CHECK(params.TryAppend(range.View()));
    CHECK(params.TryAppend(extra));
    CHECK(params.TryAppend("}"));
    return params;
}

constexpr StringView LspRedirectText = "fn F() {\n    _ = Tag(\"Damage.Burn\");\n    _ = "
                                       "Tag(@\"Status.Burning\");\n    _ = Tag(\"Damage\");\n}\n";

constexpr StringView LspRedirectFixedText = "fn F() {\n    _ = Tag(\"Damage.Fire\");\n    _ = "
                                            "Tag(@\"Status.Fire\");\n    _ = Tag(\"Damage\");\n}\n";

// codeAction 결과를 수정마다 "title | 시작-끝 newText" 줄로 붙인다. redirect 수정은 진단이 없고
// quickfix·preferred이며 편집 하나다.
void LspRedirectAppendFixes(Allocator& allocator, StringView result, StringView uri,
                            String& out) noexcept {
    JsonDocument document(allocator);
    REQUIRE(document.Parse(result).Succeeded());
    const JsonValue fixes = document.Root();
    for (usize at = 0; at < fixes.Size(); ++at) {
        const JsonValue fix = fixes.At(at);
        CHECK(fix.Find("kind").GetString() == "quickfix");
        CHECK(!fix.Find("diagnostics").IsValid());
        CHECK(fix.Find("isPreferred").GetBool());
        const JsonValue edits = fix.Find("edit").Find("changes").Find(uri);
        REQUIRE(edits.Size() == 1);
        const JsonValue edit = edits.At(0);
        StringBuilder<256> line(allocator);
        line.AppendFormat("{} | {}:{}-{}:{} {}\n", fix.Find("title").GetString(),
                          LspNumber(edit.Find("range").Find("start").Find("line")),
                          LspNumber(edit.Find("range").Find("start").Find("character")),
                          LspNumber(edit.Find("range").Find("end").Find("line")),
                          LspNumber(edit.Find("range").Find("end").Find("character")),
                          edit.Find("newText").GetString());
        CHECK(!line.HasFailed());
        CHECK(out.TryAppend(line.View()));
    }
}

} // namespace

TEST(SparksLsp_LiteralCompletionGolden) {
    SystemAllocator allocator;
    {
        LspLiteralWorkspace workspace(allocator);
        LspScript script(allocator);
        script.Initialize(1, workspace.root.View());
        int64 id = 100;
        int64 version = 1;
        for (const LspLiteralCase& entry : LspLiteralCases) {
            const usize cursor = entry.text.Find("|", StringComparison::CaseSensitive);
            REQUIRE(cursor != StringView::NotFound);
            String text(allocator);
            REQUIRE(text.TryAppend(StringView(entry.text.Data(), cursor)));
            REQUIRE(text.TryAppend(
                StringView(entry.text.Data() + cursor + 1, entry.text.ByteCount() - cursor - 1)));
            if (version == 1) {
                script.Open(workspace.main.View(), ++version, text.View());
            } else {
                script.Change(workspace.main.View(), ++version, text.View());
            }

            const LspTestPlace place = LspLiteralPlace(text.View(), cursor);
            script.At(id++, "textDocument/completion", workspace.main.View(), place.line,
                      place.character);
        }

        script.End(2);
        const StringView arguments[] = {"--schema", workspace.schema.View()};
        const LspRun run = LspRunScript(allocator, arguments, script.text.View());
        CHECK(run.code == LspTestClean);
        String text(allocator);
        id = 100;
        for (const LspLiteralCase& entry : LspLiteralCases) {
            CHECK(text.TryAppend("== "));
            CHECK(text.TryAppend(entry.label));
            CHECK(text.TryAppend("\n"));
            LspLiteralAppendItems(allocator,
                                  LspResultText(allocator, run.output.View(), id++).View(), text);
        }

        LspExpectText(text.View(), LspLiteralGolden, "literal completion golden");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLsp_LiteralCompletionWithoutSection) {
    // 사전에 tags 절만 있으면 액션·에셋 리터럴은 후보가 없고(대조하지 않는 종류 — h-D1, c5-D6),
    // `@cvar`는 사전 절 없이도 후보다.
    SystemAllocator allocator;
    {
        LspFolder folder(allocator);
        REQUIRE(folder.Write("Game/SparksPackage.json5", LspTestFullManifest));
        REQUIRE(LspCopySchema(allocator, folder, "Schema"));
        REQUIRE(folder.Write("Schema/Engine.sparkdict.json",
                             "{ \"format\": 1, \"tags\": { \"names\": [\"Only\"], \"redirects\": "
                             "[] } }\n"));
        const String schema = folder.PathOf("Schema");
        const String root = folder.UriOf("");
        const String main = folder.UriOf("Game/Main.spark");
        constexpr StringView Text =
            "open class Knobs : WorldService {\n    @cvar(\"game.local.on\", Help: \"On\") var On "
            "= true;\n}\n\nfn F() {\n    _ = Action(\"\");\n    _ = Tag(\"\");\n"
            "    let c: CVarRef<bool> = CVar(\"\");\n    _ = c;\n    _ = Asset(\"/\");\n}\n";
        LspScript script(allocator);
        script.Initialize(1, root.View())
            .Open(main.View(), 1, Text)
            .At(10, "textDocument/completion", main.View(), 5, 16)
            .At(11, "textDocument/completion", main.View(), 6, 13)
            .At(12, "textDocument/completion", main.View(), 7, 33)
            .At(13, "textDocument/completion", main.View(), 9, 16)
            .End(2);
        const StringView arguments[] = {"--schema", schema.View()};
        const LspRun run = LspRunScript(allocator, arguments, script.text.View());
        CHECK(run.code == LspTestClean);
        String text(allocator);
        for (int64 at = 10; at <= 13; ++at) {
            CHECK(text.TryAppend("--\n"));
            LspLiteralAppendItems(allocator, LspResultText(allocator, run.output.View(), at).View(),
                                  text);
        }

        LspExpectText(text.View(),
                      "--\n--\nOnly 12 tag | 6:13-6:13 Only\n--\n"
                      "game.local.on 12 @cvar bool | 7:33-7:33 game.local.on\n--\n",
                      "completion without a dictionary section");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLsp_LiteralRedirectFix) {
    // 태그 redirect의 옛 이름은 진단 없는 수정 하나다(h3-D3). 범위 밖·redirect 아닌 이름은 없다.
    SystemAllocator allocator;
    {
        LspLiteralWorkspace workspace(allocator);
        const StringView arguments[] = {"--schema", workspace.schema.View()};
        const StringView uri = workspace.main.View();
        LspScript script(allocator);
        script.Initialize(1, workspace.root.View()).Open(uri, 1, LspRedirectText);
        // 10: 첫 줄 이름 가운데(빈 범위), 11: 전체, 12: redirect 아닌 이름, 13: only refactor,
        // 14: 첫 줄의 닫는 따옴표 경계.
        script.Call(10, "textDocument/codeAction",
                    LspLiteralActionParams(allocator, uri, {1, 18}, {1, 18}, "").View());
        script.Call(11, "textDocument/codeAction",
                    LspLiteralActionParams(allocator, uri, {0, 0}, {5, 0}, "").View());
        script.Call(12, "textDocument/codeAction",
                    LspLiteralActionParams(allocator, uri, {3, 15}, {3, 15}, "").View());
        script.Call(13, "textDocument/codeAction",
                    LspLiteralActionParams(allocator, uri, {0, 0}, {5, 0},
                                           ",\"context\":{\"diagnostics\":[],\"only\":["
                                           "\"refactor\"]}")
                        .View());
        script.Call(14, "textDocument/codeAction",
                    LspLiteralActionParams(allocator, uri, {1, 25}, {1, 25}, "").View());
        script.End(2);
        const LspRun run = LspRunScript(allocator, arguments, script.text.View());
        CHECK(run.code == LspTestClean);
        String lines(allocator);
        for (int64 at = 10; at <= 14; ++at) {
            CHECK(lines.TryAppend("--\n"));
            LspRedirectAppendFixes(
                allocator, LspResultText(allocator, run.output.View(), at).View(), uri, lines);
        }

        LspExpectText(lines.View(),
                      "--\nChange to 'Damage.Fire' | 1:13-1:24 Damage.Fire\n"
                      "--\nChange to 'Damage.Fire' | 1:13-1:24 Damage.Fire\n"
                      "Change to 'Status.Fire' | 2:14-2:28 Status.Fire\n"
                      "--\n--\n--\nChange to 'Damage.Fire' | 1:13-1:24 Damage.Fire\n",
                      "redirect fixes");
        // 원문은 진단이 없다(redirect는 진단 없이 받는다).
        LspExpectText(LspPublishText(allocator, run.output.View(), workspace.root.View()).View(),
                      "", "redirect source diagnostics (none published)");

        // 수정을 적용한 원문: 진단이 늘지 않고 redirect 수정이 더 없다.
        LspScript after(allocator);
        after.Initialize(1, workspace.root.View()).Open(uri, 1, LspRedirectFixedText);
        after.Call(10, "textDocument/codeAction",
                   LspLiteralActionParams(allocator, uri, {0, 0}, {5, 0}, "").View());
        after.End(2);
        const LspRun fixed = LspRunScript(allocator, arguments, after.text.View());
        CHECK(fixed.code == LspTestClean);
        CHECK(LspResultText(allocator, fixed.output.View(), 10).View() == "[]");
        LspExpectText(LspPublishText(allocator, fixed.output.View(), workspace.root.View()).View(),
                      "", "fixed source diagnostics (none published)");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLsp_LiteralAllocationFailure) {
    // 리터럴 자동완성·redirect 수정 세션의 모든 할당 실패 — 3이거나 같은 출력.
    SystemAllocator backing;
    LspFolder folder(backing);
    REQUIRE(folder.Write("Game/SparksPackage.json5", LspTestFullManifest));
    const String schema = LspSchemaFolder(backing);
    const String root = folder.UriOf("");
    const String main = folder.UriOf("Game/Main.spark");
    LspScript script(backing);
    script.Initialize(1, root.View())
        .Open(main.View(), 1, LspRedirectText)
        .At(10, "textDocument/completion", main.View(), 1, 15)
        .Call(11, "textDocument/codeAction",
              LspLiteralActionParams(backing, main.View(), {0, 0}, {5, 0}, "").View())
        .End(2);
    const StringView arguments[] = {"--schema", schema.View()};
    LspSweepAllocations(backing, arguments, script.text.View(), LspTestClean);
}

} // namespace sparks_tools_lsp_literal_tests_file
