#include <SparksTools/LevelScriptEdit.h>
#include "SparksToolsLspTestSupport.h"

// 레벨 스크립트 편집 시험이다(Docs/Design/SparksLevelScriptCommands.ko.md 5절): 참조·이벤트를 넣은
// 원문과 커서, 이미 있는 필드·handler, import, 거부 사유, 언어 서버 요청, 할당 실패.
using namespace rocks;
namespace sparks_tools_level_script_edit_tests_file {

using namespace rocks::test::sparks_lsp;
using sparks::tools::EditLevelScript;
using sparks::tools::LevelScriptEdit;
using sparks::tools::LevelScriptEditRequest;
using sparks::tools::LevelScriptInsertion;

namespace {

constexpr StringView LevelEditGameManifest =
    "{ name: \"Game\", sparks: 1, profile: \"full\", dependencies: [\"Shared\"] }\n";
constexpr StringView LevelEditSharedManifest =
    "{ name: \"Shared\", sparks: 1, profile: \"full\" }\n";
constexpr StringView LevelEditOtherManifest = "{ name: \"Other\", sparks: 1, profile: \"full\" }\n";
constexpr StringView LevelEditDoor =
    "class Door : Character {\n    event Opened(by: Actor, count: int);\n}\n";
constexpr StringView LevelEditGong = "class Gong : Character {\n    event Struck();\n}\n";
constexpr StringView LevelEditSignals = "event Actor.Rang();\n";
constexpr StringView LevelEditTwice = "event Actor.Twice();\n";
constexpr StringView LevelEditScript = "Game/Levels/Lv.spark";
// 모듈 경로가 아닌 값이다(여러 byte 글자, UTF-8이 아닌 byte, 빈 조각, 상위 폴더, 링크).
constexpr StringView LevelEditBadModules[] = {
    "Game/\xC3\xA9", "Game/\xC3",    "Game//Door", "Game/",
    "/Door",         "Game/../Door", "Game.Door",  "Game/[x](command:y)"};

// 게임의 C++ 레벨 스크립트다. Goal은 Actor를 가리키는 C++ 필드다.
constexpr StringView LevelEditNativeSchema =
    "{\n  \"format\": 1,\n  \"package\": \"Rocks\",\n  \"module\": \"Stage\",\n"
    "  \"types\": [\n    {\n      \"name\": \"StageScript\",\n"
    "      \"id\": \"5a7e00000000000000000000000a0001\",\n      \"kind\": \"object\",\n"
    "      \"base\": \"LevelScript\",\n      \"scriptExtensible\": true,\n"
    "      \"fields\": [\n        {\n          \"name\": \"Goal\",\n"
    "          \"id\": \"5a7e00000000000000000000000a0002\",\n"
    "          \"type\": \"Actor\"\n        }\n      ]\n    }\n  ]\n}\n";
constexpr StringView LevelEditEmpty = "class Lv : LevelScript {\n}\n";
constexpr StringView LevelEditOneField =
    "class Lv : LevelScript {\n    @edit var Target: Actor?;\n}\n";

// 편집 요청 하나다(빈 글자는 뺀 값).
struct LevelEditAsk {
    StringView name;
    StringView type;
    StringView module;
    StringView field;
    StringView event;
};

LevelScriptEditRequest RequestOf(const LevelEditAsk& ask) noexcept {
    LevelScriptEditRequest request;
    request.className = "Lv";
    request.reference.name = ask.name;
    request.reference.type = ask.type;
    request.reference.module = ask.module;
    request.field = ask.field;
    request.event = ask.event;
    return request;
}

class LevelEditWorkspace final {
public:
    explicit LevelEditWorkspace(Allocator& allocator) noexcept
        : folder(allocator), root(folder.PathOf("")), schema(LspSchemaFolder(allocator)),
          nativeSchema(folder.PathOf("Schema")), script(folder.PathOf(LevelEditScript)),
          allocator_(allocator) {
        CHECK(folder.Write("Schema/Stage.sparkbind.json", LevelEditNativeSchema));
        CHECK(folder.Write("Game/SparksPackage.json5", LevelEditGameManifest));
        CHECK(folder.Write("Game/Characters/Door.spark", LevelEditDoor));
        CHECK(folder.Write("Game/Signals.spark", LevelEditSignals));
        CHECK(folder.Write("Game/TwiceA.spark", LevelEditTwice));
        CHECK(folder.Write("Shared/SparksPackage.json5", LevelEditSharedManifest));
        CHECK(folder.Write("Shared/Bells/Gong.spark", LevelEditGong));
        CHECK(folder.Write("Other/SparksPackage.json5", LevelEditOtherManifest));
        CHECK(folder.Write("Other/Drum.spark", "class Drum : Character {\n}\n"));
        CHECK(folder.Write("Other/Signals.spark", LevelEditSignals)); // import할 수 없는 같은 이름
    }

    Result<bool> Edit(Allocator& allocator, StringView text, const LevelScriptEditRequest& request,
                      LevelScriptEdit& out) const noexcept {
        CHECK(folder.Write(LevelEditScript, text));
        const StringView paths[] = {root.View()};
        const StringView schemas[] = {schema.View(), nativeSchema.View()};
        return EditLevelScript(allocator, platform::PhysicalFileSystem(), paths, schemas,
                               script.View(), request, out);
    }

    // 편집한 원문이 expected이고 커서가 그 원문의 marker 끝인지 본다. 넣은 글자를 편집 전 원문에
    // 하나씩 적용한 것도 같아야 한다(언어 서버 클라이언트가 하는 일).
    void Expect(StringView text, const LevelEditAsk& ask, StringView expected, StringView marker,
                usize insertions) const noexcept {
        LevelScriptEdit edit(allocator_);
        Soil(edit);
        auto done = Edit(allocator_, text, RequestOf(ask), edit);
        CHECK(done);
        CHECK(done && done.Value());
        LspExpectText(edit.problem.View(), "", "level script edit problem");
        LspExpectText(edit.text.View(), expected, "level script edit text");
        CHECK(edit.insertions.Size() == insertions);
        const usize at = expected.Find(marker, StringComparison::CaseSensitive);
        CHECK(at != StringView::NotFound);
        CHECK(edit.cursor == at + marker.ByteCount());

        String applied(allocator_);
        usize from = 0;
        for (const LevelScriptInsertion& insertion : edit.insertions) {
            CHECK(insertion.at >= from);
            CHECK(applied.TryAppend(StringView(text.Data() + from, insertion.at - from)));
            CHECK(applied.TryAppend(insertion.text.View()));
            from = insertion.at;
        }

        CHECK(applied.TryAppend(StringView(text.Data() + from, text.ByteCount() - from)));
        CHECK(applied.View() == expected);
    }

    // 거부하고, 사유에 reason이 있고, 넣을 글자를 남기지 않는지 본다.
    void Refuse(StringView text, const LevelScriptEditRequest& request,
                StringView reason) const noexcept {
        LevelScriptEdit edit(allocator_);
        Soil(edit);
        auto done = Edit(allocator_, text, request, edit);
        CHECK(done);
        CHECK(done && !done.Value());
        CHECK(edit.insertions.IsEmpty());
        CHECK(edit.text.View().IsEmpty());
        CHECK(edit.cursor == 0);
        if (!edit.problem.View().Contains(reason, StringComparison::CaseSensitive)) {
            LspExpectText(edit.problem.View(), reason, "level script edit refusal");
        }
    }

    // 앞서 쓴 결과처럼 채운다(호출이 먼저 비우는지 본다).
    void Soil(LevelScriptEdit& edit) const noexcept {
        LevelScriptInsertion stale(allocator_);
        CHECK(stale.text.TryAssign("stale"));
        CHECK(edit.insertions.TryPushBack(Move(stale)));
        CHECK(edit.text.TryAssign("stale"));
        CHECK(edit.problem.TryAssign("stale"));
        edit.cursor = 3;
        edit.nameTaken = true;
    }

    LspFolder folder;
    String root;
    String schema;
    String nativeSchema;
    String script;

private:
    Allocator& allocator_;
};

} // namespace

TEST(SparksLevelScriptEdit_ReferencePlacement) {
    // 마지막 `@edit` 필드 다음, 없으면 본문 처음(뒤 멤버가 필드가 아니면 빈 줄). 줄 끝과 들여쓰기는
    // 원문을 따른다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        const LevelEditAsk target{"Target", "Actor", "", "", ""};
        constexpr StringView Marker = "@edit var Target: Actor?;";
        workspace.Expect(LevelEditEmpty, target, LevelEditOneField, Marker, 1);
        workspace.Expect("class Lv : LevelScript {\r\n}\r\n", target,
                         "class Lv : LevelScript {\r\n    @edit var Target: Actor?;\r\n}\r\n",
                         Marker, 1);
        workspace.Expect("class Lv : LevelScript { }\n", target,
                         "class Lv : LevelScript { \n    @edit var Target: Actor?;\n}\n", Marker,
                         1);
        workspace.Expect("class Lv : LevelScript { // the level\n    on Start() {\n    }\n}\n",
                         target,
                         "class Lv : LevelScript { // the level\n    @edit var Target: Actor?;\n\n"
                         "    on Start() {\n    }\n}\n",
                         Marker, 1);
        workspace.Expect("class Lv : LevelScript {\n    @edit var A: int = 1; // first\n"
                         "    var B: int = 2;\n\n    on Start() {\n    }\n}\n",
                         target,
                         "class Lv : LevelScript {\n    @edit var A: int = 1; // first\n"
                         "    @edit var Target: Actor?;\n    var B: int = 2;\n\n"
                         "    on Start() {\n    }\n}\n",
                         Marker, 1);
        workspace.Expect("class Lv : LevelScript {\n    @edit var A: int = 1; }\n", target,
                         "class Lv : LevelScript {\n    @edit var A: int = 1;\n"
                         "    @edit var Target: Actor?; }\n",
                         Marker, 1);
        workspace.Expect("class Lv : LevelScript\n{\n}\n", target,
                         "class Lv : LevelScript\n{\n    @edit var Target: Actor?;\n}\n", Marker,
                         1);
        workspace.Expect("class Lv : LevelScript {\n\ton Start() {\n\t}\n}\n", target,
                         "class Lv : LevelScript {\n\t@edit var Target: Actor?;\n\n"
                         "\ton Start() {\n\t}\n}\n",
                         Marker, 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_ReferenceImports) {
    // Sparks 클래스는 필요한 import를 함께 넣는다: 같은 패키지는 모듈 경로, 의존 패키지는 패키지
    // 이름부터. 이미 import했으면(별칭 포함) 그대로 쓴다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        const LevelEditAsk door{"Gate", "Door", "Game/Characters/Door", "", ""};
        workspace.Expect(LevelEditEmpty, door,
                         "import Characters.Door;\n\nclass Lv : LevelScript {\n"
                         "    @edit var Gate: Door?;\n}\n",
                         "@edit var Gate: Door?;", 2);
        workspace.Expect("import Characters.Door as D;\n\nclass Lv : LevelScript {\n"
                         "    @edit var First: D.Door?;\n}\n",
                         door,
                         "import Characters.Door as D;\n\nclass Lv : LevelScript {\n"
                         "    @edit var First: D.Door?;\n    @edit var Gate: D.Door?;\n}\n",
                         "@edit var Gate: D.Door?;", 1);
        workspace.Expect("import Characters.Door;\n\nclass Lv : LevelScript {\n"
                         "    @edit var First: Door?;\n}\n",
                         {"Bell", "Gong", "Shared/Bells/Gong", "", ""},
                         "import Characters.Door;\nimport Shared.Bells.Gong;\n\n"
                         "class Lv : LevelScript {\n    @edit var First: Door?;\n"
                         "    @edit var Bell: Gong?;\n}\n",
                         "@edit var Bell: Gong?;", 2);

        // import는 BOM 뒤에 넣는다.
        workspace.Expect("\xEF\xBB\xBF"
                         "class Lv : LevelScript {\n}\n",
                         door,
                         "\xEF\xBB\xBF"
                         "import Characters.Door;\n\nclass Lv : LevelScript {\n"
                         "    @edit var Gate: Door?;\n}\n",
                         "@edit var Gate: Door?;", 2);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_ReferenceAlreadyThere) {
    // 같은 이름과 타입의 `@edit` 필드가 있으면 넣지 않고 커서만 둔다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        workspace.Expect(LevelEditOneField, {"Target", "Actor", "", "", ""}, LevelEditOneField,
                         "@edit var Target: Actor?;", 0);
        workspace.Expect(LevelEditOneField, {"Target", "Actor", "", "Target", "Destroyed"},
                         "class Lv : LevelScript {\n    @edit var Target: Actor?;\n\n"
                         "    on Target.Destroyed() {\n    }\n}\n",
                         "on Target.Destroyed() {", 1);

        // 다른 파일의 기반 클래스가 가진 필드면 커서는 클래스 이름에 둔다.
        CHECK(workspace.folder.Write(
            "Game/Levels/Base.spark",
            "open class Base : LevelScript {\n    @edit var Target: Actor?;\n}\n"));
        constexpr StringView Derived = "import Levels.Base;\n\nclass Lv : Base {\n}\n";
        workspace.Expect(Derived, {"Target", "Actor", "", "", ""}, Derived, "class Lv", 0);

        // C++ 기반 클래스의 필드도 같다. handler는 그 필드에 넣는다.
        constexpr StringView Native = "class Lv : StageScript {\n}\n";
        workspace.Expect(Native, {"Goal", "Actor", "", "", ""}, Native, "class Lv", 0);
        workspace.Expect(Native, {"Goal", "Actor", "", "Goal", "Destroyed"},
                         "class Lv : StageScript {\n    on Goal.Destroyed() {\n    }\n}\n",
                         "on Goal.Destroyed() {", 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_Handler) {
    // handler는 클래스 끝에 넣는다. 인자는 `_`(쓰지 않는 인자는 S0712)이고 이름은 주석이다. 커서는
    // 본문 첫 줄의 끝이다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        workspace.Expect(LevelEditOneField, {"", "", "", "Target", "Damaged"},
                         "class Lv : LevelScript {\n    @edit var Target: Actor?;\n\n"
                         "    on Target.Damaged(_: float) {\n        // Parameters: amount\n"
                         "    }\n}\n",
                         "// Parameters: amount", 1);
        workspace.Expect("class Lv : LevelScript { @edit var Target: Actor?; }\n",
                         {"", "", "", "Target", "Destroyed"},
                         "class Lv : LevelScript { @edit var Target: Actor?; \n"
                         "    on Target.Destroyed() {\n    }\n}\n",
                         "on Target.Destroyed() {", 1);
        workspace.Expect("class Lv : LevelScript {\n\t@edit var Target: Actor?;\n}\n",
                         {"", "", "", "Target", "Damaged"},
                         "class Lv : LevelScript {\n\t@edit var Target: Actor?;\n\n"
                         "\ton Target.Damaged(_: float) {\n\t\t// Parameters: amount\n\t}\n}\n",
                         "// Parameters: amount", 1);

        // 이미 있는 handler는 그 본문으로 커서만 옮긴다.
        constexpr StringView Handled =
            "class Lv : LevelScript {\n    @edit var Target: Actor?;\n\n"
            "    on Target.Damaged(amount: float) {\n        Log.Info(\"${amount}\");\n    }\n}\n";
        workspace.Expect(Handled, {"", "", "", "Target", "Damaged"}, Handled,
                         "on Target.Damaged(amount: float) {", 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_ReferenceWithHandler) {
    // 참조와 handler를 편집 하나로 넣는다. 클래스의 이벤트와 import하지 않은 확장 이벤트의 모듈도
    // 넣는다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        workspace.Expect(LevelEditEmpty, {"Gate", "Door", "Game/Characters/Door", "Gate", "Opened"},
                         "import Characters.Door;\n\nclass Lv : LevelScript {\n"
                         "    @edit var Gate: Door?;\n\n"
                         "    on Gate.Opened(_: Actor, _: int) {\n"
                         "        // Parameters: by, count\n    }\n}\n",
                         "// Parameters: by, count", 3);
        workspace.Expect("class Lv : LevelScript {\r\n}\r\n",
                         {"Gate", "Door", "Game/Characters/Door", "Gate", "Opened"},
                         "import Characters.Door;\r\n\r\nclass Lv : LevelScript {\r\n"
                         "    @edit var Gate: Door?;\r\n\r\n"
                         "    on Gate.Opened(_: Actor, _: int) {\r\n"
                         "        // Parameters: by, count\r\n    }\r\n}\r\n",
                         "// Parameters: by, count", 3);

        // 뒤 import는 앞에서 넣은 import 글자에 이어진다. 의존하지 않는 패키지(Other)의 같은
        // 이벤트는 후보가 아니다.
        workspace.Expect(LevelEditEmpty, {"Gate", "Door", "Game/Characters/Door", "Gate", "Rang"},
                         "import Characters.Door;\nimport Signals;\n\nclass Lv : LevelScript {\n"
                         "    @edit var Gate: Door?;\n\n    on Gate.Rang() {\n    }\n}\n",
                         "on Gate.Rang() {", 3);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_KeepsOtherErrors) {
    // 원래 있던 오류는 편집을 막지 않는다(편집이 만든 진단만 거부한다). 넣을 이름을 이미 쓰던
    // 함수는 이름이 풀리면 다른 오류가 드러나지만 그것도 막지 않는다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        workspace.Expect(
            "class Lv : LevelScript {\n    on Start() {\n        Missing();\n    }\n}\n",
            {"Target", "Actor", "", "", ""},
            "class Lv : LevelScript {\n    @edit var Target: Actor?;\n\n"
            "    on Start() {\n        Missing();\n    }\n}\n",
            "@edit var Target: Actor?;", 1);
        workspace.Expect("class Lv : LevelScript {\n    on Start() {\n"
                         "        let found = Target;\n        Target.Missing();\n    }\n}\n",
                         {"Target", "Actor", "", "", ""},
                         "class Lv : LevelScript {\n    @edit var Target: Actor?;\n\n"
                         "    on Start() {\n"
                         "        let found = Target;\n        Target.Missing();\n    }\n}\n",
                         "@edit var Target: Actor?;", 1);

        // 오류가 있던 멤버 밖의 새 오류는 거부한다(이름이 대소문자만 다른 지역 값).
        workspace.Refuse("class Lv : LevelScript {\n    on Start() {\n        Missing();\n    }\n\n"
                         "    fn Show() {\n        let target = 1;\n"
                         "        Log.Info(\"${target}\");\n    }\n}\n",
                         RequestOf({"Target", "Actor", "", "", ""}),
                         "The edit would not compile (S0310)");

        // 파생한 클래스의 파일이 깨지는 편집도 거부한다. 그 파일에 원래 있던 오류는 막지 않는다.
        CHECK(workspace.folder.Write("Game/Levels/Child.spark",
                                     "import Levels.Lv;\n\nclass Child : Lv {\n"
                                     "    var Target = 0;\n\n    on Start() {\n"
                                     "        Missing();\n    }\n}\n"));
        constexpr StringView Open = "open class Lv : LevelScript {\n}\n";
        workspace.Refuse(Open, RequestOf({"Target", "Actor", "", "", ""}),
                         "The edit would not compile (S0313 in '");
        workspace.Expect(Open, {"Gate", "Actor", "", "", ""},
                         "open class Lv : LevelScript {\n    @edit var Gate: Actor?;\n}\n",
                         "@edit var Gate: Actor?;", 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_Refusals) {
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        const auto refuse = [&](StringView text, const LevelEditAsk& ask,
                                StringView reason) noexcept {
            workspace.Refuse(text, RequestOf(ask), reason);
        };
        const LevelEditAsk target{"Target", "Actor", "", "", ""};
        refuse("class Lv : LevelScript {\n    var\n}\n", target, "Fix the syntax errors");
        refuse("class Other : LevelScript {\n}\n", target, "has no class 'Lv'");
        refuse("class Lv : ScriptableComponent {\n}\n", target, "does not derive from LevelScript");
        refuse("class Lv : LevelScript {\n    @edit var Target: Pawn?;\n}\n", target,
               "of another type");
        refuse("class Lv : LevelScript {\n    var Target: Actor?;\n}\n", target, "no '@edit'");
        refuse(LevelEditEmpty, {"Target", "Missing", "", "", ""}, "no engine type 'Missing'");
        refuse(LevelEditEmpty, {"Gate", "Door", "Game/Missing", "", ""}, "no Sparks module");
        refuse(LevelEditEmpty, {"Gate", "Door", "Missing/Door", "", ""}, "no Sparks module");
        refuse(LevelEditEmpty, {"Gate", "Door", "Game", "", ""}, "no Sparks module");
        refuse(LevelEditEmpty, {"Gate", "Gate", "Game/Characters/Door", "", ""},
               "has no class 'Gate'");

        // 규칙 검사는 컴파일러가 한다: 의존하지 않는 패키지, 대소문자만 다른 이름.
        refuse(LevelEditEmpty, {"Beat", "Drum", "Other/Drum", "", ""},
               "The edit would not compile (S0302)");
        refuse(LevelEditOneField, {"TARGET", "Actor", "", "", ""},
               "The edit would not compile (S03");

        refuse(LevelEditOneField, {"", "", "", "Missing", "Damaged"}, "has no field 'Missing'");
        refuse(LevelEditOneField, {"", "", "", "Target", "Missing"}, "has no event 'Missing'");
        refuse(LevelEditOneField, {"Gate", "Actor", "", "Target", "Damaged"},
               "is not the reference 'Gate'");
        CHECK(workspace.folder.Write("Game/TwiceB.spark", LevelEditTwice));
        refuse(LevelEditOneField, {"", "", "", "Target", "Twice"}, "Several modules declare");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_NameTaken) {
    // 다른 이름이면 되는 거부와 이름과 상관없는 거부를 가른다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        const auto expect = [&](StringView text, const LevelEditAsk& ask, bool taken) noexcept {
            LevelScriptEdit edit(allocator);
            workspace.Soil(edit);
            auto done = workspace.Edit(allocator, text, RequestOf(ask), edit);
            CHECK(done && !done.Value());
            CHECK(edit.nameTaken == taken);
            if (edit.nameTaken != taken) {
                LspExpectText(edit.problem.View(), "", "level script edit name");
            }
        };
        const LevelEditAsk target{"Target", "Actor", "", "", ""};
        // 다른 멤버, `@edit`가 없는 필드, 대소문자만 다른 필드와 지역 값.
        expect("class Lv : LevelScript {\n    @edit var Target: Pawn?;\n}\n", target, true);
        expect("class Lv : LevelScript {\n    var Target: Actor?;\n}\n", target, true);
        expect(LevelEditOneField, {"TARGET", "Actor", "", "", ""}, true);
        expect("class Lv : LevelScript {\n    fn Show() {\n        let target = 1;\n"
               "        Log.Info(\"${target}\");\n    }\n}\n",
               target, true);
        // 타입과 같은 이름, 물려받은 멤버와 같은 이름, 예약된 이름.
        expect(LevelEditEmpty, {"Actor", "Actor", "", "", ""}, true);
        expect(LevelEditEmpty, {"Door", "Door", "Game/Characters/Door", "", ""}, true);
        expect(LevelEditEmpty, {"Location", "Actor", "", "", ""}, true);
        // 수명 hook과 같은 이름, 타입이 다른 C++ 필드.
        expect(LevelEditEmpty, {"Start", "Actor", "", "", ""}, true);
        expect("class Lv : StageScript {\n}\n", {"Goal", "Pawn", "", "", ""}, true);

        expect("class Lv : LevelScript {\n    var\n}\n", target, false);
        expect(LevelEditEmpty, {"Target", "Missing", "", "", ""}, false);
        // 이름도 겹치지만 import할 수 없는 타입이라 다른 이름으로도 되지 않는다.
        expect(LevelEditEmpty, {"Drum", "Drum", "Other/Drum", "", ""}, false);
        expect(LevelEditOneField, {"", "", "", "Target", "Missing"}, false);

        LevelScriptEdit edit(allocator);
        workspace.Soil(edit);
        auto done = workspace.Edit(allocator, LevelEditEmpty, RequestOf(target), edit);
        CHECK(done && done.Value());
        CHECK(!edit.nameTaken);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_RequestText) {
    // 요청은 바깥 프로그램이 보낸다: 원문에 들어가는 값은 식별자만 받는다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        const auto refuse = [&](const LevelEditAsk& ask, StringView reason) noexcept {
            workspace.Refuse(LevelEditOneField, RequestOf(ask), reason);
        };
        refuse({"", "", "", "", ""}, "neither a reference nor an event");
        // 받은 글자는 사유에 옮기지 않는다(VS Code 알림은 `[글자](command:…)`를 링크로 그린다).
        refuse({"A: int; var B", "Actor", "", "", ""}, "The reference name of the request is not");
        refuse({"1st", "Actor", "", "", ""}, "The reference name of the request is not");
        refuse({"Gate", "Actor?; var B: Actor", "", "", ""}, "The type name of the request is not");
        refuse({"", "", "", "Target.Next", "Damaged"}, "The event field of the request is not");
        refuse({"", "", "", "Target", "Damaged() { }"}, "The event name of the request is not");
        for (const StringView module : LevelEditBadModules) {
            refuse({"Gate", "Door", module, "", ""}, "The module path of the request is not");
        }

        LevelScriptEditRequest request = RequestOf({"Gate", "Actor", "", "", ""});
        request.className = "Lv : LevelScript";
        workspace.Refuse(LevelEditOneField, request, "The class name of the request is not");

        // 작업 공간에 없는 파일이다.
        LevelScriptEdit edit(allocator);
        const StringView paths[] = {workspace.root.View()};
        const StringView schemas[] = {workspace.schema.View()};
        const String missing = workspace.folder.PathOf("Game/Levels/Missing.spark");
        auto done = EditLevelScript(allocator, platform::PhysicalFileSystem(), paths, schemas,
                                    missing.View(), RequestOf({"Gate", "Actor", "", "", ""}), edit);
        CHECK(done);
        CHECK(done && !done.Value());
        CHECK(edit.problem.View().Contains("is not a module", StringComparison::CaseSensitive));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_LanguageServer) {
    // 서버는 열린 문서의 저장하지 않은 내용으로 편집을 만들어 돌려준다. 할 수 없는 요청은 사유를
    // 담은 -32803이고, 값이 빠지거나 모양이 틀린 요청은 -32602다.
    SystemAllocator allocator;
    {
        const LevelEditWorkspace workspace(allocator);
        REQUIRE(workspace.folder.Write(LevelEditScript, LevelEditEmpty));
        const String uri = workspace.folder.UriOf(LevelEditScript);
        const String root = workspace.folder.UriOf("");
        const auto params = [&](StringView rest) noexcept {
            String made(allocator);
            CHECK(made.TryAppend("{\"uri\":"));
            LspQuote(made, uri.View());
            CHECK(made.TryAppend(rest));
            CHECK(made.TryAppend("}"));
            return made;
        };
        constexpr StringView Reference = "sparks/levelScript/addReference";
        constexpr StringView Event = "sparks/levelScript/addEvent";
        const String target = params(",\"class\":\"Lv\",\"name\":\"Target\",\"type\":\"Actor\"");
        LspScript script(allocator);
        script.Initialize(1, root.View());
        script.Call(10, Reference, target.View()); // 열지 않은 문서
        script.Open(uri.View(), 1, LevelEditEmpty);
        script.Call(11, Reference, target.View());
        script.Change(uri.View(), 7, LevelEditOneField);
        script.Call(
            12, Event,
            params(",\"class\":\"Lv\",\"field\":\"Target\",\"event\":\"Destroyed\"").View());
        script.Call(13, Reference,
                    params(",\"class\":\"Lv\",\"name\":\"Target\",\"type\":\"Pawn\"").View());
        script.Call(14, Reference, params(",\"class\":\"Lv\",\"name\":\"Gate\"").View());
        script.Call(15, Event, params(",\"class\":\"Lv\",\"field\":\"Target\",\"event\":3").View());
        script.Call(16, Event,
                    params(",\"class\":\"Lv\",\"field\":\"Gate\",\"event\":\"Destroyed\","
                           "\"reference\":{\"name\":\"Gate\"}")
                        .View());
        script.Call(17, Reference);
        script.Call(19, Reference,
                    params(",\"class\":\"Lv\",\"name\":\"Gate\",\"type\":\"Door\","
                           "\"import\":\"Game/\xC3\xA9\"")
                        .View()); // 서버는 거부하고 다음 요청에 답한다
        script.Call(18, Event,
                    params(",\"class\":\"Lv\",\"field\":\"Gate\",\"event\":\"Destroyed\","
                           "\"reference\":{\"name\":\"Gate\",\"type\":\"Actor\"}")
                        .View());
        script.End(2);
        const StringView arguments[] = {"--schema", workspace.schema.View()};
        const LspRun run = LspRunScript(allocator, arguments, script.text.View());
        CHECK(run.code == LspTestClean);
        LspExpectText(
            LspResultText(allocator, run.output.View(), 11).View(),
            "{\"version\":1,\"edits\":[{\"range\":{\"start\":{\"line\":1,\"character\":0},"
            "\"end\":{\"line\":1,\"character\":0}},\"newText\":\"    @edit var Target: "
            "Actor?;\\n\"}],\"cursor\":{\"line\":1,\"character\":29}}",
            "addReference result");
        LspExpectText(
            LspResultText(allocator, run.output.View(), 12).View(),
            "{\"version\":7,\"edits\":[{\"range\":{\"start\":{\"line\":2,\"character\":0},"
            "\"end\":{\"line\":2,\"character\":0}},\"newText\":\"\\n    on "
            "Target.Destroyed() {\\n    }\\n\"}],\"cursor\":{\"line\":3,\"character\":27}}",
            "addEvent result");
        LspExpectText(
            LspResultText(allocator, run.output.View(), 18).View(),
            "{\"version\":7,\"edits\":[{\"range\":{\"start\":{\"line\":2,\"character\":0},"
            "\"end\":{\"line\":2,\"character\":0}},\"newText\":\"    @edit var Gate: "
            "Actor?;\\n\"},{\"range\":{\"start\":{\"line\":2,\"character\":0},"
            "\"end\":{\"line\":2,\"character\":0}},\"newText\":\"\\n    on "
            "Gate.Destroyed() {\\n    }\\n\"}],\"cursor\":{\"line\":4,\"character\":25}}",
            "addEvent with a reference result");
        const String bodies = LspJoined(allocator, run.output.View());
        const auto failed = [&](int64 id, int64 code, StringView message) noexcept {
            StringBuilder<256> text(allocator);
            text.AppendFormat("\"id\":{},\"error\":{{\"code\":{},\"message\":\"{}", id, code,
                              message);
            CHECK(!text.HasFailed());
            CHECK(bodies.View().Contains(text.View(), StringComparison::CaseSensitive));
        };
        failed(10, -32803, "The level script is not open");
        failed(13, -32803, "'Lv' already has a member 'Target' of another type.");
        failed(14, -32602, "");
        failed(15, -32602, "");
        failed(16, -32602, "");
        failed(17, -32602, "");
        failed(19, -32803, "The module path of the request is not");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptEdit_AllocationFailure) {
    // 모든 할당 실패가 OutOfMemory로 돌아오거나 결과가 같다. 새는 할당이 없다.
    SystemAllocator backing;
    const LevelEditWorkspace workspace(backing);
    const LevelScriptEditRequest request =
        RequestOf({"Gate", "Door", "Game/Characters/Door", "Gate", "Opened"});
    String expected(backing);
    uint64 attempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        const uint64 before = backing.Stats().liveAllocations;
        {
            LevelScriptEdit edit(allocator);
            allocator.FailOnAttempt(failAt); // 0이면 실패 없이 세기만 한다
            auto done = workspace.Edit(allocator, LevelEditEmpty, request, edit);
            const uint64 used = allocator.Attempts();
            allocator.DisableFailure();
            if (failAt == 0) {
                REQUIRE(done);
                CHECK(done.Value());
                attempts = used;
                CHECK(expected.TryAssign(edit.text.View()));
            } else if (!done) {
                CHECK(done.Error() == ErrorCode::OutOfMemory);
                CHECK(edit.insertions.IsEmpty());
                CHECK(edit.text.View().IsEmpty());
                ++failures;
            } else {
                CHECK(done.Value());
                CHECK(edit.text.View() == expected.View());
            }
        }

        if (failAt != 0) { // 첫 반복은 expected를 backing에 남긴다
            CHECK(backing.Stats().liveAllocations == before);
        }
    }

    CHECK(failures > 0);
}

} // namespace sparks_tools_level_script_edit_tests_file
