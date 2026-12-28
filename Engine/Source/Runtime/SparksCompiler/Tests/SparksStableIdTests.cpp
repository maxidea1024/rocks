#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 안정 ID 시험이다(Docs/Design/SparksBytecode.ko.md 6.1절, LC4d): 선언의 이름 키와 발급 대기 목록,
// manifest와 맞춘 S1005(사라진 데이터 연결 ID)·`@formerly`·은퇴 항목, manifest 형식 오류 S1006,
// 진단이 난 모듈의 제외, 맞춤 순서(alias·은퇴 이름 S1007, 이중 사용 S1008), type rename의 멤버
// 승계, 전체 키 `@formerly`(모듈 이동), interface 구현 함수, subobject 판정, class 이벤트의
// FieldId(형식 15), 할당 실패.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_stable_id_tests_file {

namespace {

constexpr StringView EngineSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true, "events": [ { "name": "Destroyed", "id": "5a7e0000000000000000000000000104" } ] },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true, "fields": [
  { "name": "Heft", "computed": true, "getter": "5a7e0000000000000000000000000302", "setter": "5a7e0000000000000000000000000303", "type": "float64", "access": "readWrite" },
  { "name": "Tally", "computed": true, "getter": "5a7e0000000000000000000000000304", "type": "int32", "access": "read" } ] },
{ "name": "World", "id": "5a7e0000000000000000000000000006", "kind": "object" },
{ "name": "WorldService", "id": "5a7e0000000000000000000000000009", "kind": "object", "scriptExtensible": true },
{ "name": "Pack", "id": "5a7e0000000000000000000000000008", "kind": "asset" },
{ "name": "Usable", "id": "5a7e0000000000000000000000000007", "kind": "interface", "functions": [ { "name": "Use", "id": "5a7e0000000000000000000000000701" } ] }
] })";

// 이름 키를 받는 선언(type·field·enumCase·handler·RPC)과 받지 않는 선언(최상위 fn·일반 메서드).
constexpr StringView Program = R"(enum Side { Left, Right }

struct Stats {
    var Level: int = 1;
}

class Door : ScriptableComponent {
    @save var Open = false;
    var Info = Stats();

    on Owner.Destroyed() {
    }

    @rpc(Server) fn Request() {
        Open = true;
    }

    fn Plain() {
    }
}

fn Helper(): int {
    return 1;
}
)";

class Fixture final {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources) {
    }

    bool Build(StringView program, StringView manifest = StringView(),
               StringView second = StringView()) noexcept {
        auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", EngineSchema, diagnostics);
        auto package = sources.TryAdd("Game/SparksPackage.json5", packageText, diagnostics);
        auto main = sources.TryAdd("Game/Doors/Door.spark", program, diagnostics);
        if (!schema || !package || !main || !compilation.AddBindingSchema(schema.Value())) {
            return false;
        }

        auto added = compilation.AddPackage(package.Value());
        if (!added || !compilation.AddModule(added.Value(), main.Value(), "Doors/Door.spark")) {
            return false;
        }

        if (!second.IsEmpty()) {
            auto other = sources.TryAdd("Game/Broken.spark", second, diagnostics);
            if (!other || !compilation.AddModule(added.Value(), other.Value(), "Broken.spark")) {
                return false;
            }
        }

        if (!manifest.IsEmpty()) {
            auto ids = sources.TryAdd("Game/Game.rocksids.json", manifest, diagnostics);
            if (!ids || !compilation.AddIdManifest(added.Value(), ids.Value())) {
                return false;
            }

            if (compilation.AddIdManifest(added.Value(), ids.Value()).Error() !=
                ErrorCode::InvalidArgument) {
                return false; // 패키지 하나에 manifest 하나
            }
        }

        if (!compilation.Check(diagnostics)) {
            return false;
        }

        diagnostics.Sort(sources);
        return true;
    }

    // 발급 대기를 `kind name[<-former]` 줄로 잇는다.
    void Pending(StringBuilderBase& out) const noexcept {
        for (uint32 index = 0; index < compilation.PendingIdCount(); ++index) {
            const PendingId entry = compilation.PendingIdAt(index);
            out.Append(entry.kind).Append(" ").Append(entry.name);
            if (!entry.formerName.IsEmpty()) {
                out.Append(" <- ").Append(entry.formerName);
            }

            out.Append("\n");
        }
    }

    void Print() const noexcept {
        SystemAllocator allocator;
        StringBuilder<4096> out(allocator);
        static_cast<void>(AppendDiagnostics(out, sources, diagnostics));
        platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    // 패키지 manifest 글자다(Build 전에 바꿔 쓴다 — `services` 등).
    StringView packageText = R"({ name: "Game", sparks: 1, profile: "full" })";
};

// 모든 이름 키를 담은 manifest다(필요하면 항목을 바꿔 쓴다).
constexpr StringView FullManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Side", "id": "00000000000000000000000000000001", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Doors/Door.Side.Left", "id": "00000000000000000000000000000002", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Doors/Door.Side.Right", "id": "00000000000000000000000000000003", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Stats", "id": "00000000000000000000000000000004", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Stats.Level", "id": "00000000000000000000000000000005", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open", "id": "00000000000000000000000000000007", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Info", "id": "00000000000000000000000000000008", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Doors/Door.Door.on(Owner.Destroyed)", "id": "00000000000000000000000000000009", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Doors/Door.Door.Request", "id": "0000000000000000000000000000000a", "aliases": [], "retired": false },
{ "kind": "rpc", "name": "Game/Doors/Door.Door.Request", "id": "0000000000000000000000000000000b", "aliases": [], "retired": false }
] })json";

} // namespace

TEST(SparksStableIds_PendingWithoutManifest) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    CHECK(fixture.diagnostics.Count() == 0);
    StringBuilder<2048> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() == StringView("type Game/Doors/Door.Side\n"
                                       "enumCase Game/Doors/Door.Side.Left\n"
                                       "enumCase Game/Doors/Door.Side.Right\n"
                                       "type Game/Doors/Door.Stats\n"
                                       "field Game/Doors/Door.Stats.Level\n"
                                       "type Game/Doors/Door.Door\n"
                                       "field Game/Doors/Door.Door.Open\n"
                                       "field Game/Doors/Door.Door.Info\n"
                                       "function Game/Doors/Door.Door.on(Owner.Destroyed)\n"
                                       "function Game/Doors/Door.Door.Request\n"
                                       "rpc Game/Doors/Door.Door.Request\n"));
}

TEST(SparksStableIds_FullManifestResolvesEverything) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program, FullManifest));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    CHECK(fixture.compilation.PendingIdCount() == 0);
}

// bytecode 형식 26(ScriptRuntime 55장 55.4절): 버튼 테이블이 manifest로 푼 FunctionId를 싣고 파일
// 왕복이 같다. 같은 이름 공간의 이벤트 handler 항목은 버튼이나 필드의 ID에 섞이지 않는다.
TEST(SparksStableIds_BytecodeCarriesButtonIds) {
    constexpr StringView ButtonProgram = R"(class Door : ScriptableComponent {
    var Open: bool = false;

    on Owner.Destroyed() {
    }

    @editorButton fn Reset() {
        Open = false;
    }

    @editorButton fn Late() {
    }
}
)";
    constexpr StringView ButtonIds = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open", "id": "00000000000000000000000000000007", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Doors/Door.Door.on(Owner.Destroyed)", "id": "00000000000000000000000000000009", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Doors/Door.Door.Reset", "id": "0123456789abcdef000000000000000a", "aliases": [], "retired": false }
] })json";
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(ButtonProgram, ButtonIds));
    CHECK(fixture.diagnostics.Count() == 0);
    StringBuilder<256> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() == StringView("function Game/Doors/Door.Door.Late\n"));
    const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
    REQUIRE(module);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytecodeFile(*module, bytes));
    BytecodeModule read(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
    REQUIRE(read.editorButtons.Size() == 2);
    CHECK(read.String(read.functions[read.editorButtons[0].function].name) == "Door.Reset");
    CHECK(read.editorButtons[0].id.high == 0x0123456789abcdefull);
    CHECK(read.editorButtons[0].id.low == 0xa);
    CHECK(read.editorButtons[1].id.IsZero()); // 발급 대기다
    REQUIRE(read.classes.Size() == 1);
    CHECK(read.classes[0].id.low == 6);
    CHECK(read.classFields[read.classes[0].firstField].id.low == 7);
}

// bytecode 형식 8(ScriptRuntime SR-D3): CLAS가 manifest로 푼 TypeId·FieldId와 필드 attribute를
// 싣고 파일 왕복이 같다. manifest가 없으면 ID는 0이다.
TEST(SparksStableIds_BytecodeCarriesClassIds) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program, FullManifest));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        REQUIRE(module->classes.Size() == 1);
        const BytecodeClass& door = module->classes[0];
        CHECK(door.id.high == 0);
        CHECK(door.id.low == 6);
        REQUIRE(door.fieldCount == 2);
        const BytecodeTypeField& open = module->classFields[door.firstField];
        const BytecodeTypeField& info = module->classFields[door.firstField + 1];
        CHECK(open.id.low == 7);
        CHECK(open.attributes == BytecodeFieldSave);
        CHECK(info.id.low == 8);
        CHECK(info.attributes == 0);

        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule read(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
        CHECK(read.classes[0].id.low == 6);
        CHECK(read.classFields[read.classes[0].firstField].id.low == 7);
        CHECK(read.classFields[read.classes[0].firstField].attributes == BytecodeFieldSave);

        // 엔진 참조는 binding schema의 선언 ID와 주인 TypeId를 싣는다(EI2c1 — `on
        // Owner.Destroyed`의 Component.Owner 필드와 Actor.Destroyed 이벤트). Sparks 선언 참조는
        // 0이다.
        bool field = false;
        bool event = false;
        for (const BytecodeRef& ref : read.refs) {
            if (ref.kind == BytecodeRefKind::Field && ref.id.low == 0x201) {
                field = ref.id.high == 0x5a7e000000000000ull && ref.owner.low == 0x2;
            } else if (ref.kind == BytecodeRefKind::Event && ref.id.low == 0x104) {
                event = ref.owner.low == 0x1;
            } else if (ref.kind == BytecodeRefKind::Function) {
                CHECK(ref.id.IsZero());
                CHECK(ref.owner.IsZero());
            }
        }

        CHECK(field);
        CHECK(event);

        // 형식 9(ScriptRuntime 10절): 엔진 기반의 schema TypeId(ScriptableComponent).
        CHECK(read.classes[0].baseId.high == 0x5a7e000000000000ull);
        CHECK(read.classes[0].baseId.low == 0x3);

        // 형식 12(ScriptRuntime 12절 EI2f8e1): 선언한 enum·struct는 참조가 없어도(Side) TYPE 표에
        // 선언 표지·TypeId와 함께 싣고, enum case·struct 멤버는 manifest ID, struct 멤버는 타입
        // 표기를 싣는다.
        const BytecodeType* side = nullptr;
        const BytecodeType* stats = nullptr;
        for (const BytecodeType& type : read.types) {
            if (read.String(type.name) == "Side") {
                side = &type;
            } else if (read.String(type.name) == "Stats") {
                stats = &type;
            }
        }

        REQUIRE(side && stats);
        CHECK(side->flags == BytecodeTypeDeclared && side->id.low == 1);
        REQUIRE(side->fieldCount == 2);
        CHECK(read.typeFields[side->firstField].id.low == 2);
        CHECK(read.typeFields[side->firstField + 1].id.low == 3);
        CHECK(read.typeFields[side->firstField].type == NoBytecodeIndex);
        CHECK(stats->flags == BytecodeTypeDeclared && stats->id.low == 4);
        REQUIRE(stats->fieldCount == 1);
        const BytecodeTypeField& level = read.typeFields[stats->firstField];
        CHECK(level.id.low == 5);
        REQUIRE(level.type != NoBytecodeIndex);
        CHECK(read.String(level.type) == "int");

        // verifier: enum case의 타입 표기·대상과 알 수 없는 TYPE 표지는 거부한다.
        const auto rejects = [&](BytecodeModule& changed) noexcept {
            Array<uint8> again(allocator);
            BytecodeModule reread(allocator);
            BytecodeRejection why;
            return WriteBytecodeFile(changed, again) &&
                   !ReadBytecodeFile(again.View(), reread, why);
        };
        const uint32 caseAt = side->firstField;
        const usize sideAt = static_cast<usize>(side - read.types.Data());
        read.typeFields[caseAt].type = level.type;
        CHECK(rejects(read));
        read.typeFields[caseAt].type = NoBytecodeIndex;
        read.typeFields[caseAt].targetId = BytecodeStableId{0, 9};
        CHECK(rejects(read));
        read.typeFields[caseAt].targetId = BytecodeStableId{};
        read.types[sideAt].flags = 2;
        CHECK(rejects(read));
        read.types[sideAt].flags = BytecodeTypeDeclared;
        const usize levelAt = stats->firstField;
        const uint32 levelType = read.typeFields[levelAt].type;
        read.typeFields[levelAt].attributes = 0x8000;
        CHECK(rejects(read));
        read.typeFields[levelAt].attributes = 0;
        read.typeFields[levelAt].valueTargetId = BytecodeStableId{0, 9};
        CHECK(rejects(read));
        read.typeFields[levelAt].valueTargetId = BytecodeStableId{};
        read.typeFields[levelAt].type = 0x7fffffff;
        CHECK(rejects(read));
        read.typeFields[levelAt].type = levelType;

        // 형식 13(ScriptRuntime 12절 EI2f8e3b): struct는 기본값 함수 `<Struct>.$default`(매개변수
        // 없음, Buf 1 slot 결과)를 싣고, enum에는 없다. verifier는 enum의 기본값 함수와 매개변수가
        // 있는 함수(Door 메서드 — this)를 거부한다.
        REQUIRE(stats->defaultFunction != NoBytecodeIndex);
        const BytecodeFunction& made = read.functions[stats->defaultFunction];
        CHECK(read.String(made.name) == "Stats.$default");
        CHECK(made.returnBank == static_cast<uint8>(BytecodeBank::Buf) && made.returnSlots == 1);
        CHECK(side->defaultFunction == NoBytecodeIndex);
        const usize statsAt = static_cast<usize>(stats - read.types.Data());
        const uint32 defaultAt = stats->defaultFunction;
        read.types[sideAt].defaultFunction = defaultAt;
        CHECK(rejects(read));
        read.types[sideAt].defaultFunction = NoBytecodeIndex;
        uint32 method = NoBytecodeIndex;
        for (uint32 index = 0; index < read.functions.Size(); ++index) {
            if (read.String(read.functions[index].name) == "Door.Plain") {
                method = index;
            }
        }

        REQUIRE(method != NoBytecodeIndex);
        read.types[statsAt].defaultFunction = method;
        CHECK(rejects(read));
        // 함수 번호 범위 밖, 선언 표지 없는 struct(다른 모듈 항목)의 기본값 함수도 거부한다.
        read.types[statsAt].defaultFunction = static_cast<uint32>(read.functions.Size());
        CHECK(rejects(read));
        read.types[statsAt].defaultFunction = defaultAt;
        read.types[statsAt].flags = 0;
        CHECK(rejects(read));
        read.types[statsAt].flags = BytecodeTypeDeclared;
        CHECK(!rejects(read));
        StringBuilder<8192> dump(allocator);
        REQUIRE(AppendBytecodeDump(dump, read));
        CHECK(dump.View().Find(" default Stats.$default", StringComparison::CaseSensitive) !=
              StringView::NotFound);
    }

    // 형식 12 struct 멤버: 대상(엔진 enum 없음 — Sparks enum·Soft·Map 키·값·객체), attribute, 덤프.
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(R"(enum Tone {
    Low,
    High
}

struct Gear {
    var Pick: Tone = Tone.Low;
    var Crate: Soft<Pack>?;
    var Table: Map<Tone, Soft<Pack>> = [];
    var Owner: Actor?;
    let Fixed: int = 1;
}

class Keeper : ScriptableComponent {
    var Kit = Gear();
}
)",
                              R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Tone", "id": "00000000000000000000000000000021", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Doors/Door.Tone.Low", "id": "00000000000000000000000000000022", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Doors/Door.Tone.High", "id": "00000000000000000000000000000023", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Gear", "id": "00000000000000000000000000000024", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gear.Pick", "id": "00000000000000000000000000000025", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gear.Crate", "id": "00000000000000000000000000000026", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gear.Table", "id": "00000000000000000000000000000027", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gear.Owner", "id": "00000000000000000000000000000028", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gear.Fixed", "id": "00000000000000000000000000000029", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Keeper", "id": "0000000000000000000000000000002a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Keeper.Kit", "id": "0000000000000000000000000000002b", "aliases": [], "retired": false }
] })json"));
        if (fixture.diagnostics.Count() != 0) {
            fixture.Print();
        }

        CHECK(fixture.diagnostics.Count() == 0);
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        const BytecodeType* gear = nullptr;
        for (const BytecodeType& type : module->types) {
            if (module->String(type.name) == "Gear") {
                gear = &type;
            }
        }

        REQUIRE(gear);
        REQUIRE(gear->fieldCount == 5);
        const BytecodeTypeField* members = module->typeFields.Data() + gear->firstField;
        CHECK(members[0].targetId.low == 0x21);
        CHECK(members[0].attributes == 0);
        CHECK(members[1].targetId.high == 0x5a7e000000000000ull);
        CHECK(members[1].targetId.low == 0x8);
        CHECK(members[2].targetId.low == 0x21);
        CHECK(members[2].valueTargetId.low == 0x8);
        CHECK(members[3].targetId.low == 0x1);
        CHECK(members[4].attributes == BytecodeFieldLet);
        CHECK(members[4].id.low == 0x29);
        StringBuilder<8192> dump(allocator);
        REQUIRE(AppendBytecodeDump(dump, *module));
        CHECK(dump.View().Find("struct Gear", StringComparison::CaseSensitive) !=
              StringView::NotFound);
        CHECK(dump.View().Find(" declared id 00000000000000000000000000000024",
                               StringComparison::CaseSensitive) != StringView::NotFound);
        CHECK(dump.View().Find(" value-target 5a7e0000000000000000000000000008",
                               StringComparison::CaseSensitive) != StringView::NotFound);
    }

    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        CHECK(module->classes[0].id.IsZero());
        CHECK(module->classFields[module->classes[0].firstField].id.IsZero());
        // 엔진 기반 ID는 manifest가 없어도 schema에서 온다.
        CHECK(module->classes[0].baseId.low == 0x3);
    }

    // 객체 필드의 대상 TypeId(엔진 타입은 schema id), 객체가 아닌 필드는 0. verifier는 객체가 아닌
    // 필드의 대상 ID와 기반 없는 클래스의 기반 ID를 거부한다.
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(R"(class Keeper : ScriptableComponent {
    var Partner: Actor?;
    var Count = 1;
    var Gem: Soft<Pack>?;
    var Spot = vec3(1.0, 2.0, 3.0);
}
)"));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        const BytecodeClass& keeper = module->classes[0];
        REQUIRE(keeper.fieldCount == 4);
        const BytecodeTypeField& partner = module->classFields[keeper.firstField];
        const BytecodeTypeField& count = module->classFields[keeper.firstField + 1];
        const BytecodeTypeField& gem = module->classFields[keeper.firstField + 2];
        CHECK(partner.targetId.high == 0x5a7e000000000000ull);
        CHECK(partner.targetId.low == 0x1);
        CHECK(count.targetId.IsZero());
        // `Soft<T>?` 필드(Scalar 3 slot)도 대상 TypeId를 싣는다(ScriptRuntime 12절 EI2f8a).
        CHECK(gem.slots == 3);
        CHECK(gem.targetId.high == 0x5a7e000000000000ull);
        CHECK(gem.targetId.low == 0x8);

        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule read(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
        CHECK(read.classFields[read.classes[0].firstField].targetId.low == 0x1);
        CHECK(read.classFields[read.classes[0].firstField + 2].targetId.low == 0x8);

        const auto rejects = [&](BytecodeModule& changed) noexcept {
            Array<uint8> again(allocator);
            BytecodeModule reread(allocator);
            BytecodeRejection why;
            return WriteBytecodeFile(changed, again) &&
                   !ReadBytecodeFile(again.View(), reread, why);
        };
        // 수학 필드(Scalar 3 slot, Soft 아님)에는 대상 TypeId가 없다(수 필드 1·2 slot은 enum,
        // Buf 1 slot은 struct 대상일 수 있어 verifier가 받고 host가 판정한다 — ScriptRuntime 12절
        // EI2f8b·f8c).
        read.classFields[read.classes[0].firstField + 3].targetId = BytecodeStableId{0, 9};
        CHECK(rejects(read));
        read.classFields[read.classes[0].firstField + 3].targetId = BytecodeStableId{};
        read.classes[0].baseName = NoBytecodeIndex;
        CHECK(rejects(read));
    }

    // 형식 11(ScriptRuntime 12절 EI2f8d2b1): Map 필드는 키 대상을 targetId, 값 대상을
    // valueTargetId에 싣는다(`Soft<A>`면 A). verifier는 Map이 아닌 필드의 값 대상을 거부한다.
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(R"(class Ledger : ScriptableComponent {
    var ByCount: Map<int, Soft<Pack>> = [];
    var ByPack: Map<Soft<Pack>, int> = [];
    var Count = 1;
}
)"));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        const BytecodeClass& ledger = module->classes[0];
        REQUIRE(ledger.fieldCount == 3);
        const BytecodeTypeField& byCount = module->classFields[ledger.firstField];
        const BytecodeTypeField& byPack = module->classFields[ledger.firstField + 1];
        CHECK(byCount.targetId.IsZero());
        CHECK(byCount.valueTargetId.high == 0x5a7e000000000000ull);
        CHECK(byCount.valueTargetId.low == 0x8);
        CHECK(byPack.targetId.low == 0x8);
        CHECK(byPack.valueTargetId.IsZero());

        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule read(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
        CHECK(read.classFields[read.classes[0].firstField].valueTargetId.low == 0x8);
        CHECK(read.classFields[read.classes[0].firstField + 1].targetId.low == 0x8);
        StringBuilder<4096> dump(allocator);
        REQUIRE(AppendBytecodeDump(dump, read));
        CHECK(dump.View().Find(" value-target 5a7e0000000000000000000000000008",
                               StringComparison::CaseSensitive) != StringView::NotFound);

        const auto rejects = [&](BytecodeModule& changed) noexcept {
            Array<uint8> again(allocator);
            BytecodeModule reread(allocator);
            BytecodeRejection why;
            return WriteBytecodeFile(changed, again) &&
                   !ReadBytecodeFile(again.View(), reread, why);
        };
        read.classFields[read.classes[0].firstField + 2].valueTargetId = BytecodeStableId{0, 9};
        CHECK(rejects(read));
    }

    // Map 값이 Sparks enum이면 TYPE 표에 싣고(f8e·거부 판정이 쓴다), Set 필드의 값 대상은
    // verifier가 거부한다(Map만 값 대상이 있다).
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(R"(enum Mood {
    Calm,
    Wild
}

class Diary : ScriptableComponent {
    var Moods: Map<string, Mood> = [];
    var Seen: Set<int> = [];
}
)"));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        REQUIRE(module->types.Size() == 1);
        CHECK(module->String(module->types[0].name).EndsWith("Mood"));

        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule read(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
        read.classFields[read.classes[0].firstField + 1].valueTargetId = BytecodeStableId{0, 9};
        Array<uint8> again(allocator);
        BytecodeModule reread(allocator);
        REQUIRE(WriteBytecodeFile(read, again));
        CHECK(!ReadBytecodeFile(again.View(), reread, rejection));
    }
}

// 형식 8 보강(EI2a 리뷰): high가 0이 아닌 ID의 high·low 분할(엔진 Guid와 같은 앞 16자리 high),
// `@formerly`로 이은 필드는 옛 항목의 ID, attribute(`@edit`·`@net`·`let`·subobject), 발급 대기가
// 섞이면 그 선언만 0, 같은 ID가 두 번이면 verifier가 거부한다.
TEST(SparksStableIds_BytecodeIdsAttributesAndRejections) {
    SystemAllocator allocator;
    constexpr StringView Source = R"(class Door : ScriptableComponent {
    @edit @net var Speed = 1.0;
    let Hinge = Part();
    @save @formerly("Open") var IsOpen = false;
    var Pending = 0;
}

class Part : ScriptableComponent {
}
)";
    constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "0123456789abcdeffedcba9876543210", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Speed", "id": "00000000000000010000000000000002", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Doors/Door.Door.Hinge", "id": "00000000000000000000000000000003", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open", "id": "00000000000000000000000000000004", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Part", "id": "00000000000000000000000000000005", "aliases": [], "retired": false }
] })json";
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Source, Manifest));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
    REQUIRE(module);
    REQUIRE(module->classes.Size() == 2);
    const BytecodeClass& door = module->classes[0];
    CHECK(door.id.high == 0x0123456789abcdefull);
    CHECK(door.id.low == 0xfedcba9876543210ull);
    REQUIRE(door.fieldCount == 4);
    const BytecodeTypeField* fields = &module->classFields[door.firstField];
    CHECK(fields[0].id.high == 1);
    CHECK(fields[0].id.low == 2);
    CHECK(fields[0].attributes == (BytecodeFieldEdit | BytecodeFieldNet));
    CHECK(fields[1].id.low == 3);
    CHECK(fields[1].attributes == (BytecodeFieldLet | BytecodeFieldSubobject));
    CHECK(fields[2].id.low == 4);
    CHECK(fields[2].attributes == BytecodeFieldSave);
    CHECK(fields[3].id.IsZero());
    CHECK(fields[3].attributes == 0);

    // 같은 ID(클래스와 필드)를 담은 모듈은 verifier가 거부한다.
    BytecodeModule copy(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytecodeFile(*module, bytes));
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(bytes.View(), copy, rejection));
    copy.classFields[copy.classes[0].firstField].id = copy.classes[0].id;
    Array<uint8> duplicated(allocator);
    REQUIRE(WriteBytecodeFile(copy, duplicated));
    BytecodeModule rejected(allocator);
    CHECK(ReadBytecodeFile(duplicated.View(), rejected, rejection).Error() ==
          ErrorCode::CorruptData);

    // 모르는 attribute bit도 거부한다.
    copy.classFields[copy.classes[0].firstField].id = BytecodeStableId{};
    copy.classFields[copy.classes[0].firstField].attributes = 1u << 20;
    Array<uint8> unknown(allocator);
    REQUIRE(WriteBytecodeFile(copy, unknown));
    BytecodeModule rejectedBits(allocator);
    CHECK(ReadBytecodeFile(unknown.View(), rejectedBits, rejection).Error() ==
          ErrorCode::CorruptData);
}

// 형식 17(ScriptRuntime 15장 19.3절 f2-D1): manifest `services`의 class만 CLAS service 표지를
// 싣고 파일 왕복이 같다. 덤프는 ` service`이고 verifier는 모르는 표지 비트를 거부한다.
TEST(SparksStableIds_ServiceClassFlag) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        fixture.packageText =
            R"({ name: "Game", sparks: 1, profile: "full", services: ["Doors.Door.Keeper"] })";
        REQUIRE(fixture.Build("class Keeper : WorldService { }\n"
                              "class Spare : WorldService { }\n"));
        if (fixture.diagnostics.Count() != 0) {
            fixture.Print();
        }

        REQUIRE(fixture.diagnostics.Count() == 0);
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        REQUIRE(module->classes.Size() == 2);
        CHECK(module->classes[0].flags == BytecodeClassService);
        CHECK(module->classes[1].flags == 0);

        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule read(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));
        CHECK(read.classes[0].flags == BytecodeClassService);
        CHECK(read.classes[1].flags == 0);

        StringBuilder<4096> dump(allocator);
        REQUIRE(AppendBytecodeDump(dump, read));
        CHECK(dump.View().Contains(" service\n", StringComparison::CaseSensitive));
        usize services = 0;
        for (usize at = dump.View().Find(" service\n", StringComparison::CaseSensitive);
             at != StringView::NotFound;
             at = dump.View().Find(" service\n", StringComparison::CaseSensitive,
                                   StringSearchDirection::FromStart, at + 1)) {
            ++services;
        }

        CHECK(services == 1);

        read.classes[1].flags = 2;
        CHECK(VerifyBytecode(read).error == BytecodeLoadError::BadTable);
    }
}

// 형식 10(ScriptRuntime 12절 EI2f7): 계산 속성 Field 참조는 필드 id 0, getter·setter FunctionId,
// 주인 TypeId를 싣는다(읽기 전용은 setter 0). verifier는 필드 id나 주인이 함께 있는 계산 속성,
// getter 없는 setter, Field 밖의 getter·setter를 거부한다.
TEST(SparksStableIds_ComputedPropertyRefs) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(R"(class Keeper : ScriptableComponent {
    fn Push() {
        Heft = 2.0;
    }

    fn Count(): int32 {
        return Tally;
    }

    fn Both() {
        Push();
    }
}
)"));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
    REQUIRE(module);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytecodeFile(*module, bytes));
    BytecodeModule read(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));

    usize heft = read.refs.Size();
    usize tally = read.refs.Size();
    usize other = read.refs.Size();
    for (usize index = 0; index < read.refs.Size(); ++index) {
        const BytecodeRef& ref = read.refs[index];
        if (ref.kind == BytecodeRefKind::Field && ref.getter.low == 0x302) {
            heft = index;
        } else if (ref.kind == BytecodeRefKind::Field && ref.getter.low == 0x304) {
            tally = index;
        } else if (ref.kind != BytecodeRefKind::Field) {
            CHECK(ref.getter.IsZero() && ref.setter.IsZero());
            other = index;
        }
    }

    REQUIRE(heft < read.refs.Size());
    REQUIRE(tally < read.refs.Size());
    REQUIRE(other < read.refs.Size());
    CHECK(read.refs[heft].id.IsZero());
    CHECK(read.refs[heft].getter.high == 0x5a7e000000000000ull);
    CHECK(read.refs[heft].setter.high == 0x5a7e000000000000ull);
    CHECK(read.refs[heft].setter.low == 0x303);
    CHECK(read.refs[heft].owner.low == 0x3);
    CHECK(read.refs[tally].id.IsZero());
    CHECK(read.refs[tally].setter.IsZero());
    CHECK(read.refs[tally].owner.low == 0x3);

    const auto rejects = [&](BytecodeModule& changed) noexcept {
        Array<uint8> again(allocator);
        BytecodeModule reread(allocator);
        BytecodeRejection why;
        return WriteBytecodeFile(changed, again) &&
               ReadBytecodeFile(again.View(), reread, why).Error() == ErrorCode::CorruptData;
    };
    const BytecodeRef saved = read.refs[heft];
    read.refs[heft].id = BytecodeStableId{0, 9};
    CHECK(rejects(read));
    read.refs[heft] = saved;
    read.refs[heft].owner = BytecodeStableId{};
    CHECK(rejects(read));
    read.refs[heft] = saved;
    read.refs[heft].getter = BytecodeStableId{};
    CHECK(rejects(read));
    read.refs[heft] = saved;
    read.refs[other].getter = BytecodeStableId{0, 1};
    CHECK(rejects(read));
    read.refs[other].getter = BytecodeStableId{};
    read.refs[other].setter = BytecodeStableId{0, 1};
    CHECK(rejects(read));
    read.refs[other].setter = BytecodeStableId{};
    Array<uint8> restored(allocator);
    BytecodeModule reread(allocator);
    REQUIRE(WriteBytecodeFile(read, restored));
    CHECK(ReadBytecodeFile(restored.View(), reread, rejection));
}

// `Asset(...)` 리터럴 참조는 대상 에셋 타입 TypeId를 싣는다(Soft·하드 자리 모두 — ScriptRuntime
// 25장 29.16절 a3c2-D1). verifier는 리터럴의 owner를 거부하고 id는 받는다.
TEST(SparksStableIds_AssetLiteralRefsCarryTargetType) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(R"(class Keeper : ScriptableComponent {
    var Icon: Soft<Pack> = Asset("/Game/Pack");
    var Held: Pack? = Asset("/Game/Other");
}
)"));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
    REQUIRE(module);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytecodeFile(*module, bytes));
    BytecodeModule read(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(bytes.View(), read, rejection));

    usize literals = 0;
    usize first = read.refs.Size();
    for (usize index = 0; index < read.refs.Size(); ++index) {
        const BytecodeRef& ref = read.refs[index];
        if (ref.kind == BytecodeRefKind::Literal) {
            ++literals;
            first = first == read.refs.Size() ? index : first;
            CHECK(ref.id.high == 0x5a7e000000000000ull);
            CHECK(ref.id.low == 0x8);
            CHECK(ref.owner.IsZero());
        }
    }

    CHECK(literals == 2);
    REQUIRE(first < read.refs.Size());
    read.refs[first].owner = BytecodeStableId{0, 1};
    Array<uint8> again(allocator);
    BytecodeModule reread(allocator);
    REQUIRE(WriteBytecodeFile(read, again));
    CHECK(ReadBytecodeFile(again.View(), reread, rejection).Error() == ErrorCode::CorruptData);
}

TEST(SparksStableIds_LostDataIdsS1005) {
    SystemAllocator allocator;
    {
        // `Open`을 `IsOpen`으로 바꾸고 RPC를 지우면 manifest의 Open이 사라진다(S1005, 위치는 그
        // name 값). 함수·RPC ID가 사라지는 것은 오류가 아니다.
        constexpr StringView Renamed = R"(enum Side { Left, Right }

struct Stats {
    var Level: int = 1;
}

class Door : ScriptableComponent {
    @save var IsOpen = false;
    var Info = Stats();

    on Owner.Destroyed() {
    }
}
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Renamed, FullManifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        const Diagnostic& diagnostic = fixture.diagnostics[0];
        CHECK(diagnostic.Code() == DiagnosticCode::DataIdLost);
        CHECK(diagnostic.Message() ==
              StringView("field 'Game/Doors/Door.Door.Open' is in the ID manifest but is no longer "
                         "declared."));
        const sparks::SourceLocation at =
            fixture.sources.Get(diagnostic.Source()).Locate(diagnostic.Span().begin);
        CHECK(at.line == 8);
        CHECK(at.column == 28);
        StringBuilder<512> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() == StringView("field Game/Doors/Door.Door.IsOpen\n"));
    }
    {
        // `@formerly("Open")`이면 옛 ID를 잇는다(S1005 없음, 발급 대기는 rename).
        constexpr StringView Formerly = R"(enum Side { Left, Right }

struct Stats {
    var Level: int = 1;
}

class Door : ScriptableComponent {
    @formerly("Open") @save var IsOpen = false;
    var Info = Stats();

    on Owner.Destroyed() {
    }

    @rpc(Server) fn Request() {
        IsOpen = true;
    }
}
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Formerly, FullManifest));
        if (fixture.diagnostics.Count() != 0) {
            fixture.Print();
        }

        CHECK(fixture.diagnostics.Count() == 0);
        StringBuilder<512> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() ==
              StringView("field Game/Doors/Door.Door.IsOpen <- Game/Doors/Door.Door.Open\n"));
    }
    {
        // 은퇴한 항목과 사라진 function 항목은 오류가 아니다.
        constexpr StringView Retired = R"({ "schema": 1, "entries": [
{ "kind": "field", "name": "Game/Doors/Door.Door.Gone", "id": "0000000000000000000000000000000c", "aliases": [], "retired": true },
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Doors/Door.Door.Removed", "id": "0000000000000000000000000000000d", "aliases": [], "retired": false }
] })";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program, Retired));
        CHECK(fixture.diagnostics.Count() == 0);
    }
}

TEST(SparksStableIds_UnstableModulesAreNotJudged) {
    // 구문 오류가 난 모듈의 항목은 S1005로 보지 않는다(입력 중 미완성).
    SystemAllocator allocator;
    constexpr StringView Manifest = R"({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Broken.Thing", "id": "00000000000000000000000000000010", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Gone.Thing", "id": "00000000000000000000000000000011", "aliases": [], "retired": false }
] })";
    Fixture fixture(allocator);
    REQUIRE(
        fixture.Build(Program, Manifest, "class Thing : ScriptableComponent {\n    var = ;\n}\n"));
    usize lost = 0;
    usize syntax = 0;
    for (usize index = 0; index < fixture.diagnostics.Count(); ++index) {
        const DiagnosticCode code = fixture.diagnostics[index].Code();
        lost += code == DiagnosticCode::DataIdLost ? 1 : 0;
        syntax += code != DiagnosticCode::DataIdLost ? 1 : 0;
    }

    CHECK(syntax > 0);
    CHECK(lost == 1); // 지운 모듈(Gone)의 항목만
}

namespace {

// 발급 대기 줄 하나가 있는지다.
bool HasPending(const Fixture& fixture, StringView line) noexcept {
    SystemAllocator allocator;
    StringBuilder<2048> pending(allocator);
    fixture.Pending(pending);
    const StringView text = pending.View();
    for (usize at = 0; at + line.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, line.ByteCount()) == line &&
            (at == 0 || text.Data()[at - 1] == '\n') &&
            (at + line.ByteCount() == text.ByteCount() ||
             text.Data()[at + line.ByteCount()] == '\n')) {
            return true;
        }
    }

    return false;
}

// 진단 index의 원문 위치(줄·열)다.
sparks::SourceLocation LocationOf(const Fixture& fixture, usize index) noexcept {
    const Diagnostic& diagnostic = fixture.diagnostics[index];
    return fixture.sources.Get(diagnostic.Source()).Locate(diagnostic.Span().begin);
}

usize CountCode(const Fixture& fixture, DiagnosticCode code) noexcept {
    usize count = 0;
    for (usize index = 0; index < fixture.diagnostics.Count(); ++index) {
        count += fixture.diagnostics[index].Code() == code ? 1 : 0;
    }

    return count;
}

// Program의 Door를 Gate로 바꾸고(`@formerly("Door")`) Open을 IsOpen으로 바꾼 원문이다.
constexpr StringView RenamedType = R"(enum Side { Left, Right }

struct Stats {
    var Level: int = 1;
}

@formerly("Door") class Gate : ScriptableComponent {
    @save @formerly("Open") var IsOpen = false;
    var Info = Stats();

    on Owner.Destroyed() {
    }

    @rpc(Server) fn Request() {
        IsOpen = true;
    }
}
)";

} // namespace

TEST(SparksStableIds_TypeRenameCarriesMembers) {
    // type이 `@formerly`로 이어지면 멤버는 옛 주인 키 아래 같은 이름을 잇고(발급 대기 없음 — 도구의
    // type rename이 옮긴다), 이름도 바꾼 멤버는 type rename 뒤의 키에서 rename한다.
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(RenamedType, FullManifest));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    StringBuilder<2048> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() ==
          StringView("type Game/Doors/Door.Gate <- Game/Doors/Door.Door\n"
                     "field Game/Doors/Door.Gate.IsOpen <- Game/Doors/Door.Gate.Open\n"));
}

TEST(SparksStableIds_FullKeyFormerlyAfterModuleMove) {
    // 모듈을 옮긴 type은 전체 옛 키로 잇는다. 옛 모듈이 컴파일에 없어도(지운 모듈) 이은 항목은
    // S1005가 아니다.
    SystemAllocator allocator;
    constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Old/Place.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Old/Place.Door.Open", "id": "00000000000000000000000000000007", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Old/Place.Door.Gone", "id": "00000000000000000000000000000008", "aliases": [], "retired": false }
] })json";
    constexpr StringView Moved =
        R"(@formerly("Game/Old/Place.Door") class Door : ScriptableComponent {
    @save var Open = false;
}
)";
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Moved, Manifest));
    REQUIRE(fixture.diagnostics.Count() == 1); // Gone만
    CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::DataIdLost);
    StringBuilder<1024> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() == StringView("type Game/Doors/Door.Door <- Game/Old/Place.Door\n"));
}

TEST(SparksStableIds_ReservedNamesS1007) {
    SystemAllocator allocator;
    {
        // 현재 이름 키가 다른 ID의 alias(옛 이름)다. 직접 맞추지 않는다(S1007, 위치는 선언 이름).
        // 그 ID의 현재 이름(Gate)은 선언이 없으므로 S1005다.
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Gate", "id": "00000000000000000000000000000006", "aliases": ["Game/Doors/Door.Door"], "retired": false }
] })json";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program, Manifest));
        CHECK(CountCode(fixture, DiagnosticCode::IdNameReserved) == 1);
        CHECK(CountCode(fixture, DiagnosticCode::DataIdLost) == 1);
        CHECK(fixture.diagnostics.Count() == 2);
        for (usize index = 0; index < fixture.diagnostics.Count(); ++index) {
            if (fixture.diagnostics[index].Code() == DiagnosticCode::IdNameReserved) {
                CHECK(LocationOf(fixture, index).line == 7);
                CHECK(LocationOf(fixture, index).column == 7);
            }
        }

        CHECK(!HasPending(fixture, "type Game/Doors/Door.Door"));
        CHECK(HasPending(fixture, "field Game/Doors/Door.Door.Open"));
    }
    {
        // 은퇴한 이름(이름·alias 모두)을 새 선언에 쓰면 S1007이다.
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": ["Game/Doors/Door.Stats"], "retired": true }
] })json";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program, Manifest));
        CHECK(CountCode(fixture, DiagnosticCode::IdNameReserved) == 2);
        CHECK(fixture.diagnostics.Count() == 2);
    }
}

TEST(SparksStableIds_ClaimedTwiceS1008) {
    SystemAllocator allocator;
    {
        // 옛 이름이 아직 선언돼 있다(Door와 `@formerly("Door") class Portal`).
        StringBuilder<2048> program(allocator);
        program.Append(Program).Append(
            "\n@formerly(\"Door\") class Portal : ScriptableComponent {\n}\n");
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(program.View(), FullManifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::IdClaimedTwice);
        CHECK(LocationOf(fixture, 0).line == 26);
        // 진단을 낸 선언은 발급 대기에 넣지 않는다(오류가 있는 컴파일은 도구가 발급하지 않는다).
        CHECK(!HasPending(fixture, "type Game/Doors/Door.Portal"));
    }
    {
        // 두 `@formerly`가 같은 옛 이름이다(둘째가 S1008 — 선언 순).
        constexpr StringView Twice = R"(@formerly("Door") class A : ScriptableComponent {
}

@formerly("Door") class B : ScriptableComponent {
}
)";
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false }
] })json";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Twice, Manifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::IdClaimedTwice);
        CHECK(LocationOf(fixture, 0).line == 4);
        CHECK(HasPending(fixture, "type Game/Doors/Door.A <- Game/Doors/Door.Door"));
        CHECK(!HasPending(fixture, "type Game/Doors/Door.B"));
    }
}

TEST(SparksStableIds_CarriedMemberRetiredOrClaimed) {
    // type rename이 옮기는 같은 멤버 이름(승계)이 은퇴 항목이면 S1007, `@formerly`가 이미 가져간
    // 항목이면 `@formerly` 쪽에 S1008이다 — 선언 순서와 무관하다(승계가 `@formerly`보다 먼저
    // 맞춘다). 진단 없이 새 발급으로 넘기면 도구의 type rename이 옮긴 항목과 이름이 겹친다.
    SystemAllocator allocator;
    {
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Old", "id": "00000000000000000000000000000007", "aliases": [], "retired": true }
] })json";
        constexpr StringView Source = R"(@formerly("Door") class Gate : ScriptableComponent {
    var Old = 1;
}
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Source, Manifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::IdNameReserved);
        CHECK(LocationOf(fixture, 0).line == 2);
        StringBuilder<1024> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() == StringView("type Game/Doors/Door.Gate <- Game/Doors/Door.Door\n"));
    }

    constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Old", "id": "00000000000000000000000000000007", "aliases": [], "retired": false }
] })json";
    constexpr StringView FormerFirst = R"(@formerly("Door") class Gate : ScriptableComponent {
    @formerly("Old") var Fresh = 1;
    var Old = 2;
}
)";
    constexpr StringView CarriedFirst = R"(@formerly("Door") class Gate : ScriptableComponent {
    var Old = 2;
    @formerly("Old") var Fresh = 1;
}
)";
    const StringView sources[] = {FormerFirst, CarriedFirst};
    const uint32 lines[] = {2, 3};
    for (usize at = 0; at < 2; ++at) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(sources[at], Manifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::IdClaimedTwice);
        CHECK(LocationOf(fixture, 0).line == lines[at]);
        StringBuilder<1024> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() == StringView("type Game/Doors/Door.Gate <- Game/Doors/Door.Door\n"));
    }
}

TEST(SparksStableIds_FormerlyThroughAliasUsesCurrentName) {
    // `@formerly`가 alias에 맞아도 발급 대기의 옛 이름은 항목의 현재 이름이다(도구의 rename은 현재
    // 이름으로 찾는다).
    SystemAllocator allocator;
    constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open2", "id": "00000000000000000000000000000007", "aliases": ["Game/Doors/Door.Door.Open"], "retired": false }
] })json";
    constexpr StringView Source = R"(class Door : ScriptableComponent {
    @save @formerly("Open") var IsOpen = false;
}
)";
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Source, Manifest));
    CHECK(fixture.diagnostics.Count() == 0);
    StringBuilder<1024> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() ==
          StringView("field Game/Doors/Door.Door.IsOpen <- Game/Doors/Door.Door.Open2\n"));
}

TEST(SparksStableIds_InterfaceImplementationsAndSubobjects) {
    // Sparks·엔진 interface를 구현하는 함수(상속한 구현은 그 기반 class 함수)는 FunctionId를
    // 받는다. class의 `let` 필드가 component 생성식이면 subobject, 객체 참조 필드는 field다.
    SystemAllocator allocator;
    constexpr StringView Source = R"(interface Openable {
    fn Toggle();
}

open class Base : ScriptableComponent {
    fn Use() {
    }
}

class Lever : Base, Usable, Openable {
    let Hinge = Part();
    @edit let Target: Lever;
    let Cached: Lever? = null;

    fn Toggle() {
    }

    fn Plain() {
    }
}

class Part : ScriptableComponent {
}
)";
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Source));
    if (fixture.diagnostics.Count() != 0) {
        fixture.Print();
    }

    CHECK(fixture.diagnostics.Count() == 0);
    StringBuilder<2048> pending(allocator);
    fixture.Pending(pending);
    CHECK(pending.View() == StringView("type Game/Doors/Door.Base\n"
                                       "function Game/Doors/Door.Base.Use\n"
                                       "type Game/Doors/Door.Lever\n"
                                       "subobject Game/Doors/Door.Lever.Hinge\n"
                                       "field Game/Doors/Door.Lever.Target\n"
                                       "field Game/Doors/Door.Lever.Cached\n"
                                       "function Game/Doors/Door.Lever.Toggle\n"
                                       "type Game/Doors/Door.Part\n"));
}

TEST(SparksStableIds_FieldSubobjectReshapeS1005) {
    // field가 subobject로 형태만 바뀌면 S1005이며 메시지가 형태 변경을 알린다.
    SystemAllocator allocator;
    constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000006", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Hinge", "id": "00000000000000000000000000000007", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Part", "id": "00000000000000000000000000000008", "aliases": [], "retired": false }
] })json";
    constexpr StringView Source = R"(class Door : ScriptableComponent {
    let Hinge = Part();
}

class Part : ScriptableComponent {
}
)";
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Source, Manifest));
    REQUIRE(fixture.diagnostics.Count() == 1);
    CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::DataIdLost);
    CHECK(fixture.diagnostics[0].Message() ==
          StringView("field 'Game/Doors/Door.Door.Hinge' in the ID manifest is now declared as a "
                     "subobject."));
}

TEST(SparksStableIds_InvalidManifestsS1006) {
    SystemAllocator allocator;
    const StringView bad[] = {
        "{ not json",
        R"({ "schema": 2, "entries": [] })",
        R"({ "schema": 1 })",
        R"({ "schema": 1, "entries": [ { "kind": "type" } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "class", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "0000000000000000000000000000000G", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000000", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Other/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [1], "retired": false } ] })",
        // 다른 패키지의 alias, 같은 이름 둘(이름·alias·은퇴 이름 사이), 같은 ID 둘, 주인 없는 멤버.
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": ["Other/A.B"], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false }, { "kind": "type", "name": "Game/A.C", "id": "00000000000000000000000000000002", "aliases": ["Game/A.B"], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": true }, { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000002", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false }, { "kind": "type", "name": "Game/A.C", "id": "00000000000000000000000000000001", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "field", "name": "Game/A.B.X", "id": "00000000000000000000000000000001", "aliases": [], "retired": false } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": true }, { "kind": "field", "name": "Game/A.B.X", "id": "00000000000000000000000000000002", "aliases": [], "retired": false } ] })",
        // 모르는 키(최상위·항목 — C# Load와 같이 거부), 같은 키 둘.
        R"({ "schema": 1, "entries": [], "note": "x" })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false, "note": 1 } ] })",
        R"({ "schema": 1, "entries": [ { "kind": "type", "kind": "type", "name": "Game/A.B", "id": "00000000000000000000000000000001", "aliases": [], "retired": false } ] })",
    };
    for (const StringView manifest : bad) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program, manifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::InvalidIdManifest);
        CHECK(fixture.compilation.PendingIdCount() == 11); // 형식 오류면 모두 발급 대기로 남긴다
    }
}

TEST(SparksStableIds_AllocationFailureEverywhere) {
    SystemAllocator backing;
    uint64 attempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            allocator.DisableFailure();
            Fixture fixture(allocator);
            if (failAt != 0) {
                allocator.FailOnAttempt(failAt);
            }

            const bool built = fixture.Build(Program, FullManifest);
            const uint64 used = allocator.Attempts();
            allocator.DisableFailure();
            if (failAt == 0) {
                REQUIRE(built);
                attempts = used;
                CHECK(fixture.compilation.PendingIdCount() == 0);
            } else if (!built) {
                ++failures;
            } else {
                CHECK(fixture.compilation.PendingIdCount() == 0);
            }
        }
        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(failures > 0);
}

namespace {

// class 이벤트(ScriptRuntime 13장 d2-D1)를 담은 원문이다. 확장 이벤트는 ID를 받지 않는다.
constexpr StringView EventProgram = R"(class Door : ScriptableComponent {
    var Open = false;
    event Rang(count: int);
    @formerly("Knocked") event Tapped();
}

event Actor.Pushed();
)";

constexpr StringView EventManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000001", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open", "id": "00000000000000000000000000000002", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Rang", "id": "00000000000000000000000000000003", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Knocked", "id": "00000000000000000000000000000004", "aliases": [], "retired": false }
] })json";

bool HasText(StringView text, StringView part) noexcept {
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

} // namespace

// class 이벤트는 엔진 이벤트 필드로 노출되므로 필드와 같은 `field` 키를 받는다(형식 15 —
// BytecodeEvent.id). `@formerly`로 rename을 잇고, 사라지면 S1005, 은퇴 이름이면 S1007, 이미 이은
// 항목이면 S1008이다. 확장 이벤트는 ID가 없고 `@formerly`를 둘 수 없다.
TEST(SparksStableIds_ClassEventsAreFields) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(EventProgram));
        CHECK(fixture.diagnostics.Count() == 0);
        StringBuilder<1024> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() == StringView("type Game/Doors/Door.Door\n"
                                           "field Game/Doors/Door.Door.Open\n"
                                           "field Game/Doors/Door.Door.Rang\n"
                                           "field Game/Doors/Door.Door.Tapped\n"));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        REQUIRE(module->classes.Size() == 1);
        REQUIRE(module->classes[0].eventCount == 2);
        CHECK(module->events[module->classes[0].firstEvent].id.IsZero());
        CHECK(module->events[module->classes[0].firstEvent + 1].id.IsZero());

        // 발급 대기(0) ID 둘은 서로 겹친다고 보지 않는다.
        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule copy(allocator);
        BytecodeRejection rejection;
        CHECK(ReadBytecodeFile(bytes.View(), copy, rejection));
    }
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(EventProgram, EventManifest));
        if (fixture.diagnostics.Count() != 0) {
            fixture.Print();
        }

        CHECK(fixture.diagnostics.Count() == 0);
        StringBuilder<1024> pending(allocator);
        fixture.Pending(pending);
        CHECK(pending.View() ==
              StringView("field Game/Doors/Door.Door.Tapped <- Game/Doors/Door.Door.Knocked\n"));
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        const BytecodeClass& door = module->classes[0];
        REQUIRE(door.eventCount == 2);
        CHECK(module->events[door.firstEvent].id.high == 0);
        CHECK(module->events[door.firstEvent].id.low == 3);
        CHECK(module->events[door.firstEvent + 1].id.low == 4);

        StringBuilder<4096> dump(allocator);
        REQUIRE(AppendBytecodeDump(dump, *module));
        CHECK(HasText(dump.View(), "  event Tapped id 00000000000000000000000000000004\n"));
        CHECK(HasText(dump.View(), " id 00000000000000000000000000000003\n"));
        // 형식 16: 매개변수 이름(엔진 schema 이름 — 13장 d2c1).
        CHECK(HasText(dump.View(), " params \"count\" id 00000000000000000000000000000003\n"));
        CHECK(module->events[door.firstEvent + 1].parameters == NoBytecodeIndex);

        // 파일 왕복이 ID를 그대로 싣는다.
        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        BytecodeModule copy(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(bytes.View(), copy, rejection));
        REQUIRE(copy.events.Size() == module->events.Size());
        CHECK(copy.events[door.firstEvent].id.low == 3);
        CHECK(copy.events[door.firstEvent + 1].id.low == 4);

        // 이벤트 ID가 클래스·필드·다른 이벤트와 겹치면 verifier가 거부한다.
        auto rejects = [&](auto&& change) noexcept {
            BytecodeModule changed(allocator);
            BytecodeRejection ignored;
            if (!ReadBytecodeFile(bytes.View(), changed, ignored)) {
                return false;
            }

            change(changed);
            Array<uint8> written(allocator);
            if (!WriteBytecodeFile(changed, written)) {
                return false;
            }

            BytecodeModule read(allocator);
            return ReadBytecodeFile(written.View(), read, ignored).Error() ==
                   ErrorCode::CorruptData;
        };
        const uint32 first = door.firstEvent;
        CHECK(rejects([&](BytecodeModule& m) noexcept { m.events[first].id = m.classes[0].id; }));
        CHECK(rejects([&](BytecodeModule& m) noexcept {
            m.events[first].id = m.classFields[m.classes[0].firstField].id;
        }));
        CHECK(rejects(
            [&](BytecodeModule& m) noexcept { m.events[first + 1].id = m.events[first].id; }));
        CHECK(!rejects([&](BytecodeModule& m) noexcept { m.events[first].id.low = 9; }));
        // 인자와 매개변수 이름은 함께 있거나 함께 없다.
        CHECK(rejects(
            [&](BytecodeModule& m) noexcept { m.events[first].parameters = NoBytecodeIndex; }));
        CHECK(rejects([&](BytecodeModule& m) noexcept {
            m.events[first + 1].parameters = m.events[first].arguments;
        }));
        // 같은 클래스 안에서 앞선 쪽이 필드여도(필드에 이벤트 ID) 거부한다.
        CHECK(rejects([&](BytecodeModule& m) noexcept {
            m.classFields[m.classes[0].firstField].id = m.events[first + 1].id;
        }));
    }
    {
        // 클래스 둘: 뒤 클래스 이벤트의 ID가 앞 클래스의 클래스·필드·이벤트 ID와 겹치면 거부한다.
        constexpr StringView Two = R"(class Door : ScriptableComponent {
    var Open = false;
    event Rang(count: int);
}

class Gate : ScriptableComponent {
    event Swung();
}
)";
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Doors/Door.Door", "id": "00000000000000000000000000000001", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Open", "id": "00000000000000000000000000000002", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Door.Rang", "id": "00000000000000000000000000000003", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Doors/Door.Gate", "id": "00000000000000000000000000000004", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Doors/Door.Gate.Swung", "id": "00000000000000000000000000000005", "aliases": [], "retired": false }
] })json";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Two, Manifest));
        CHECK(fixture.diagnostics.Count() == 0);
        const BytecodeModule* module = fixture.compilation.ModuleBytecode(0);
        REQUIRE(module);
        REQUIRE(module->classes.Size() == 2);
        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytecodeFile(*module, bytes));
        auto rejects = [&](BytecodeStableId id) noexcept {
            BytecodeModule changed(allocator);
            BytecodeRejection ignored;
            if (!ReadBytecodeFile(bytes.View(), changed, ignored)) {
                return false;
            }

            changed.events[changed.classes[1].firstEvent].id = id;
            Array<uint8> written(allocator);
            if (!WriteBytecodeFile(changed, written)) {
                return false;
            }

            BytecodeModule read(allocator);
            return ReadBytecodeFile(written.View(), read, ignored).Error() ==
                   ErrorCode::CorruptData;
        };
        const BytecodeClass& door = module->classes[0];
        CHECK(rejects(door.id));
        CHECK(rejects(module->classFields[door.firstField].id));
        CHECK(rejects(module->events[door.firstEvent].id));
        CHECK(!rejects(BytecodeStableId{0, 6}));
    }
    {
        // 이벤트를 지우면 manifest 항목이 사라진다(S1005).
        constexpr StringView Removed = R"(class Door : ScriptableComponent {
    var Open = false;
    @formerly("Knocked") event Tapped();
}
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Removed, EventManifest));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::DataIdLost);
        CHECK(fixture.diagnostics[0].Message() ==
              StringView("field 'Game/Doors/Door.Door.Rang' is in the ID manifest but is no longer "
                         "declared."));
    }
    {
        // 은퇴한 이름의 이벤트는 S1007이다.
        constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "field", "name": "Game/Doors/Door.Door.Rang", "id": "00000000000000000000000000000003", "aliases": [], "retired": true }
] })json";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(EventProgram, Manifest));
        CHECK(CountCode(fixture, DiagnosticCode::IdNameReserved) == 1);
        CHECK(fixture.diagnostics.Count() == 1);
        CHECK(LocationOf(fixture, 0).line == 3);
        CHECK(LocationOf(fixture, 0).column == 11);
    }
    {
        // 아직 선언된 필드의 이름을 `@formerly`로 이으면 S1008이다.
        constexpr StringView Claimed = R"(class Door : ScriptableComponent {
    var Open = false;
    @formerly("Open") event Bell(count: int);
    event Rang(count: int);
    @formerly("Knocked") event Tapped();
}
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Claimed, EventManifest));
        CHECK(CountCode(fixture, DiagnosticCode::IdClaimedTwice) == 1);
        CHECK(fixture.diagnostics.Count() == 1);
    }
    {
        // 확장 이벤트에는 `@formerly`를 둘 수 없다.
        constexpr StringView Extension = R"(@formerly("Shoved") event Actor.Pushed();
)";
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Extension));
        REQUIRE(fixture.diagnostics.Count() == 1);
        CHECK(fixture.diagnostics[0].Code() == DiagnosticCode::AttributeNotAllowed);
    }
}

} // namespace sparks_stable_id_tests_file
