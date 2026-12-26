#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// host가 정의하는 선언 파일(`.sparkbind.json5` — Docs/Design/ScriptRuntime/53-EI12.ko.md 53.3절)
// 시험이다: JSON5와 표지, 허용하지 않는 key, `extends`의 이름 해석과 거부, 파일 사이 중복, 할당
// 실패.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_host_schema_tests_file {

namespace {

using C = DiagnosticCode;

struct Expected {
    DiagnosticCode code;
    StringView path;
    uint32 line = 0;
    uint32 column = 0;
};

class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : allocator_(allocator), sources(allocator), diagnostics(allocator),
          compilation(allocator, sources) {
    }

    uint32 Package(StringView folder, StringView manifest) noexcept {
        StringBuilder<128> path(allocator_);
        path.Append(folder).Append("/SparksPackage.json5");
        auto id = sources.TryAdd(path.View(), manifest, diagnostics);
        if (!id) {
            return NoPackage;
        }

        auto package = compilation.AddPackage(id.Value());
        return package ? package.Value() : NoPackage;
    }

    uint32 SimplePackage(StringView name, StringView dependencies = StringView()) noexcept {
        StringBuilder<256> manifest(allocator_);
        manifest.Append("{ name: \"").Append(name).Append("\", sparks: 1, profile: \"full\"");
        if (!dependencies.IsEmpty()) {
            manifest.Append(", dependencies: [").Append(dependencies).Append("]");
        }

        manifest.Append(" }");
        return Package(name, manifest.View());
    }

    uint32 Module(uint32 package, StringView folder, StringView path, StringView text) noexcept {
        StringBuilder<128> display(allocator_);
        display.Append(folder).Append("/").Append(path);
        auto id = sources.TryAdd(display.View(), text, diagnostics);
        if (!id) {
            return NoModule;
        }

        auto module = compilation.AddModule(package, id.Value(), path);
        return module ? module.Value() : NoModule;
    }

    bool Schema(StringView path, StringView text) noexcept {
        auto id = sources.TryAdd(path, text, diagnostics);
        return id && compilation.AddBindingSchema(id.Value());
    }

    bool Check() noexcept {
        if (!compilation.Check(diagnostics)) {
            return false;
        }

        diagnostics.Sort(sources);
        return true;
    }

    bool Reports(Span<const Expected> expected) noexcept {
        bool same = diagnostics.Count() == expected.Size();
        for (usize index = 0; same && index < expected.Size(); ++index) {
            const Diagnostic& actual = diagnostics[index];
            const SourceFile& file = sources.Get(actual.Source());
            same = actual.Code() == expected[index].code && file.Path() == expected[index].path;
            if (same && expected[index].line == 0) {
                same = !actual.HasSpan();
            } else if (same) {
                const sparks::SourceLocation location = file.Locate(actual.Span().begin);
                same = actual.HasSpan() && location.line == expected[index].line &&
                       location.column == expected[index].column;
            }
        }

        if (!same) {
            Print();
        }

        return same;
    }

    bool Reports(DiagnosticCode code, StringView path, uint32 line, uint32 column) noexcept {
        const Expected expected[] = {{code, path, line, column}};
        return Reports(expected);
    }

    bool Clean() noexcept {
        return Reports(Span<const Expected>());
    }

    // index번째 진단의 메시지·설명·수정 예가 이것인지 본다(빈 explanation은 비교하지 않는다).
    bool Says(usize index, StringView message, StringView fix,
              StringView explanation = StringView()) noexcept {
        if (index >= diagnostics.Count()) {
            Print();
            return false;
        }

        const Diagnostic& actual = diagnostics[index];
        const bool same = actual.Message() == message && actual.Fix() == fix &&
                          (explanation.IsEmpty() || actual.Explanation() == explanation);
        if (!same) {
            Print();
        }

        return same;
    }

    // 사용자 선언 심볼을 이름과 종류로 찾는다(처음 것).
    uint32 Find(StringView name, SymbolKind kind) const noexcept {
        const Span<const Symbol> symbols = compilation.Symbols();
        for (uint32 index = 0; index < symbols.Size(); ++index) {
            if (symbols[index].name == name && symbols[index].kind == kind) {
                return index;
            }
        }

        return NoSymbol;
    }

    StringView Message(usize index) const noexcept {
        return index < diagnostics.Count() ? diagnostics[index].Message() : StringView();
    }

    void Print() const noexcept {
        StringBuilder<2048> out(allocator_);
        static_cast<void>(AppendDiagnostics(out, sources, diagnostics));
        platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
    }

private:
    Allocator& allocator_;

public:
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
};

// 빌드가 만드는 쪽을 흉내 낸 schema다(타입만 있고 host 정의 함수는 없다).
constexpr StringView EngineSchema =
    R"({ "format": 1, "package": "Rocks", "module": "World", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true, "functions": [ { "name": "Jump", "id": "5a7e0000000000000000000000000103" } ] },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object" },
{ "name": "Pawn", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Actor", "scriptExtensible": true },
{ "name": "World", "id": "5a7e0000000000000000000000000004", "kind": "object" },
{ "name": "Place", "id": "5a7e0000000000000000000000000005", "kind": "struct" },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000006", "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// 사람이 적는 쪽이다. 주석·따옴표 없는 key·끝 쉼표를 쓴다.
constexpr StringView HostSchema = R"({
    // 실행 host가 정의한다.
    format: 1, package: "Rocks", module: "ScriptWorld", hostDefined: true,
    types: [
        { name: 'Error', id: '5a7e0000000000000000000000000025', kind: 'enum',
          cases: ['NotFound', 'Busy'] },
        { name: 'LoopHandle', id: '5a7e0000000000000000000000000020', kind: 'object', held: true,
          functions: [ { name: 'Stop', id: '5a7e0000000000000000000000000021' } ] },
        { extends: 'World', functions: [
            { name: 'SpawnActor', id: '5a7e0000000000000000000000000022', effects: ['spawn'],
              typeParameters: [ { name: 'T', constraint: 'Actor' } ],
              parameters: [ { name: 'at', type: 'vec3' } ], returns: 'T?' },
            { name: 'StartLoop', id: '5a7e0000000000000000000000000023', effects: ['acquire'],
              returns: 'LoopHandle' },
        ] },
        { extends: 'Actor', events: [
            { name: 'Touched', id: '5a7e0000000000000000000000000024',
              parameters: [ { name: 'other', type: 'Actor?' } ] },
        ] },
    ],
})";

// 유형 하나만 든 host 정의 파일의 원문이다(types 배열의 내용).
bool AddHost(Fixture& fixture, StringView path, StringView module, StringView types) noexcept {
    SystemAllocator allocator;
    StringBuilder<1024> text(allocator);
    text.Append("{ format: 1, package: 'Rocks', module: '")
        .Append(module)
        .Append("', hostDefined: true, types: [\n")
        .Append(types)
        .Append("\n] }");
    return !text.HasFailed() && fixture.Schema(path, text.View());
}

} // namespace

// 다른 파일이 더한 함수·이벤트가 대상 타입의 멤버로 해석되고 기반 사슬로도 보인다. 심볼은 주인이
// 대상 타입이고 schema는 선언한 파일이다.
TEST(SparksHostSchema_ExtendsAddsMembers) {
    // 파일을 더한 순서와 무관하다.
    for (const bool hostFirst : {false, true}) {
        SystemAllocator allocator;
        {
            Fixture fixture(allocator);
            if (hostFirst) {
                REQUIRE(fixture.Schema("Schema/ScriptWorld.sparkbind.json5", HostSchema));
            }

            REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
            if (!hostFirst) {
                REQUIRE(fixture.Schema("Schema/ScriptWorld.sparkbind.json5", HostSchema));
            }

            const uint32 game = fixture.SimplePackage("Game");
            fixture.Module(game, "Game", "Main.spark",
                           "class Door : Pawn {\n"
                           "    on this.Touched(other: Actor?) {\n"
                           "        _ = other;\n"
                           "        let made = World.SpawnActor<Door>(vec3(0.0, 0.0, 0.0));\n"
                           "        _ = made;\n"
                           "    }\n"
                           "}\n"
                           "class Hum : ScriptableComponent {\n"
                           "    var Hold: LoopHandle?;\n"
                           "    var Last: Error = Error.Busy;\n"
                           "    fn Run() {\n"
                           "        Hold = World.StartLoop();\n"
                           "    }\n"
                           "}\n");
            REQUIRE(fixture.Check());
            CHECK(fixture.Clean());
            const Span<const Symbol> symbols = fixture.compilation.Symbols();
            const uint32 spawn = fixture.Find("SpawnActor", SymbolKind::EngineFunction);
            const uint32 touched = fixture.Find("Touched", SymbolKind::EngineEvent);
            REQUIRE(spawn != NoSymbol && touched != NoSymbol);
            CHECK(symbols[spawn].owner == fixture.Find("World", SymbolKind::EngineType));
            CHECK(symbols[touched].owner == fixture.Find("Actor", SymbolKind::EngineType));
            const BindingSchema& declared = fixture.compilation.Schema(symbols[spawn].index);
            CHECK(declared.IsHostDefined());
            CHECK(declared.Module() == StringView("ScriptWorld"));
            CHECK(declared.Text(declared.Functions()[symbols[spawn].item].id) ==
                  StringView("5a7e0000000000000000000000000022"));
            CHECK(declared.Extensions().Size() == 2);
        }
        CHECK(allocator.Stats().liveAllocations == 0);
    }
}

// 더한 이벤트·함수의 이름도 상속한 멤버다: 같은 이름을 들여오면 S0311이다.
TEST(SparksHostSchema_ExtendedNamesAreInherited) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(fixture.Schema("Schema/ScriptWorld.sparkbind.json5", HostSchema));
        const uint32 game = fixture.SimplePackage("Game");
        fixture.Module(game, "Game", "Marks.spark", "struct Touched { var X: int = 0; }\n");
        fixture.Module(game, "Game", "Main.spark",
                       "import Marks;\n"
                       "class Door : Actor { }\n"
                       "fn Read(mark: Touched): int { return mark.X; }\n");
        REQUIRE(fixture.Check());
        CHECK(fixture.Reports(C::ImportConflict, "Game/Main.spark", 1, 8));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 대상이 없거나 object가 아니면 그 자리에 내고 그 항목만 쓰지 않는다. 이름이 겹치는 멤버도 그
// 멤버만 뺀다.
TEST(SparksHostSchema_ExtendsRejects) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/A.sparkbind.json5", "A",
                        "{ extends: 'Missing', functions: [ { name: 'F', id: "
                        "'5a7e0000000000000000000000000030' } ] },\n"
                        "{ extends: 'Place', functions: [ { name: 'F', id: "
                        "'5a7e0000000000000000000000000031' } ] },\n"
                        "{ extends: 'Actor', functions: [ { name: 'Jump', id: "
                        "'5a7e0000000000000000000000000032' }, { name: 'Wave', id: "
                        "'5a7e0000000000000000000000000033' } ] }"));
        REQUIRE(AddHost(fixture, "Schema/B.sparkbind.json5", "B",
                        "{ extends: 'Actor', events: [ { name: 'Wave', id: "
                        "'5a7e0000000000000000000000000034' } ] }"));
        REQUIRE(fixture.Check());
        const Expected expected[] = {{C::InvalidBindingSchema, "Schema/A.sparkbind.json5", 2, 12},
                                     {C::InvalidBindingSchema, "Schema/A.sparkbind.json5", 3, 12},
                                     {C::InvalidBindingSchema, "Schema/A.sparkbind.json5", 4, 42},
                                     {C::InvalidBindingSchema, "Schema/B.sparkbind.json5", 2, 39}};
        CHECK(fixture.Reports(expected));
        constexpr StringView Fix = "Fix the declaration file next to the module's Build.cs.";
        CHECK(fixture.Says(
            0, "Extended type 'Missing' is not an object type of the binding schemas.", Fix));
        CHECK(fixture.Says(2, "Type 'Actor' already has a member 'Jump'.", Fix));
        CHECK(fixture.Says(3, "Type 'Actor' already has a member 'Wave'.", Fix));
        CHECK(fixture.Find("Wave", SymbolKind::EngineFunction) != NoSymbol);
        CHECK(fixture.Find("Wave", SymbolKind::EngineEvent) == NoSymbol);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 대상의 기반이나 파생 타입에 있는 이름도 더할 수 없다. 사슬 밖의 같은 이름은 괜찮다.
TEST(SparksHostSchema_ExtendsRejectsInheritedNames) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", R"({
"format": 1, "package": "Rocks", "module": "World", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "functions": [
  { "name": "Jump", "id": "5a7e0000000000000000000000000002" } ] },
{ "name": "Pawn", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Actor" },
{ "name": "Hero", "id": "5a7e0000000000000000000000000004", "kind": "object", "base": "Pawn", "functions": [
  { "name": "Cast", "id": "5a7e0000000000000000000000000005" } ] },
{ "name": "World", "id": "5a7e0000000000000000000000000006", "kind": "object" } ] })"));
        REQUIRE(AddHost(fixture, "Schema/A.sparkbind.json5", "A",
                        "{ extends: 'Pawn', functions: [ { name: 'Jump', id: "
                        "'5a7e0000000000000000000000000030' }, { name: 'Cast', id: "
                        "'5a7e0000000000000000000000000031' } ] },\n"
                        "{ extends: 'World', functions: [ { name: 'Jump', id: "
                        "'5a7e0000000000000000000000000032' } ] }"));
        REQUIRE(fixture.Check());
        REQUIRE(fixture.diagnostics.Count() == 2);
        constexpr StringView Fix = "Fix the declaration file next to the module's Build.cs.";
        CHECK(fixture.Says(
            0, "Type 'Pawn' cannot get a member 'Jump': its base type 'Actor' already has one.",
            Fix));
        CHECK(fixture.Says(
            1, "Type 'Pawn' cannot get a member 'Cast': its derived type 'Hero' already has one.",
            Fix));
    }
    {
        // 읽지 못한 schema가 있으면 그 원인만 낸다.
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", "{ \"format\": 1, "));
        REQUIRE(AddHost(fixture, "Schema/A.sparkbind.json5", "A",
                        "{ extends: 'Actor', functions: [ { name: 'Jump', id: "
                        "'5a7e0000000000000000000000000030' } ] }"));
        REQUIRE(fixture.Check());
        CHECK(fixture.diagnostics.Count() == 1);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표지와 파일 이름은 함께 간다. 생성 파일은 `extends`도 표지도 쓸 수 없고 JSON5가 아니다.
TEST(SparksHostSchema_MarkerAndName) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/A.sparkbind.json5",
                               "{ format: 1, package: 'Rocks', module: 'A', types: [] }"));
        REQUIRE(fixture.Schema(
            "Schema/B.sparkbind.json5",
            "{ format: 1, package: 'Rocks', module: 'B', hostDefined: false, types: [] }"));
        REQUIRE(fixture.Schema("Schema/C.sparkbind.json",
                               R"({ "format": 1, "package": "Rocks", "module": "C",
"hostDefined": true, "types": [] })"));
        REQUIRE(fixture.Schema("Schema/D.sparkbind.json",
                               R"({ "format": 1, "package": "Rocks", "module": "D", "types": [
{ "extends": "Actor" } ] })"));
        REQUIRE(fixture.Schema("Schema/E.sparkbind.json",
                               "{ format: 1, package: 'Rocks', module: 'E', types: [] }"));
        REQUIRE(fixture.Schema("Schema/F.sparkbind.json5", "{ format: }"));
        REQUIRE(fixture.Check());
        const Expected expected[] = {{C::InvalidBindingSchema, "Schema/A.sparkbind.json5", 1, 1},
                                     {C::InvalidBindingSchema, "Schema/B.sparkbind.json5", 1, 58},
                                     {C::InvalidBindingSchema, "Schema/C.sparkbind.json", 2, 16},
                                     {C::InvalidBindingSchema, "Schema/D.sparkbind.json", 2, 14},
                                     {C::InvalidBindingSchema, "Schema/E.sparkbind.json", 1, 3},
                                     {C::InvalidBindingSchema, "Schema/F.sparkbind.json5", 1, 11}};
        CHECK(fixture.Reports(expected));
        CHECK(fixture.Message(0) ==
              StringView("A .sparkbind.json5 file needs 'hostDefined: true'."));
        CHECK(fixture.Message(3) == StringView("'extends' is only for a .sparkbind.json5 file."));
        CHECK(fixture.Message(4) == StringView("The binding schema is not valid JSON."));
        CHECK(fixture.Message(5) == StringView("The binding schema is not valid JSON5."));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 저장소나 C++ 가상 함수가 있어야 하는 것은 host 정의 파일에 적을 수 없다.
TEST(SparksHostSchema_KeysThatNeedCpp) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(AddHost(fixture, "Schema/A.sparkbind.json5", "A",
                        "{ name: 'X', id: '5a7e0000000000000000000000000040', kind: 'object', "
                        "fields: [] },\n"
                        "{ name: 'Y', id: '5a7e0000000000000000000000000041', kind: 'struct' },\n"
                        "{ name: 'Z', id: '5a7e0000000000000000000000000042', kind: 'object', "
                        "functions: [\n"
                        "{ name: 'F', id: '5a7e0000000000000000000000000043', overridable: true }"
                        "] },\n"
                        "{ extends: 'X', name: 'X' },\n"
                        "{ extends: 'X', fields: [] }"));
        REQUIRE(fixture.Check());
        CHECK(fixture.diagnostics.Count() == 5);
        CHECK(fixture.Message(0) ==
              StringView("Key 'fields' is not a key of a host-defined type."));
        CHECK(fixture.Message(1) ==
              StringView("A host-defined type must be an object or enum type."));
        CHECK(fixture.Message(2) ==
              StringView("Key 'overridable' is not a key of a host-defined function."));
        CHECK(fixture.Message(3) == StringView("Key 'name' is not a key of a type extension."));
        CHECK(fixture.Message(4) == StringView("Key 'fields' is not a key of a type extension."));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// `fullOnly` 함수는 core 패키지에서 부를 수 없다(S1113). 빌드가 만드는 파일의 key는 아니다.
TEST(SparksHostSchema_FullOnlyFunction) {
    constexpr StringView Host = "{ extends: 'World', functions: [\n"
                                "{ name: 'Prepare', id: '5a7e0000000000000000000000000051', "
                                "fullOnly: true },\n"
                                "{ name: 'Look', id: '5a7e0000000000000000000000000052' }] }";
    constexpr StringView Program = "class Door : Actor {\n"
                                   "    fn Open() {\n"
                                   "        World.Look();\n"
                                   "        World.Prepare();\n"
                                   "    }\n"
                                   "}\n";
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/A.sparkbind.json5", "A", Host));
        const uint32 core =
            fixture.Package("Core", "{ name: \"Core\", sparks: 1, profile: \"core\" }");
        fixture.Module(core, "Core", "Main.spark", Program);
        fixture.Module(fixture.SimplePackage("Full"), "Full", "Main.spark", Program);
        REQUIRE(fixture.Check());
        REQUIRE(fixture.Reports(DiagnosticCode::FullProfileOnly, "Core/Main.spark", 4, 9));
        CHECK(fixture.Says(0, "'Prepare' needs the full profile.",
                           "Set profile: \"full\" in SparksPackage.json5, or remove this call.",
                           "This package uses profile: \"core\"."));
    }
    {
        Fixture fixture(allocator);
        REQUIRE(
            fixture.Schema("Schema/A.sparkbind.json",
                           "{ \"format\": 1, \"package\": \"Rocks\", \"module\": \"A\", "
                           "\"types\": [ { \"name\": \"Thing\", \"id\": "
                           "\"5a7e0000000000000000000000000061\", \"kind\": \"object\", "
                           "\"functions\": [ { \"name\": \"F\", \"id\": "
                           "\"5a7e0000000000000000000000000062\", \"fullOnly\": true } ] } ] }"));
        REQUIRE(fixture.Check());
        CHECK(fixture.diagnostics.Count() == 1);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// C++ 모듈 하나에 생성 파일 하나와 host 정의 파일 하나까지다. ID는 두 종류가 함께 하나씩이다.
TEST(SparksHostSchema_OneFileOfEachKindPerModule) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/World.sparkbind.json5", "World",
                        "{ extends: 'World', functions: [ { name: 'F', id: "
                        "'5a7e0000000000000000000000000050' } ] }"));
        REQUIRE(AddHost(fixture, "Schema/Other.sparkbind.json5", "World", ""));
        REQUIRE(AddHost(fixture, "Schema/Third.sparkbind.json5", "Third",
                        "{ extends: 'World', functions: [ { name: 'G', id: "
                        "'5a7e0000000000000000000000000103' } ] }"));
        REQUIRE(fixture.Check());
        const Expected expected[] = {
            {C::InvalidBindingSchema, "Schema/Other.sparkbind.json5", 1, 40},
            {C::InvalidBindingSchema, "Schema/Third.sparkbind.json5", 2, 51}};
        CHECK(fixture.Reports(expected));
        CHECK(fixture.compilation.SchemaIsValid(1));
        CHECK(!fixture.compilation.SchemaIsValid(2));
        CHECK(!fixture.compilation.SchemaIsValid(3));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 유지 자원 타입으로 선언한 엔진 함수 매개변수에는 담은 이름을 그대로 준다(SL 3.14절 SD104). 필드와
// 지역, 수신자와 같은 값, 괄호, null을 받는다. 기반 타입이나 타입 매개변수로 받는 자리, 새로 얻은
// 자원, Sparks 함수에 주는 것은 그대로 오류다.
constexpr StringView BorrowTypes =
    "{ name: 'Sheet', id: '5a7e0000000000000000000000000070', kind: 'object', base: 'Actor', "
    "held: true, functions: [ { name: 'Draw', id: '5a7e0000000000000000000000000071', "
    "parameters: [ { name: 'ink', type: 'Ink?' } ] }, "
    "{ name: 'Copy', id: '5a7e0000000000000000000000000072', "
    "parameters: [ { name: 'count', type: 'int' }, { name: 'from', type: 'Sheet?' } ] } ] },\n"
    "{ name: 'Ink', id: '5a7e0000000000000000000000000073', kind: 'object', held: true },\n"
    "{ extends: 'World', functions: [ "
    "{ name: 'MakeSheet', id: '5a7e0000000000000000000000000074', effects: ['acquire'], "
    "returns: 'Sheet?' }, "
    "{ name: 'MakeInk', id: '5a7e0000000000000000000000000075', effects: ['acquire'], "
    "returns: 'Ink?' }, "
    "{ name: 'Keep', id: '5a7e0000000000000000000000000076', "
    "parameters: [ { name: 'thing', type: 'Actor?' } ] }, "
    "{ name: 'Any', id: '5a7e0000000000000000000000000077', "
    "typeParameters: [ { name: 'T', constraint: 'Actor' } ], "
    "parameters: [ { name: 'thing', type: 'T?' } ] } ] }";

TEST(SparksHostSchema_HeldArgumentsAreBorrowed) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/Paint.sparkbind.json5", "Paint", BorrowTypes));
        const uint32 game = fixture.SimplePackage("Game");
        fixture.Module(game, "Game", "Main.spark",
                       "class Painter : ScriptableComponent {\n"
                       "    var Page: Sheet?;\n"
                       "    var Color: Ink?;\n"
                       "    fn Paint() {\n"
                       "        Page = World.MakeSheet();\n"
                       "        Color = World.MakeInk();\n"
                       "        Page?.Draw(Color);\n"
                       "        Page?.Draw((Color));\n"
                       "        Page?.Draw(null);\n"
                       "        Page?.Copy(2, Page);\n"
                       "    }\n"
                       "    async fn Local() {\n"
                       "        let page = World.MakeSheet() ?? return;\n"
                       "        let ink = World.MakeInk() ?? return;\n"
                       "        page.Draw(ink);\n"
                       "        await Delay(1.0, Clock.Game);\n"
                       "    }\n"
                       "}\n");
        REQUIRE(fixture.Check());
        CHECK(fixture.Clean());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksHostSchema_HeldArgumentsStayWithTheirVariable) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/Paint.sparkbind.json5", "Paint", BorrowTypes));
        const uint32 game = fixture.SimplePackage("Game");
        fixture.Module(game, "Game", "Main.spark",
                       "class Painter : ScriptableComponent {\n"
                       "    var Page: Sheet?;\n"
                       "    var Color: Ink?;\n"
                       "    fn Take(thing: Actor?) { _ = thing; }\n"
                       "    fn Paint() {\n"
                       "        World.Keep(Page);\n"
                       "        World.Any<Actor>(Page);\n"
                       "        Take(Page);\n"
                       "        Page?.Draw(World.MakeInk());\n"
                       "    }\n"
                       "}\n");
        REQUIRE(fixture.Check());
        const Expected expected[] = {{C::ResourceMoved, "Game/Main.spark", 6, 20},
                                     {C::ResourceMoved, "Game/Main.spark", 7, 26},
                                     {C::ResourceMoved, "Game/Main.spark", 8, 14},
                                     {C::ResourcePlacement, "Game/Main.spark", 9, 20}};
        CHECK(fixture.Reports(expected));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 기다리는 엔진 함수는 유지 자원을 받지 않는다(기다리는 동안 담은 변수가 끝날 수 있다).
TEST(SparksHostSchema_AsyncFunctionsTakeNoHeldResource) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
        REQUIRE(AddHost(fixture, "Schema/Paint.sparkbind.json5", "Paint",
                        "{ name: 'Ink', id: '5a7e0000000000000000000000000073', kind: 'object', "
                        "held: true },\n"
                        "{ extends: 'World', functions: [\n"
                        "{ name: 'Dry', id: '5a7e0000000000000000000000000078', async: true, "
                        "parameters: [ { name: 'ink', type: 'Ink?' } ] } ] }"));
        REQUIRE(fixture.Check());
        CHECK(fixture.Reports(C::InvalidBindingSchema, "Schema/Paint.sparkbind.json5", 4, 1));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 어느 할당이 실패해도 새지 않고 실패를 돌려준다.
TEST(SparksHostSchema_AllocationFailures) {
    SystemAllocator backing;
    uint64 attempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            allocator.DisableFailure();
            Fixture fixture(allocator);
            REQUIRE(fixture.Schema("Schema/World.sparkbind.json", EngineSchema));
            REQUIRE(fixture.Schema("Schema/ScriptWorld.sparkbind.json5", HostSchema));
            REQUIRE(AddHost(fixture, "Schema/Bad.sparkbind.json5", "Bad",
                            "{ extends: 'Actor', functions: [ { name: 'Jump', id: "
                            "'5a7e0000000000000000000000000060' } ] },\n"
                            "{ extends: 'Nope' }"));
            if (failAt == 0) {
                allocator.DisableFailure(); // 깨끗한 실행: Check의 할당 수를 센다
            } else {
                allocator.FailOnAttempt(failAt);
            }

            auto checked = fixture.compilation.Check(fixture.diagnostics);
            if (failAt == 0) {
                attempts = allocator.Attempts();
                CHECK(checked);
                CHECK(fixture.diagnostics.Count() == 2);
            } else if (!checked) {
                CHECK(checked.Error() == ErrorCode::OutOfMemory);
                ++failures;
            }
        }
        CHECK(backing.Stats().liveAllocations == 0);
    }
    CHECK(failures != 0);
}

} // namespace sparks_host_schema_tests_file
