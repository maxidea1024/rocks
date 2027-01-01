#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LanguageCatalog.h>
#include <SparksCompiler/Source.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 문맥·수명 규칙 시험이다(Docs/Design/SparksLanguage 3.12절, S0413·S08xx). 규칙별 양성·음성
// 사례와 위치는 corpus `Conformance/Rules`가 맡고, 여기서는 진단 문장과 수정 예, 단계(Flow까지면
// 규칙 진단이 없다), 결정성, 할당 실패를 본다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_rules_tests_file {

namespace {

using C = DiagnosticCode;

class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : allocator_(allocator), sources(allocator), diagnostics(allocator),
          compilation(allocator, sources) {
    }

    // dependencies는 manifest의 dependencies 배열 안쪽 글자다(`"Lib"`).
    uint32 Package(StringView name, StringView dependencies = StringView()) noexcept {
        StringBuilder<128> path(allocator_);
        path.Append(name).Append("/SparksPackage.json5");
        StringBuilder<256> manifest(allocator_);
        manifest.Append("{ name: \"").Append(name).Append("\", sparks: 1, profile: \"full\"");
        if (!dependencies.IsEmpty()) {
            manifest.Append(", dependencies: [").Append(dependencies).Append("]");
        }

        manifest.Append(" }");
        auto id = sources.TryAdd(path.View(), manifest.View(), diagnostics);
        if (!id) {
            return NoPackage;
        }

        auto package = compilation.AddPackage(id.Value());
        return package ? package.Value() : NoPackage;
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

    bool Schema(StringView text) noexcept {
        auto id = sources.TryAdd("Schema/Engine.sparkbind.json", text, diagnostics);
        return id && compilation.AddBindingSchema(id.Value());
    }

    bool Check() noexcept {
        if (!compilation.Check(diagnostics)) {
            return false;
        }

        diagnostics.Sort(sources);
        return true;
    }

    // index번째 진단이 이 코드·위치·메시지·수정 예인지 본다(빈 explanation은 비교하지 않는다).
    bool Says(usize index, DiagnosticCode code, uint32 line, uint32 column, StringView message,
              StringView fix, StringView explanation = StringView()) noexcept {
        bool same = index < diagnostics.Count();
        if (same) {
            const Diagnostic& actual = diagnostics[index];
            const sparks::SourceLocation at =
                sources.Get(actual.Source()).Locate(actual.Span().begin);
            same = actual.Code() == code && actual.HasSpan() && at.line == line &&
                   at.column == column && actual.Message() == message && actual.Fix() == fix &&
                   (explanation.IsEmpty() || actual.Explanation() == explanation);
        }

        if (!same) {
            Print();
        }

        return same;
    }

    // code 진단의 수다.
    usize CountOf(DiagnosticCode code) const noexcept {
        usize count = 0;
        for (usize index = 0; index < diagnostics.Count(); ++index) {
            count += diagnostics[index].Code() == code ? 1 : 0;
        }

        return count;
    }

    void Print() const noexcept {
        StringBuilder<4096> out(allocator_);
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

// 시험용 엔진 schema다(한 줄에 타입 하나).
constexpr StringView EngineSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true, "fields": [ { "name": "Location", "id": "5a7e0000000000000000000000000101", "type": "vec3", "access": "readWrite" } ], "events": [ { "name": "Destroyed", "id": "5a7e0000000000000000000000000104" } ] },
{ "name": "LevelScript", "id": "5a7e0000000000000000000000000009", "kind": "object", "base": "Actor", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "World", "id": "5a7e0000000000000000000000000006", "kind": "object" },
{ "name": "Error", "id": "5a7e0000000000000000000000000008", "kind": "enum", "cases": [ "NotFound", "Busy" ] }
] })";

// 규칙 진단의 문장마다 하나씩 내는 프로그램이다(진단 여섯).
constexpr StringView RulesProgram = "event Actor.Pushed(by: Actor);\n"     // 1
                                    "\n"                                   // 2
                                    "class Door : ScriptableComponent {\n" // 3
                                    "    on Strat() {\n"                   // 4 S0803
                                    "    }\n"                              // 5
                                    "\n"                                   // 6
                                    "    on Owner.Destroyed() {\n"         // 7 S0816
                                    "        await NextTick();\n"          // 8
                                    "    }\n"                              // 9
                                    "\n"                                   // 10
                                    "    fn Ring(a: Actor) {\n"            // 11
                                    "        a.Destroyed();\n"             // 12 S0812
                                    "        emit a.Pushed(a);\n"          // 13
                                    "    }\n"                              // 14
                                    "\n"                                   // 15
                                    "    on Owner.Pushed(_: int) {\n"      // 16 S0810
                                    "    }\n"                              // 17
                                    "}\n"                                  // 18
                                    "\n"                                   // 19
                                    "class Stage : LevelScript {\n"        // 20
                                    "    @edit var Gate: Actor;\n"         // 21 S0413
                                    "\n"                                   // 22
                                    "    on Gate.Destroyed() {\n"          // 23
                                    "    }\n"                              // 24
                                    "}\n"                                  // 25
                                    "\n"                                   // 26
                                    "@restart\n"                           // 27 S0817
                                    "fn Top() {\n"                         // 28
                                    "}\n";                                 // 29

constexpr usize RulesProgramDiagnostics = 6;

} // namespace

namespace {

// 엔진 Event 인자가 struct·수학 값·Optional인 handler(ScriptRuntime 13장 d1b2): 매개변수 타입이
// 인자와 정확히 같으면 진단이 없고, 다르면 S0810이 schema 타입을 알려 준다.
constexpr StringView WideEventSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Pair", "id": "5a7e0000000000000000000000000020", "kind": "struct", "fields": [ { "name": "Open", "id": "5a7e0000000000000000000000000021", "type": "int32", "access": "readWrite" } ] },
{ "name": "Beacon", "id": "5a7e0000000000000000000000000030", "kind": "object", "events": [ { "name": "Paired", "id": "5a7e0000000000000000000000000031", "parameters": [ { "name": "pair", "type": "Pair" } ] }, { "name": "Moved", "id": "5a7e0000000000000000000000000032", "parameters": [ { "name": "where", "type": "vec3" } ] }, { "name": "Limited", "id": "5a7e0000000000000000000000000033", "parameters": [ { "name": "limit", "type": "int32?" } ] }, { "name": "Noted", "id": "5a7e0000000000000000000000000034", "parameters": [ { "name": "note", "type": "string?" } ] } ] }
] })";

constexpr StringView WideEventProgram = "class Ear : Actor {\n"                 // 1
                                        "    var Source: Beacon?;\n"            // 2
                                        "    on Source.Paired(_: Pair) {}\n"    // 3
                                        "    on Source.Moved(_: vec3) {}\n"     // 4
                                        "    on Source.Limited(_: int32?) {}\n" // 5
                                        "    on Source.Noted(_: string?) {}\n"  // 6
                                        "}\n"                                   // 7
                                        "\n"                                    // 8
                                        "class Bad : Actor {\n"                 // 9
                                        "    var Source: Beacon?;\n"            // 10
                                        "    on Source.Paired(_: int32) {}\n"   // 11 S0810
                                        "    on Source.Moved(_: vec2) {}\n"     // 12 S0810
                                        "    on Source.Limited(_: int32) {}\n"  // 13 S0810
                                        "    on Source.Noted(_: string) {}\n"   // 14 S0810
                                        "}\n";                                  // 15

constexpr usize WideEventDiagnostics = 4;

// const 엔진 함수 재정의 문맥(ScriptRuntime 41장 33.8.6·33.8.13)의 문장: const 문맥 문장과 fix,
// 문맥 attribute와 함께일 때 attribute가 막는 효과의 문장, 오류인 재정의의 효과를 부르는 쪽에
// 전하지 않음.
constexpr StringView ConstSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object" },
{ "name": "Gauge", "id": "5a7e0000000000000000000000000040", "kind": "object", "base": "Component", "scriptExtensible": true, "functions": [ { "name": "Label", "id": "5a7e0000000000000000000000000403", "overridable": true, "const": true, "returns": "string" }, { "name": "Stamp", "id": "5a7e0000000000000000000000000404", "effects": [ "wallClock" ], "returns": "float32" } ] }
] })";

constexpr StringView ConstProgram = "class Meter : Gauge {\n"                            // 1
                                    "    var Count = 0;\n"                               // 2
                                    "\n"                                                 // 3
                                    "    override fn Label(): string {\n"                // 4
                                    "        Count = 1;\n"                               // 5 const
                                    "        Note();\n"                                  // 6 const
                                    "        return \"m\";\n"                            // 7
                                    "    }\n"                                            // 8
                                    "\n"                                                 // 9
                                    "    fn Note() {\n"                                  // 10
                                    "        Count = 2;\n"                               // 11
                                    "    }\n"                                            // 12
                                    "}\n"                                                // 13
                                    "\n"                                                 // 14
                                    "class Timed : Gauge {\n"                            // 15
                                    "    var Ticks = 0;\n"                               // 16
                                    "\n"                                                 // 17
                                    "    @deterministic override fn Label(): string {\n" // 18
                                    "        Ticks = 1;\n"                               // 19 const
                                    "        _ = Stamp();\n"                    // 20 deterministic
                                    "        Peek();\n"                         // 21 deterministic
                                    "        return \"t\";\n"                   // 22
                                    "    }\n"                                   // 23
                                    "\n"                                        // 24
                                    "    fn Peek() {\n"                         // 25
                                    "        Ticks = 2;\n"                      // 26
                                    "        _ = Stamp();\n"                    // 27
                                    "    }\n"                                   // 28
                                    "}\n"                                       // 29
                                    "\n"                                        // 30
                                    "class Calm : Gauge {\n"                    // 31
                                    "    var Level = 0;\n"                      // 32
                                    "\n"                                        // 33
                                    "    @pure override fn Label(): string {\n" // 34
                                    "        Level = 1;\n"                      // 35 pure
                                    "        return \"c\";\n"                   // 36
                                    "    }\n"                                   // 37
                                    "}\n"                                       // 38
                                    "\n"                                        // 39
                                    "@pure fn Read(gauge: Gauge): string {\n"   // 40
                                    "    return gauge.Label();\n"               // 41 pure
                                    "}\n";                                      // 42

constexpr usize ConstProgramDiagnostics = 7;

// 네트워크 규칙(SL 14.2–14.4절)의 문장마다 하나씩 내는 프로그램이다.
constexpr StringView NetProgram = "open class Base : ScriptableComponent {\n"
                                  "    @edit @net var Peer: Base;\n"
                                  "    var Count = 0;\n"
                                  "    @net(Everyone) var Wide = 0;\n"
                                  "    @net(SkipOwner, Predicted) var Speed = 0.0;\n"
                                  "    @net(Min: 0) var Half = 0;\n"
                                  "    @rpc(Server, Validate: Gone) fn A() {}\n"
                                  "    @rpc(Server, Validate: Slow) fn B() {}\n"
                                  "    @rpc(Server, Validate: Slot) fn C() {}\n"
                                  "    @rpc(Server, Validate: Number) fn D() {}\n"
                                  "    @rpc(Server, Validate: Marks) fn E() {}\n"
                                  "    @rpc(Server, Validate: Quiet) open fn F() {}\n"
                                  "    @rpc(AllClients, RateLimit: 5) fn G() {}\n"
                                  "    @rpc(Server, Fast) fn H() {}\n"
                                  "    async fn Slow(): bool { await NextTick(); return true; }\n"
                                  "    fn Slot(value: int): bool { return value > 0; }\n"
                                  "    fn Number(): int { return 1; }\n"
                                  "    fn Marks(): bool { Count = 1; return true; }\n"
                                  "    open fn Quiet(): bool { return true; }\n"
                                  "    on Destroy() { Server.A(); }\n"
                                  "}\n"
                                  "class Loud : Base {\n"
                                  "    override fn Quiet(): bool { Count = 2; return true; }\n"
                                  "    @rpc(Server) override fn F() {}\n"
                                  "}\n";

// 언어 서버가 내는 attribute 인자와, 그 인자를 쓴 선언(진단이 없어야 한다)이다.
struct ArgumentUse {
    StringView attribute;
    StringView label;
    StringView declaration;
};

constexpr ArgumentUse ArgumentUses[] = {
    {"edit", "Min:", "@edit(Min: 0) var X = 1;"},
    {"edit", "Max:", "@edit(Max: 9) var X = 1;"},
    {"net", "OwnerOnly", "@net(OwnerOnly) var X = 1;"},
    {"net", "SkipOwner", "@net(SkipOwner) var X = 1;"},
    {"net", "InitialOnly", "@net(InitialOnly) var X = 1;"},
    {"net", "Predicted", "@net(Predicted) var X = 1;"},
    {"net", "Group:", "@net(Group: \"A\") var X = 1;"},
    {"net", "Min:", "@net(Min: 0, Max: 9) var X = 1;"},
    {"net", "Max:", "@net(Max: 9, Min: 0) var X = 1;"},
    {"net", "Precision:", "@net(Precision: 0.1) var X = 1.0;"},
    {"net", "MaxCount:", "@net(MaxCount: 4) var X = \"\";"},
    {"net", "MaxElementBytes:", "@net(MaxElementBytes: 9) var X: Array<string> = [];"},
    {"rpc", "Server", "@rpc(Server) fn X() {}"},
    {"rpc", "AllClients", "@rpc(AllClients) fn X() {}"},
    {"rpc", "OwnerClient", "@rpc(OwnerClient) fn X() {}"},
    {"rpc", "Reliable", "@rpc(Server, Reliable) fn X() {}"},
    {"rpc", "Unreliable", "@rpc(Server, Unreliable) fn X() {}"},
    {"rpc", "SkipOwner", "@rpc(AllClients, SkipOwner) fn X() {}"},
    {"rpc", "RateLimit:", "@rpc(Server, RateLimit: 5) fn X() {}"},
    {"rpc", "Burst:", "@rpc(Server, RateLimit: 5, Burst: 9) fn X() {}"},
    {"rpc",
     "Validate:", "@rpc(Server, Validate: Check) fn X() {} fn Check(): bool { return true; }"},
    {"tick", "Phase:", "@tick(Phase: PostPhysics) on Tick() {}"},
    {"tick", "Interval:", "@tick(Interval: 0.5) on Tick() {}"},
    {"tick", "Priority:", "@tick(Priority: 1) on Tick() {}"},
    {"cvar", "Help:", "@cvar(\"a.b\", Help: \"H\") var X = 1;"},
    {"cvar", "Min:", "@cvar(\"a.b\", Help: \"H\", Min: 0) var X = 1;"},
    {"cvar", "Max:", "@cvar(\"a.b\", Help: \"H\", Max: 9) var X = 1;"},
};

constexpr StringView ArgumentSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": "5a7e0000000000000000000000000005", "kind": "object", "scriptExtensible": true }
] })";

} // namespace

TEST(SparksRules_WideEventHandlerTypes) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(WideEventSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", WideEventProgram);
        REQUIRE(fixture.Check());
        if (fixture.diagnostics.Count() != WideEventDiagnostics) {
            fixture.Print();
        }

        REQUIRE(fixture.diagnostics.Count() == WideEventDiagnostics);
        const StringView why = "Handler parameter types match the arguments exactly.";
        CHECK(fixture.Says(0, C::HandlerSignature, 11, 25,
                           "Parameter 1 of 'Paired' has the type 'Pair'.", "Write 'Pair'.", why));
        CHECK(fixture.Says(1, C::HandlerSignature, 12, 24,
                           "Parameter 1 of 'Moved' has the type 'vec3'.", "Write 'vec3'.", why));
        CHECK(fixture.Says(2, C::HandlerSignature, 13, 26,
                           "Parameter 1 of 'Limited' has the type 'int32?'.", "Write 'int32?'.",
                           why));
        CHECK(fixture.Says(3, C::HandlerSignature, 14, 24,
                           "Parameter 1 of 'Noted' has the type 'string?'.", "Write 'string?'.",
                           why));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 진단 문장·수정 예·위치다.
TEST(SparksRules_Messages) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", RulesProgram);
        REQUIRE(fixture.Check());
        REQUIRE(fixture.diagnostics.Count() == RulesProgramDiagnostics);
        CHECK(fixture.Says(0, C::UnknownHook, 4, 8, "'Strat' is not a lifecycle hook.",
                           "Write 'on Start(...)'.",
                           "'on X()' with one name is a lifecycle hook; events are handled as "
                           "'on Source.Event()'."));
        CHECK(fixture.Says(1, C::MissingReentrancyPolicy, 7, 8,
                           "A handler that waits needs a reentrancy policy.",
                           "Add '@skipWhileBusy' to drop those events, or '@restart' to start "
                           "again.",
                           "While it waits, the same source can raise the event again."));
        CHECK(fixture.Says(2, C::EventCall, 12, 9, "An event is raised with 'emit', not called.",
                           "Write 'emit Source.Event(...)', or 'await Source.Event' to wait for "
                           "it."));
        CHECK(fixture.Says(3, C::HandlerSignature, 16, 24,
                           "Parameter 1 of 'Pushed' has the type 'Actor'.", "Write 'Actor'.",
                           "Handler parameter types match the arguments exactly."));
        CHECK(fixture.Says(4, C::LevelScriptRequiredObject, 21, 21,
                           "Object fields of a LevelScript must be optional.",
                           "Declare it as 'Actor?'.",
                           "Level actors can be destroyed during play, so a LevelScript reads "
                           "them through 'T?'."));
        CHECK(fixture.Says(5, C::MisplacedReentrancyPolicy, 27, 1,
                           "A reentrancy policy is only for event handlers and physics hooks.",
                           "Remove the attribute."));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// const 엔진 함수 재정의 문맥의 문장·fix다(33.8.13). Read의 Label 호출은 Meter·Calm의 쓰기를
// 가져오지 않는다(그 재정의 자리에서 알렸다).
TEST(SparksRules_ConstOverrideMessages) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(ConstSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", ConstProgram);
        REQUIRE(fixture.Check());
        if (fixture.diagnostics.Count() != ConstProgramDiagnostics) {
            fixture.Print();
        }

        REQUIRE(fixture.diagnostics.Count() == ConstProgramDiagnostics);
        const StringView readOnly =
            "Keep the override read-only; make the change in a hook or an event handler instead.";
        const StringView move = "Move this code to a hook or function that allows it, such as "
                                "'on Start()' or an event handler.";
        CHECK(fixture.Says(0, C::ContextEffect, 5, 9,
                           "An override of a const engine function cannot change fields.",
                           readOnly));
        CHECK(fixture.Says(1, C::ContextEffect, 6, 9,
                           "An override of a const engine function cannot change fields, and "
                           "'Note' does.",
                           readOnly));
        CHECK(fixture.Says(2, C::ContextEffect, 19, 9,
                           "An override of a const engine function cannot change fields.",
                           readOnly));
        CHECK(fixture.Says(3, C::ContextEffect, 20, 13,
                           "An '@deterministic' function cannot use input, output or the wall "
                           "clock.",
                           move));
        CHECK(fixture.Says(4, C::ContextEffect, 21, 9,
                           "An '@deterministic' function cannot use input, output or the wall "
                           "clock, and 'Peek' does.",
                           move));
        CHECK(fixture.Says(5, C::ContextEffect, 35, 9, "An '@pure' function cannot change fields.",
                           move));
        CHECK(fixture.Says(6, C::ContextEffect, 41, 12,
                           "An '@pure' function cannot call engine functions that are not pure.",
                           move));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 네트워크 규칙의 진단 문장·수정 예·위치다(SL 14.2–14.4절).
TEST(SparksRules_NetworkMessages) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", NetProgram);
        REQUIRE(fixture.Check());
        if (fixture.diagnostics.Count() != 14) {
            fixture.Print();
        }

        REQUIRE(fixture.diagnostics.Count() == 14);
        CHECK(fixture.Says(0, C::NotReplicable, 2, 26,
                           "A '@net' field of the object type 'Base' must be optional.",
                           "Write 'Base?'.",
                           "The object may not exist yet on the machine that receives the field; "
                           "it reads as 'null' until then."));
        CHECK(fixture.Says(1, C::AttributeArgument, 4, 10,
                           "'@net' takes one of 'OwnerOnly', 'SkipOwner' and 'InitialOnly', then "
                           "'Predicted', then named arguments.",
                           "Write '@net(OwnerOnly)'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(2, C::AttributeArgument, 5, 21,
                           "'Predicted' cannot be combined with 'SkipOwner'.",
                           "Write '@net(Predicted)' or '@net(OwnerOnly, Predicted)'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(3, C::AttributeArgument, 6, 10,
                           "'@net' takes 'Min:' and 'Max:' together.",
                           "Write both, as in '@net(Min: 0, Max: 100)'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(4, C::RpcValidate, 7, 28, "'Gone' is not a function of this class.",
                           "Write the name of an 'fn' of this class that returns 'bool'.",
                           "The server runs the 'Validate' function before the RPC body, with the "
                           "same arguments; 'false' disconnects the caller."));
        CHECK(fixture.Says(5, C::RpcValidate, 8, 28, "'Slow' cannot be 'async'.",
                           "Remove 'async'; the check answers at once.",
                           "The server runs the 'Validate' function before the RPC body, with the "
                           "same arguments; 'false' disconnects the caller."));
        CHECK(fixture.Says(6, C::RpcValidate, 9, 28, "'Slot' must take the same parameters as 'C'.",
                           "Give it the parameter types of 'C', in the same order.",
                           "The server runs the 'Validate' function before the RPC body, with the "
                           "same arguments; 'false' disconnects the caller."));
        CHECK(fixture.Says(7, C::RpcValidate, 10, 28, "'Number' must return 'bool'.",
                           "Return 'true' to accept the arguments and 'false' to reject them.",
                           "The server runs the 'Validate' function before the RPC body, with the "
                           "same arguments; 'false' disconnects the caller."));
        CHECK(fixture.Says(
            8, C::RpcValidate, 11, 28, "'Marks' cannot change fields.",
            "Only compute the answer from the arguments and the fields, as in an '@pure fn'.",
            "The server runs the 'Validate' function before the RPC body, with the same arguments; "
            "'false' disconnects the caller."));
        CHECK(fixture.Says(
            9, C::RpcValidate, 12, 28,
            "'Quiet' cannot change fields, and its override in 'Loud' does.",
            "Only compute the answer from the arguments and the fields, as in an '@pure fn'.",
            "The server runs the 'Validate' function before the RPC body, with the same arguments; "
            "'false' disconnects the caller."));
        CHECK(fixture.Says(10, C::AttributeArgument, 13, 22,
                           "'RateLimit' is only for '@rpc(Server)'.", "Remove the argument.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(11, C::AttributeArgument, 14, 18,
                           "'@rpc' takes 'Server', 'AllClients' or 'OwnerClient', then optionally "
                           "'Reliable' or 'Unreliable', then 'SkipOwner' or named arguments.",
                           "Write '@rpc(Server, Reliable)'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(12, C::ContextEffect, 20, 20, "'on Destroy()' cannot call RPCs.",
                           "Move this code to a hook or function that allows it, such as 'on "
                           "Start()' or an event handler."));
        CHECK(fixture.Says(
            13, C::AttributeNotAllowed, 24, 5, "'@rpc' cannot be written on an override.",
            "Remove '@rpc'.",
            "An override keeps the '@rpc' of the function it overrides, with all its arguments."));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 복제할 값의 모양·상한과 `@net` 인자의 진단 문장·수정 예·위치다(SL 14.2절, ScriptRuntime 56장).
TEST(SparksRules_NetLimitMessages) {
    constexpr StringView Program = R"(struct Tree {
    var Kids: Array<Tree> = [];
}
struct Loose {
    var Names: Array<string> = [];
}
struct Bare {
    @net var X = 0;
}
class Netted : ScriptableComponent {
    @net var A: Array<int>? = null;
    @net var B: Array<Array<int>> = [];
    @net var C: Set<Tag>;
    @net var D = Tree();
    @net var E: Array<string> = [];
    @net(MaxCount: 205) var F: Array<int> = [];
    @net var G = Loose();
    @net(Min: 1, Max: 1) var H = 1;
    @net(Min: 0, Max: 1) var I = 0.5;
    @net(Precision: 1, Min: 0, Max: 4294967296) var J = 0.5;
    @net(Precision: 1) var K: vec2;
    @net(MaxCount: 65536) var L = "";
    @net(MaxElementBytes: 9) var M = "";
    @net(Group: "A B") var N = 0;
}
)";
    constexpr usize Expected = 15;
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", Program);
        REQUIRE(fixture.Check());
        if (fixture.diagnostics.Count() != Expected) {
            fixture.Print();
        }

        REQUIRE(fixture.diagnostics.Count() == Expected);
        CHECK(fixture.Says(0, C::AttributeArgument, 8, 5,
                           "On a struct field '@net' takes 'Min:', 'Max:', 'Precision:', "
                           "'MaxCount:' and 'MaxElementBytes:', at least one of them.",
                           "Write '@net(MaxCount: 32)', and choose who receives the value on the "
                           "class field that holds the struct.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(
            1, C::NotReplicable, 11, 17,
            "The optional container 'Array<int>?' cannot be replicated.",
            "Remove '?', or put the container in a struct.",
            "A container is sent as its elements; an empty one already means no value."));
        CHECK(fixture.Says(
            2, C::NotReplicable, 12, 17,
            "A replicated container cannot hold 'Array<int>' as an element.",
            "Put it in a struct, and hold that struct.",
            "An element is sent as one value, not as another container or an optional value."));
        CHECK(fixture.Says(
            3, C::NotReplicable, 13, 17, "'Tag' cannot be a key of a replicated container.",
            "Use one of these types, or replicate an 'Array' of structs.",
            "Keys are 'bool', integers, enums, 'string', 'Soft<T>', 'Class<T>' or 'InputAction'."));
        CHECK(fixture.Says(4, C::NotReplicable, 14, 14,
                           "'Tree' contains itself, so it cannot be replicated.",
                           "Replicate the items in one 'Array' and refer to them by index.",
                           "The largest size of a replicated value must be known."));
        CHECK(fixture.Says(
            5, C::NetSchemaLimit, 15, 17,
            "This field can need 524999 bits, and a replicated container can use 16384.",
            "Lower 'MaxCount:' or 'MaxElementBytes:'; without them a container counts 64 elements "
            "and a string counts 1024 bytes.",
            "A container is sent whole when one element changes, so its largest size is limited."));
        CHECK(fixture.Says(
            6, C::NetSchemaLimit, 16, 32,
            "This field can need 16408 bits, and a replicated container can use 16384.",
            "Lower 'MaxCount:' (64 when omitted), or make the element smaller."));
        CHECK(fixture.Says(7, C::NetSchemaLimit, 17, 14,
                           "A container inside this field can need 524999 bits, and a replicated "
                           "container can use 16384.",
                           "Write '@net(MaxCount: ...)' on that container in the struct."));
        CHECK(fixture.Says(8, C::AttributeArgument, 18, 18,
                           "'Min' and 'Max' of '@net' must differ.",
                           "Write a range that holds every value the field can have.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(9, C::AttributeArgument, 19, 18,
                           "A range of a float field needs 'Precision:'.",
                           "Write '@net(Min: 0, Max: 1, Precision: 0.01)'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(10, C::AttributeArgument, 20, 32,
                           "The range has more than 4294967295 steps of 'Precision'.",
                           "Write a larger 'Precision:' or a smaller range.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(
            11, C::AttributeArgument, 21, 10, "'Precision' is only for float and 'vec3' fields.",
            "Remove 'Precision:'.", "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(
            12, C::AttributeArgument, 22, 20, "'MaxCount' is an integer from 1 to 65535.",
            "Write '@net(MaxCount: 64)'.", "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(13, C::AttributeArgument, 23, 10,
                           "'MaxElementBytes' is only for containers of 'string'.",
                           "Remove 'MaxElementBytes:'.",
                           "Attributes take only the arguments listed for them."));
        CHECK(fixture.Says(14, C::AttributeArgument, 24, 17,
                           "'Group' is a string of ASCII letters, digits and '_' that does not "
                           "start with a digit.",
                           "Write '@net(Group: \"Team\")'.",
                           "Attributes take only the arguments listed for them."));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 언어 서버의 인자 목록(LanguageAttributeArguments)과 검사가 같은 말을 한다: 목록의 인자마다 그
// 인자를 쓴 선언이 진단 없이 통과하고, 시험 표가 목록과 하나씩 맞는다.
TEST(SparksRules_AttributeArgumentList) {
    SystemAllocator allocator;
    const Span<const LanguageAttributeArgument> list = LanguageAttributeArguments();
    CHECK(list.Size() == sizeof(ArgumentUses) / sizeof(ArgumentUses[0]));
    for (const LanguageAttributeArgument& entry : list) {
        CHECK(!entry.help.IsEmpty());
        const ArgumentUse* use = nullptr;
        for (const ArgumentUse& candidate : ArgumentUses) {
            if (candidate.attribute == entry.attribute && candidate.label == entry.label) {
                use = &candidate;
            }
        }

        REQUIRE(use != nullptr);
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(ArgumentSchema));
        const uint32 game = fixture.Package("Game");
        StringBuilder<256> program(allocator);
        program.Append("class A : ").Append(entry.attribute == "cvar" ? "WorldService" : "Actor");
        program.Append(" { ").Append(use->declaration).Append(" }\n");
        REQUIRE(!program.HasFailed());
        fixture.Module(game, "Game", "Main.spark", program.View());
        REQUIRE(fixture.Check());
        if (fixture.diagnostics.Count() != 0) {
            fixture.Print();
        }

        CHECK(fixture.diagnostics.Count() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// S0815는 선언한 모듈의 import를 제시한다.
TEST(SparksRules_ExtensionEventImportMessage) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Combat/Signals.spark", "event Actor.Pushed(by: Actor);\n");
        fixture.Module(game, "Game", "Main.spark",
                       "class Bell : ScriptableComponent {\n    fn Ring(a: Actor) {\n        emit "
                       "a.Pushed(a);\n    }\n}\n");
        REQUIRE(fixture.Check());
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.Says(0, C::ExtensionEventNotImported, 3, 16,
                           "Extension event 'Pushed' is declared in module 'Combat.Signals', which "
                           "is not imported here.",
                           "Add 'import Combat.Signals;'."));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// Flow 단계까지면 규칙 진단이 없다(이벤트 호출은 그 단계에서 S0422로 본다).
TEST(SparksRules_FlowStageHasNoRuleDiagnostics) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", RulesProgram);
        REQUIRE(fixture.compilation.SetLastStage(CompilationStage::Flow));
        REQUIRE(fixture.Check());
        for (usize index = 0; index < fixture.diagnostics.Count(); ++index) {
            CHECK(static_cast<uint32>(fixture.diagnostics[index].Code()) < 800);
            CHECK(fixture.diagnostics[index].Code() != C::LevelScriptRequiredObject);
        }
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 입력이면 진단이 바이트 단위로 같다.
TEST(SparksRules_Deterministic) {
    SystemAllocator allocator;
    StringBuilder<8192> first(allocator);
    StringBuilder<8192> second(allocator);
    for (uint32 round = 0; round < 2; ++round) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(EngineSchema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", RulesProgram);
        REQUIRE(fixture.Check());
        REQUIRE(
            AppendDiagnostics(round == 0 ? first : second, fixture.sources, fixture.diagnostics));
    }

    CHECK(first.View() == second.View());
}

// 버린 저장 요청의 수정 예는 부른 함수에 맞는다: `SaveAndForget`은 `Save`에만 권한다.
TEST(SparksRules_DiscardedSaveRequestFixes) {
    constexpr StringView Schema =
        R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "SaveData", "id": "5a7e000000000000000000000000000a", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object" },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })";
    constexpr StringView Source = R"(class Hero : SaveData {
}
class C : ScriptableComponent {
    on Start() {
        let hero = Saves.New<Hero>();
        Saves.Save(hero, "a");
        _ = Saves.RestoreWorld(hero);
        Saves.Delete("a");
    }
}
)";
    constexpr StringView Message = "The result of this save request is dropped.";
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Schema(Schema));
        const uint32 game = fixture.Package("Game");
        fixture.Module(game, "Game", "Main.spark", Source);
        REQUIRE(fixture.Check());
        CHECK(fixture.Says(0, C::DiscardedResource, 6, 9, Message,
                           "Wait for it, as in 'await Saves.Save(...)', keep it in a 'let', or use "
                           "'Saves.SaveAndForget'."));
        CHECK(fixture.Says(1, C::DiscardedResource, 7, 13, Message,
                           "Wait for it before you open the level, as in 'await "
                           "Saves.RestoreWorld(...)', or keep it in a 'let'."));
        CHECK(fixture.Says(2, C::DiscardedResource, 8, 9, Message,
                           "Wait for it, as in 'let result = await ...;', or keep it in a 'let'."));
        CHECK(fixture.diagnostics.Count() == 3);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Check 안의 할당 하나하나를 실패시킨다. 실패는 OutOfMemory로만 돌아오고, 성공하면 진단이 깨끗한
// 실행과 같다.
TEST(SparksRules_AllocationFailureEverywhere) {
    SystemAllocator backing;
    uint64 checkAttempts = 0;
    StringBuilder<8192> clean(backing);
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= checkAttempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            allocator.DisableFailure();
            Fixture fixture(allocator);
            REQUIRE(fixture.Schema(EngineSchema));
            const uint32 game = fixture.Package("Game");
            fixture.Module(game, "Game", "Main.spark", RulesProgram);
            if (failAt != 0) {
                allocator.FailOnAttempt(failAt);
            }

            auto checked = fixture.compilation.Check(fixture.diagnostics);
            const uint64 attempts = allocator.Attempts();
            allocator.DisableFailure(); // 진단 문장 만들기는 실패시키지 않는다
            if (failAt == 0) {
                REQUIRE(checked);
                checkAttempts = attempts;
                fixture.diagnostics.Sort(fixture.sources);
                REQUIRE(fixture.diagnostics.Count() == RulesProgramDiagnostics);
                REQUIRE(AppendDiagnostics(clean, fixture.sources, fixture.diagnostics));
            } else if (checked) {
                fixture.diagnostics.Sort(fixture.sources);
                StringBuilder<8192> text(backing);
                REQUIRE(AppendDiagnostics(text, fixture.sources, fixture.diagnostics));
                CHECK(text.View() == clean.View());
            } else {
                ++failures;
                CHECK(checked.Error() == ErrorCode::OutOfMemory);
            }
        }
        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(failures > 0);
}

} // namespace sparks_rules_tests_file
