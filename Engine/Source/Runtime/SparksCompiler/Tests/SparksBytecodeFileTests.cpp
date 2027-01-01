#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// `.sparkc` 쓰기·읽기와 verifier 시험이다(Docs/Design/SparksBytecode.ko.md 5절, LC4c). 왕복
// 동일성은 corpus `Codegen`의 `.bc` 사례마다 test host가 보고, 여기서는 형식
// 변조(magic·버전·구역·길이·잘림)와 verifier 거부(명령·레지스터·상수·참조·분기·끝 명령·표)의 사유,
// 할당 실패를 본다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_bytecode_file_tests_file {

namespace {

constexpr StringView EngineSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "WorldService", "id": "5a7e000000000000000000000000000a", "kind": "object", "scriptExtensible": true }
] })";

// 명령 종류를 고루 담은 프로그램이다(변조 시험이 opcode마다 첫 명령을 바꾼다).
constexpr StringView Program = R"(enum Side { Left, Right }

struct Box {
    var Spot: vec3 = vec3(1.0, 2.0, 3.0);
}

fn Fill(names: Array<string>, table: Map<string, int>): int {
    var copy = names;
    copy.Add("x");
    var counts = table;
    counts["k"] = 1;
    let box = Box();
    let y = box.Spot.Y;
    _ = y;
    let f = float(counts["k"] ?? 0);
    _ = f;
    _ = copy;
    return counts["k"] ?? 0;
}

class Door : ScriptableComponent {
    var Open = false;
    event Opened();

    on Enable() {
        Open = true;
    }

    async fn Fetch(): Result<int> {
        await NextTick();
        return 1;
    }

    async fn Use(): Result<int> {
        let n = try await Fetch();
        return n;
    }

    async fn Pulse() {
        await NextTick();
    }

    async fn Both() {
        await All(Pulse(), Opened);
    }

    fn Kick() {
        Launch(Pulse());
    }
}

fn Note(x: int) {
    _ = x;
}

fn Twice(x: int): int {
    Note(x);
    return x * 2;
}

fn Pick(side: Side, n: int): string {
    var total = 0;
    for (i in 0..<n) {
        total += Twice(i) * 70000;
    }

    switch (side) {
        case Side.Left: {
            return "left ${total}";
        }
        case Side.Right: {
            return "right";
        }
    }
}
)";

// `@tick` hook 값(형식 14) 시험의 모듈이다.
constexpr StringView TickProgram = R"(class Door : ScriptableComponent {
    on Enable() {
    }
}

class Spinner : ScriptableComponent {
    @tick(Phase: PreRender, Interval: 0.25, Priority: -3)
    on Tick() {
    }

    @tick(Interval: 0.25)
    on FixedTick() {
    }

    on LateTick() {
    }
}
)";

// 물리 hook 재진입 정책(형식 18) 시험의 모듈이다.
constexpr StringView PhysicsProgram = R"(class Gate : ScriptableComponent {
    on Enable() {
    }

    @skipWhileBusy
    on TriggerEnter(_: Actor) {
        await NextTick();
    }

    @restart
    on TriggerExit(_: Actor) {
        await NextTick();
    }

    on CollisionEnter(_: Actor) {
    }
}
)";

// `@cvar` 필드(형식 19 — ScriptRuntime 21장 25.9절 d4-D2) 시험의 모듈이다. Plain은 cvars 표에
// 없는 필드다.
constexpr StringView CVarProgram = R"(class Keeper : WorldService {
    @cvar("game.keeper.rate", Help: "Keeper speed", Min: 0, Max: 10) var Rate = 1.5;
    var Plain = 0;
    @cvar("game.keeper.title", Help: "Keeper title") var Title = "plain";
    @cvar("game.keeper.on", Help: "Keeper switch") var On = true;
}
)";

// `@edit` 범위(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1) 시험의 모듈이다. Plain은 범위 없는
// `@edit` 필드, Label은 숫자 아닌 `@edit` 필드, Tint.Plain은 `@edit` 없는 struct 멤버다.
constexpr StringView EditRangeProgram = R"(struct Tint {
    @edit(Min: 0, Max: 255) var Level: uint8 = 0;
    var Plain: int = 0;
}

class Ranged : WorldService {
    @edit(Min: -5, Max: 5) var Small: int8 = 0;
    @edit var Plain: int = 0;
    @edit(Max: 1.5) var Speed: float32 = 1.0;
    @edit(Min: 2) var Count: uint64 = 2;
    @edit var Label: string = "";
    var Paint: Tint;
}
)";

// 복제 필드 표(형식 27 — ScriptRuntime 56장 7b-D5) 시험의 모듈이다. Local과 Gear.Weight는 `@net`이
// 없다.
constexpr StringView NetFieldProgram = R"(struct Gear {
    @net(MaxCount: 16) var Label: string = "";
    var Weight: int = 0;
    @net(Min: 0, Max: 1, Precision: 0.5) var Fill: float32 = 0.0;
}

class Netted : WorldService {
    @net var Plain: int = 0;
    var Local: int = 0;
    @net(OwnerOnly, Predicted) var Charge: float = 0.0;
    @net(SkipOwner, Group: "Team") var Marked: bool = false;
    @net(Min: -5, Max: 10) var Small: int8 = 0;
    @net(Min: 1, Max: 9) var Count: uint64? = null;
    @net(MaxCount: 4, MaxElementBytes: 24) var Names: Map<int, string> = [];
    @net(InitialOnly, Precision: 0.1) var Spot: vec3 = vec3(0.0, 0.0, 0.0);
    @net(MaxCount: 32) var Note: string? = null;
    @net var Held: Gear = Gear();
}
)";

// `@editorButton` 함수 표(형식 26 — ScriptRuntime 55장 55.4절) 시험의 모듈이다. 파생 class가 먼저
// 선언돼도 기반 class가 앞 번호다. Panel은 초기화 본문, hook, handler와 버튼 아닌 메서드를 함께
// 갖는다.
constexpr StringView EditorButtonProgram = R"(class Child : Panel {
    @editorButton fn Extra() {}
}

open class Panel : WorldService {
    var Count: int = 1;
    on Awake() {}
    on Count.Changed() {}
    @editorButton fn Reset() { Count = 0; }
    fn Take(value: int) { Count = value; }
    fn Total(): int { return Count; }
    @editorButton fn Check(): Result<void> { return; }
    fn Plain() {}
}
)";

// RPC 테이블(형식 29 — ScriptRuntime 58장 rp-D11) 시험의 모듈이다. 부르는 곳이 없는 RPC도 싣는다.
// 기반이 앞 번호인 것과 재정의, null이면 안 되는 객체 자리를 함께 본다.
constexpr StringView RpcProgram = R"(struct Gear {
    var Weight: int = 0;
}

open class Base : WorldService {
    @rpc(Server, Reliable, Validate: Positive, RateLimit: 2.5, Burst: 7)
    open fn Take(value: int, first: Base?, second: Base) {
        _ = value;
        _ = first;
        _ = second;
    }

    fn Positive(value: int, first: Base?, second: Base): bool {
        _ = first;
        _ = second;
        return value > 0;
    }

    fn Plain() {}
    async fn Slow() { await NextTick(); }
}

class Child : Base {
    var Count: int = 1;
    on Awake() {
        AllClients.Tell(Gear(Weight: 1), [2]);
    }

    override fn Take(value: int, first: Base?, second: Base) {
        _ = value;
        _ = first;
        _ = second;
    }

    @rpc(AllClients, SkipOwner) fn Tell(gear: Gear, names: Array<int>) {
        _ = gear;
        _ = names;
    }

    @rpc(OwnerClient) fn Ask() {}
    fn Total(): int { return Count; }
}
)";

// 엔진 재정의·interface 구현 표(형식 21 — ScriptRuntime 41장 33.8.2) 시험의 schema다. Pawn은
// 재정의 가능 Ping·순수 Signal·IR-D14 Score(IScore 함수 ID)와 보통 함수 Jump를 갖고, IWave는
// IGreet의 파생 interface다.
constexpr StringView NativeSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "IScore", "id": "5a7e000000000000000000000000000c", "kind": "interface", "functions": [ { "name": "Score", "id": "5a7e0000000000000000000000000c01", "returns": "int" } ] },
{ "name": "IGreet", "id": "5a7e000000000000000000000000000d", "kind": "interface", "functions": [ { "name": "Greet", "id": "5a7e0000000000000000000000000d01" } ] },
{ "name": "IWave", "id": "5a7e000000000000000000000000000e", "kind": "interface", "base": "IGreet", "functions": [ { "name": "Wave", "id": "5a7e0000000000000000000000000e01" } ] },
{ "name": "Walker", "id": "5a7e000000000000000000000000000f", "kind": "object", "base": "Actor", "scriptExtensible": true, "functions": [ { "name": "Greet", "id": "5a7e0000000000000000000000000f01" } ] },
{ "name": "IMark", "id": "5a7e0000000000000000000000000010", "kind": "interface" },
{ "name": "Pawn", "id": "5a7e000000000000000000000000000b", "kind": "object", "base": "Actor", "scriptExtensible": true, "interfaces": [ "IScore" ], "functions": [
  { "name": "Ping", "id": "5a7e0000000000000000000000000b01", "overridable": true, "parameters": [ { "name": "value", "type": "int" } ] },
  { "name": "Signal", "id": "5a7e0000000000000000000000000b02", "overridable": true, "abstract": true },
  { "name": "Score", "id": "5a7e0000000000000000000000000c01", "overridable": true, "interface": "IScore", "returns": "int" },
  { "name": "Jump", "id": "5a7e0000000000000000000000000b03" } ] }
] })";

// Hero: 엔진 재정의 셋(IR-D14 포함)과 직접 쓴 IWave(조상 IGreet 포함)의 구현. Base가 IGreet를 쓰고
// Kid는 IWave만 새로 구현(Greet는 Base 항목 — 필드 초기화 본문 `Kid.$init`도 가진다), Late는
// 물려받은 IGreet의 Greet를 재정의, Inh는 IGreet를 처음 쓰고 구현을 Plainer에서
// 물려받는다(NoIndex). Leaf는 Sparks 재정의(Mid.Ping)를 다시 재정의한다. Marked는 함수 없는 표지
// interface만 쓴다(항목 없이 클래스 interface 표만 — 형식 23).
constexpr StringView NativeProgram = R"(class Hero : Pawn, IWave {
    override fn Ping(value: int) { _ = value; Jump(); Helper(); }
    fn Helper() {}
    override fn Signal() {}
    override fn Score(): int { return 1; }
    fn Wave() {}
    fn Greet() {}
}

open class Base : Actor, IGreet {
    open fn Greet() {}
}

class Kid : Base, IWave {
    var Hp: int = 3;
    fn Wave() {}
}

class Late : Base {
    override fn Greet() {}
}

open class Plainer : Actor {
    fn Greet() {}
}

class Inh : Plainer, IGreet {}

open class Mid : Pawn {
    override fn Ping(value: int) { _ = value; }
    override fn Signal() {}
}

class Leaf : Mid {
    override fn Ping(value: int) { _ = value; }
}

class Marked : Actor, IMark {}
)";

// program(기본 Program)을 schema(기본 EngineSchema)로 컴파일한 모듈의 `.sparkc` byte를 out에 둔다.
bool CompileFile(Allocator& allocator, Array<uint8>& out, StringView program = Program,
                 StringView engineSchema = EngineSchema) noexcept {
    SourceSet sources(allocator);
    DiagnosticList diagnostics(allocator);
    Compilation compilation(allocator, sources);
    auto manifest = sources.TryAdd("Game/SparksPackage.json5",
                                   R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
    auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", engineSchema, diagnostics);
    if (!manifest || !schema || !compilation.AddBindingSchema(schema.Value())) {
        return false;
    }

    auto package = compilation.AddPackage(manifest.Value());
    auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
    if (!package || !source) {
        return false;
    }

    auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
    if (!module || !compilation.Check(diagnostics) || diagnostics.Count() != 0) {
        return false;
    }

    const BytecodeModule* bytecode = compilation.ModuleBytecode(module.Value());
    return bytecode != nullptr && WriteBytecodeFile(*bytecode, out);
}

// 덤프에서 클래스 이름과 그 native 줄·클래스 interface 줄을 모은다. native 줄은 "  kind owner
// function body"(뒤에 서술자, interface 구현은 `member <이름>` — 형식 23)이고 ID는 끝
// 4자리다(항목의 소속 클래스·순서·개수를 한 번에 본다). 클래스 interface 줄은 "  implements <ID 끝
// 4자리>"로 옮긴다.
bool AppendNativeSummary(StringView dump, StringBuilderBase& out) noexcept {
    constexpr StringView Native = "  native ";
    constexpr usize Words = 7; // kind owner <id> function <id> -> body(뒤에 재정의 서술자 `"…"`)
    constexpr usize IdTail = 4;
    const auto next = [](StringView& rest, StringView separator) noexcept {
        const usize found = rest.Find(separator, StringComparison::CaseSensitive);
        const usize end = found == StringView::NotFound ? rest.ByteCount() : found;
        const StringView piece = rest.SliceBytes(0, end);
        rest = end == rest.ByteCount()
                   ? StringView()
                   : rest.SliceBytes(end + separator.ByteCount(),
                                     rest.ByteCount() - end - separator.ByteCount());
        return piece;
    };
    StringView rest = dump;
    while (!rest.IsEmpty()) {
        const StringView line = next(rest, "\n");
        if (line.StartsWith("class", StringComparison::CaseSensitive)) {
            const usize equals = line.Find(" = ", StringComparison::CaseSensitive);
            const usize colon = line.Find(" : ", StringComparison::CaseSensitive);
            if (equals == StringView::NotFound || colon == StringView::NotFound ||
                colon < equals + 3) {
                return false;
            }

            out.Append(line.SliceBytes(equals + 3, colon - equals - 3)).Append("\n");
            continue;
        }

        constexpr StringView Implements = "  interface ";
        if (line.StartsWith(Implements, StringComparison::CaseSensitive)) {
            if (line.ByteCount() < Implements.ByteCount() + IdTail) {
                return false;
            }

            out.Append("  implements ")
                .Append(line.SliceBytes(line.ByteCount() - IdTail, IdTail))
                .Append("\n");
            continue;
        }

        if (!line.StartsWith(Native, StringComparison::CaseSensitive)) {
            continue;
        }

        StringView tail =
            line.SliceBytes(Native.ByteCount(), line.ByteCount() - Native.ByteCount());
        StringView words[Words];
        usize count = 0;
        while (!tail.IsEmpty() && count < Words) {
            words[count++] = next(tail, " ");
        }

        // 끝에 따옴표 친 엔진 서술자 하나가 더 있다(형식 22·23 — 공백 없는 글자). interface 구현은
        // 그 뒤 `member <이름>`이 온다(형식 23).
        const StringView descriptor = next(tail, " ");
        const bool described = descriptor.ByteCount() >= 2 &&
                               descriptor.StartsWith("\"", StringComparison::CaseSensitive) &&
                               descriptor.EndsWith("\"", StringComparison::CaseSensitive);
        StringView member;
        if (!tail.IsEmpty()) {
            if (next(tail, " ") != "member" || tail.IsEmpty()) {
                return false;
            }

            member = tail;
        }

        if (count != Words || !(descriptor.IsEmpty() || described) ||
            words[2].ByteCount() < IdTail || words[4].ByteCount() < IdTail) {
            return false;
        }

        out.Append("  ")
            .Append(words[0])
            .Append(" ")
            .Append(words[2].SliceBytes(words[2].ByteCount() - IdTail, IdTail))
            .Append(" ")
            .Append(words[4].SliceBytes(words[4].ByteCount() - IdTail, IdTail))
            .Append(" ")
            .Append(words[6]);
        if (!member.IsEmpty()) {
            out.Append(" member ").Append(member);
        }

        out.Append("\n");
    }

    return !out.HasFailed();
}

// bytes를 읽어 거부 사유를 돌려준다(통과면 None).
BytecodeLoadError ReadError(Allocator& allocator, Span<const uint8> bytes) noexcept {
    BytecodeModule module(allocator);
    BytecodeRejection rejection;
    auto read = ReadBytecodeFile(bytes, module, rejection);
    return read ? BytecodeLoadError::None : rejection.error;
}

// 파일의 구역 tag 위치다(머리 뒤 첫 구역부터 차례로).
usize SectionAt(Span<const uint8> bytes, usize index) noexcept {
    constexpr usize HeaderBytes = 4 + 4 + 4 + 4 + 32 + 32 + 1;
    usize at = HeaderBytes;
    for (usize section = 0; section < index; ++section) {
        const uint32 length = uint32(bytes[at + 4]) | (uint32(bytes[at + 5]) << 8) |
                              (uint32(bytes[at + 6]) << 16) | (uint32(bytes[at + 7]) << 24);
        at += 8 + length;
    }

    return at;
}

} // namespace

TEST(SparksBytecodeFile_RoundTripIsByteIdentical) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    CHECK(rejection.error == BytecodeLoadError::None);
    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    StringBuilder<4096> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().StartsWith("module \"Main\"\ncompiler \"sparks 0.8.0\"\nprofile full\n"));
    CHECK(dump.View().Contains("SWITCH"));
    CHECK(dump.View().Contains("LOADK"));
}

TEST(SparksBytecodeFile_FormatTampering) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file));
    CHECK(ReadError(allocator, file.View()) == BytecodeLoadError::None);
    auto tampered = [&](auto&& change) noexcept {
        Array<uint8> copy(allocator);
        static_cast<void>(copy.TryAppend(file.View()));
        change(copy);
        return ReadError(allocator, copy.View());
    };
    CHECK(ReadError(allocator, Span<const uint8>()) == BytecodeLoadError::Truncated);
    CHECK(tampered([](Array<uint8>& bytes) noexcept { bytes[0] = 'X'; }) ==
          BytecodeLoadError::BadMagic);
    CHECK(tampered([](Array<uint8>& bytes) noexcept { bytes[4] += 1; }) ==
          BytecodeLoadError::UnsupportedVersion);
    // 앞 형식의 파일도 내용을 보기 전에 버전으로 거부한다.
    CHECK(tampered([](Array<uint8>& bytes) noexcept {
              CHECK(bytes[4] == BytecodeFormatVersion);
              bytes[4] = static_cast<uint8>(BytecodeFormatVersion - 1);
          }) == BytecodeLoadError::UnsupportedVersion);
    CHECK(tampered([](Array<uint8>& bytes) noexcept {
              static_cast<void>(bytes.TryResize(bytes.Size() - 1));
          }) == BytecodeLoadError::Truncated);
    CHECK(tampered([](Array<uint8>& bytes) noexcept { static_cast<void>(bytes.TryPushBack(0)); }) ==
          BytecodeLoadError::BadSection);
    for (usize section = 0; section < 4; ++section) {
        // 구역 tag와 길이(내용보다 길게 — 다음 구역 tag를 읽게 된다).
        CHECK(tampered([&](Array<uint8>& bytes) noexcept {
                  bytes[SectionAt(file.View(), section)] = '?';
              }) == BytecodeLoadError::BadSection);
        const BytecodeLoadError longer = tampered(
            [&](Array<uint8>& bytes) noexcept { bytes[SectionAt(file.View(), section) + 4] += 1; });
        CHECK(longer == BytecodeLoadError::BadSection || longer == BytecodeLoadError::Truncated);
    }

    // 개수를 크게 바꾸면 할당 전에 잘린 구역으로 거부한다(KCON의 상수 수).
    CHECK(tampered([&](Array<uint8>& bytes) noexcept {
              bytes[SectionAt(file.View(), 0) + 8 + 3] = 0x7F;
          }) == BytecodeLoadError::BadSection);
}

TEST(SparksBytecodeFile_VerifierRejections) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file));
    // 읽은 모듈을 바꾸고 verifier의 사유를 본다(바꿀 명령의 주소는 원본에서 먼저 찾는다).
    BytecodeModule original(allocator);
    BytecodeRejection originalRejection;
    REQUIRE(ReadBytecodeFile(file.View(), original, originalRejection));
    auto find = [&](Opcode op) noexcept {
        for (usize index = 0; index < original.words.Size(); ++index) {
            if (DecodeOpcode(original.words[index]) == op) {
                return index;
            }
        }

        return original.words.Size();
    };
    auto functionOf = [&](usize word) noexcept {
        for (uint32 index = 0; index < original.functions.Size(); ++index) {
            const BytecodeFunction& function = original.functions[index];
            if (word >= function.firstWord && word < function.firstWord + function.wordCount) {
                return index;
            }
        }

        return uint32(0);
    };
    const Opcode needed[] = {Opcode::LoadK,  Opcode::LoadStr, Opcode::Jmp,   Opcode::ToStr,
                             Opcode::Switch, Opcode::GetE,    Opcode::SetE,  Opcode::GetSFS,
                             Opcode::TryS,   Opcode::Await,   Opcode::Conv,  Opcode::Call,
                             Opcode::Ret,    Opcode::WaitEv,  Opcode::CallW, Opcode::CallD};
    for (const Opcode op : needed) {
        REQUIRE(find(op) < original.words.Size());
    }

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection rejection;
        if (!ReadBytecodeFile(file.View(), module, rejection)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    auto patch = [&](Opcode op, auto&& make) noexcept {
        const usize at = find(op);
        return verify([&](BytecodeModule& m) noexcept { m.words[at] = make(m.words[at]); });
    };
    auto patchExtra = [&](Opcode op, uint32 ax) noexcept {
        const usize at = find(op);
        return verify(
            [&](BytecodeModule& m) noexcept { m.words[at + 1] = EncodeAx(Opcode::Extra, ax); });
    };
    auto abc = [](uint32 word, uint32 a, uint32 b, uint32 c) noexcept {
        return EncodeABC(DecodeOpcode(word), a, b, c);
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([](BytecodeModule& m) noexcept { m.words[0] = 0xFF; }) ==
          BytecodeLoadError::BadOpcode);
    CHECK(verify([](BytecodeModule& m) noexcept { m.words[0] = EncodeAx(Opcode::Extra, 0); }) ==
          BytecodeLoadError::BadOpcode);
    CHECK(patch(Opcode::LoadK, [](uint32 w) noexcept {
              return EncodeABx(Opcode::LoadK, 255, DecodeBx(w));
          }) == BytecodeLoadError::BadRegister);
    CHECK(patch(Opcode::LoadK, [](uint32 w) noexcept {
              return EncodeABx(Opcode::LoadK, DecodeA(w), MaxBx);
          }) == BytecodeLoadError::BadConstant);
    CHECK(patch(Opcode::LoadStr, [](uint32 w) noexcept {
              return EncodeABx(Opcode::LoadStr, DecodeA(w), MaxBx);
          }) == BytecodeLoadError::BadConstant);
    CHECK(patch(Opcode::Jmp, [](uint32) noexcept {
              return EncodeAsBx(Opcode::Jmp, 0, MaxImmediate);
          }) == BytecodeLoadError::BadBranch);
    CHECK(patch(Opcode::Jmp, [](uint32 w) noexcept {
              return EncodeAsBx(Opcode::Jmp, 1, DecodeSBx(w));
          }) == BytecodeLoadError::BadOperand);
    CHECK(patchExtra(Opcode::ToStr, 200u << 16) == BytecodeLoadError::BadOperand);
    // TOSTR의 원본 slot 수(C)가 표시 종류와 다르다.
    CHECK(patch(Opcode::ToStr, [&](uint32 w) noexcept {
              return abc(w, DecodeA(w), DecodeB(w), 2);
          }) == BytecodeLoadError::BadOperand);
    CHECK(patch(Opcode::Switch, [](uint32 w) noexcept {
              return EncodeABx(Opcode::Switch, DecodeA(w), 7);
          }) == BytecodeLoadError::BadBranch);
    // 컨테이너: 표지가 정한 bank의 값 레지스터가 frame 밖, 쓰지 않는 표지 bit.
    CHECK(patch(Opcode::GetE, [&](uint32 w) noexcept {
              return abc(w, 255, DecodeB(w), DecodeC(w));
          }) == BytecodeLoadError::BadRegister);
    CHECK(patchExtra(Opcode::SetE, (1u << 7) | 1u) == BytecodeLoadError::BadOperand);
    // 여러 slot 필드(vec3 — C 3): slot 수 0, frame 밖.
    CHECK(patch(Opcode::GetSFS, [&](uint32 w) noexcept {
              return abc(w, DecodeA(w), DecodeB(w), 0);
          }) == BytecodeLoadError::BadOperand);
    CHECK(patch(Opcode::GetSFS, [&](uint32 w) noexcept { return abc(w, 254, DecodeB(w), 3); }) ==
          BytecodeLoadError::BadRegister);
    // TRY.S: 원본 slot 0, 결과가 frame 밖.
    CHECK(patch(Opcode::TryS, [&](uint32 w) noexcept {
              return abc(w, DecodeA(w), DecodeB(w), 0);
          }) == BytecodeLoadError::BadOperand);
    CHECK(patch(Opcode::TryS, [&](uint32 w) noexcept {
              return abc(w, 255, DecodeB(w), DecodeC(w));
          }) == BytecodeLoadError::BadRegister);
    // CONV: 숫자 타입이 아닌 종류.
    CHECK(patch(Opcode::Conv, [&](uint32 w) noexcept {
              return abc(w, DecodeA(w), DecodeB(w),
                         (static_cast<uint32>(ScalarKind::Flag) << 4) |
                             static_cast<uint32>(ScalarKind::F64));
          }) == BytecodeLoadError::BadOperand);
    // RET의 모양이 함수 표의 반환 모양과 다르다.
    CHECK(patch(Opcode::Ret, [&](uint32 w) noexcept {
              return abc(w, DecodeA(w), DecodeB(w) + 1, DecodeC(w));
          }) == BytecodeLoadError::BadOperand);
    // WAITEV(SparksRuntime 2.5절): 이벤트가 아닌 참조, frame 밖 레지스터. CALLW: 함수가 아닌 참조.
    uint32 notEvent = 0;
    while (notEvent < original.refs.Size() &&
           original.refs[notEvent].kind == BytecodeRefKind::Event) {
        ++notEvent;
    }

    REQUIRE(notEvent < original.refs.Size());
    CHECK(patchExtra(Opcode::WaitEv, notEvent) == BytecodeLoadError::BadReference);
    CHECK(patch(Opcode::WaitEv, [&](uint32 w) noexcept { return abc(w, 255, DecodeB(w), 0); }) ==
          BytecodeLoadError::BadRegister);
    uint32 notFunction = 0;
    while (notFunction < original.refs.Size() &&
           (original.refs[notFunction].kind == BytecodeRefKind::Function ||
            original.refs[notFunction].kind == BytecodeRefKind::ImportedFunction)) {
        ++notFunction;
    }

    REQUIRE(notFunction < original.refs.Size());
    CHECK(patch(Opcode::CallW, [&](uint32) noexcept {
              return EncodeABx(Opcode::CallW, 0, notFunction);
          }) == BytecodeLoadError::BadReference);
    // CALLW는 Ref 창 0번(하위 대기 handle 자리)이 있어야 한다(LC6c2 리뷰 B4).
    const uint32 spawning = functionOf(find(Opcode::CallW));
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.functions[spawning].frame[1] = m.functions[spawning].registers[1];
          }) == BytecodeLoadError::BadRegister);
    // CALLD(형식 24 — ScriptRuntime 50장 dl-D5): 함수가 아닌 참조, this 창(Ref 0번) 없음, 결과가
    // 있는 대상, this 없는 대상.
    CHECK(patch(Opcode::CallD, [&](uint32) noexcept {
              return EncodeABx(Opcode::CallD, 0, notFunction);
          }) == BytecodeLoadError::BadReference);
    const uint32 launching = functionOf(find(Opcode::CallD));
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.functions[launching].frame[1] = m.functions[launching].registers[1];
          }) == BytecodeLoadError::BadRegister);
    auto functionRef = [&](bool withResult, bool withThis) noexcept {
        for (uint32 index = 0; index < original.refs.Size(); ++index) {
            const BytecodeRef& ref = original.refs[index];
            if (ref.kind != BytecodeRefKind::Function) {
                continue;
            }

            const BytecodeFunction& callee = original.functions[ref.detail];
            const bool hasThis = callee.parameters[static_cast<uint32>(BytecodeBank::Ref)] != 0;
            if ((callee.returnSlots != 0) == withResult && hasThis == withThis) {
                return index;
            }
        }

        return static_cast<uint32>(original.refs.Size());
    };
    const uint32 withResult = functionRef(true, false);
    const uint32 withoutThis = functionRef(false, false);
    REQUIRE(withResult < original.refs.Size());
    REQUIRE(withoutThis < original.refs.Size());
    CHECK(patch(Opcode::CallD, [&](uint32) noexcept {
              return EncodeABx(Opcode::CallD, 0, withResult);
          }) == BytecodeLoadError::BadReference);
    CHECK(patch(Opcode::CallD, [&](uint32) noexcept {
              return EncodeABx(Opcode::CallD, 0, withoutThis);
          }) == BytecodeLoadError::BadReference);
    // 형식 v4(SparksRuntime 2.6절): held 구간이 할당 수 밖, CLASS 필드의 모르는 표지·Scalar held.
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.functions[0].heldFirst = m.functions[0].registers[1];
              m.functions[0].heldCount = 1;
          }) == BytecodeLoadError::BadFunction);
    REQUIRE(!original.classFields.IsEmpty());
    CHECK(verify([](BytecodeModule& m) noexcept { m.classFields[0].flags = 2; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              for (BytecodeTypeField& field : m.classFields) {
                  if (field.bank == 0) {
                      field.flags = BytecodeFieldHeld;
                      return;
                  }
              }
          }) == BytecodeLoadError::BadTable);
    // 형식 v5(SparksReload K4): CLASS 필드의 타입 서술자·옛 이름이 문자열 표 밖.
    CHECK(verify([](BytecodeModule& m) noexcept { m.classFields[0].type = NoBytecodeIndex; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classFields[0].formerName = static_cast<uint32>(m.stringOffsets.Size());
          }) == BytecodeLoadError::BadTable);
    // 형식 v6(SparksReload 5절): 형태 표기가 문자열 표 밖(NoIndex 포함 — 언제나 있다).
    CHECK(verify([](BytecodeModule& m) noexcept { m.classFields[0].shape = NoBytecodeIndex; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classFields[0].shape = static_cast<uint32>(m.stringOffsets.Size());
          }) == BytecodeLoadError::BadTable);
    // await 표에서 빠진 AWAIT, 같은 주소의 await 항목 둘.
    const uint32 awaiting = functionOf(find(Opcode::Await));
    CHECK(verify([&](BytecodeModule& m) noexcept { m.functions[awaiting].awaitCount = 0; }) ==
          BytecodeLoadError::BadBranch);
    // 같은 모듈 함수 호출: 부르는 함수의 매개변수가 호출 창보다 크다.
    const uint32 caller = functionOf(find(Opcode::Call));
    CHECK(verify([&](BytecodeModule& m) noexcept {
              for (uint32 index = 0; index < m.functions.Size(); ++index) {
                  if (index != caller) {
                      m.functions[index].parameters[0] = 200;
                      m.functions[index].registers[0] = 200;
                      m.functions[index].frame[0] = 200;
                  }
              }
          }) == BytecodeLoadError::BadRegister);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.words[m.functions[0].firstWord + m.functions[0].wordCount - 1] =
                  EncodeABC(Opcode::MovS, 0, 0, 0);
          }) == BytecodeLoadError::BadEnd);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].wordCount += 100000; }) ==
          BytecodeLoadError::BadFunction);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].frame[0] = 300; }) ==
          BytecodeLoadError::BadFunction);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].returnSlots = 30; }) ==
          BytecodeLoadError::BadFunction);
    CHECK(verify([](BytecodeModule& m) noexcept { m.functions[0].name = 9999; }) ==
          BytecodeLoadError::BadFunction);
    CHECK(verify([](BytecodeModule& m) noexcept { m.refs[0].name = 9999; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              for (BytecodeRef& ref : m.refs) {
                  if (ref.kind == BytecodeRefKind::Function) {
                      ref.detail = NoBytecodeIndex;
                  }
              }
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              const usize at = find(Opcode::Call);
              m.words[at] = EncodeABx(Opcode::CallN, 0, DecodeBx(m.words[at]));
          }) == BytecodeLoadError::BadReference);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cases[0].target = 9999; }) ==
          BytecodeLoadError::BadBranch);
    CHECK(verify([](BytecodeModule& m) noexcept {
              static_cast<void>(m.locations.TryResize(m.locations.Size() - 1));
          }) == BytecodeLoadError::BadTable);

    // CLASS 구역(형식 버전 3 — SparksRuntime 2.1절): 이름·기반(앞선 클래스)·필드 위치·hook·handler·
    // 이벤트·초기화 함수.
    REQUIRE(original.classes.Size() == 1);
    REQUIRE(original.classes[0].fieldCount == 1);
    REQUIRE(original.classes[0].hookCount == 1);
    REQUIRE(original.classes[0].eventCount == 1);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[0].name = 9999; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[0].baseClass = 0; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[0].fieldCount = 9; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classFields[0].offset = 5; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classFields[0].bank = 1;
              m.classFields[0].slots = 2;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.hooks[0].function = 9999; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              static_cast<void>(m.hooks.TryPushBack(m.hooks[0])); // 같은 종류 두 번
              ++m.classes[0].hookCount;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.events[0].name = 9999; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[0].initializer = 9999; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classes[0].initializer = 0; // 함수 0은 this(Ref 1) 하나의 모양이 아니다
          }) == BytecodeLoadError::BadTable);
    // 밀집 배치: bank별 필드 합이 클래스 slot 수(LC6a 리뷰 S3).
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[0].slots[0] = 9; }) ==
          BytecodeLoadError::BadTable);
    // 같은 이름의 클래스 둘.
    CHECK(verify([](BytecodeModule& m) noexcept {
              BytecodeClass copy;
              copy.name = m.classes[0].name;
              static_cast<void>(m.classes.TryPushBack(copy));
          }) == BytecodeLoadError::BadTable);
    // 재진입 표시는 await가 있는 handler만.
    CHECK(verify([](BytecodeModule& m) noexcept {
              BytecodeHandler handler;
              handler.path = 0;
              handler.event = 0;
              handler.function = 0;
              handler.reentry = BytecodeReentry::Restart;
              m.classes[0].firstHandler = static_cast<uint32>(m.handlers.Size());
              m.classes[0].handlerCount = 1;
              static_cast<void>(m.handlers.TryPushBack(handler));
          }) == BytecodeLoadError::BadTable);
    // hook 함수 모양: this(Ref)가 없는 함수(최상위 Twice)는 hook이 될 수 없다.
    CHECK(verify([&](BytecodeModule& m) noexcept {
              for (uint32 index = 0; index < m.functions.Size(); ++index) {
                  if (m.String(m.functions[index].name) == "Twice") {
                      m.hooks[0].function = index;
                  }
              }
          }) == BytecodeLoadError::BadTable);
    // handler 경로 참조는 필드·문맥 참조, 이벤트 참조는 Event다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              BytecodeHandler handler;
              handler.path = 0;
              handler.event = 0;
              handler.function = 0;
              handler.eventRef = 0; // 참조 0은 Event가 아니다
              m.classes[0].firstHandler = static_cast<uint32>(m.handlers.Size());
              m.classes[0].handlerCount = 1;
              static_cast<void>(m.handlers.TryPushBack(handler));
          }) == BytecodeLoadError::BadTable);

    // 머리의 profile은 0·1이다.
    Array<uint8> copy(allocator);
    REQUIRE(copy.TryAppend(file.View()));
    constexpr usize ProfileOffset = 4 + 4 + 4 + 4 + 32 + 32;
    copy[ProfileOffset] = 7;
    CHECK(ReadError(allocator, copy.View()) == BytecodeLoadError::BadTable);
}

// `@tick` hook 값(형식 14 — EI3b1d): 왕복이 값을 보존하고 덤프는 쓴 인자만 보인다. verifier는 Tick
// 계열 밖 hook의 표지, Tick 밖 Phase, 정의 밖 비트, 음수·비유한 interval, 표지 없는 값 칸을, 읽기는
// 범위 밖 phase를 거부한다.
TEST(SparksBytecodeFile_TickHookSettings) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, TickProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    auto hookOf = [&](BytecodeHookKind kind) noexcept {
        for (usize index = 0; index < loaded.hooks.Size(); ++index) {
            if (loaded.hooks[index].kind == kind) {
                return index;
            }
        }

        return loaded.hooks.Size();
    };
    const usize tick = hookOf(BytecodeHookKind::Tick);
    const usize fixed = hookOf(BytecodeHookKind::FixedTick);
    const usize late = hookOf(BytecodeHookKind::LateTick);
    const usize enable = hookOf(BytecodeHookKind::Enable);
    REQUIRE(tick < loaded.hooks.Size() && fixed < loaded.hooks.Size());
    REQUIRE(late < loaded.hooks.Size() && enable < loaded.hooks.Size());
    CHECK(loaded.hooks[tick].tickFlags == BytecodeTickFlagsMask);
    CHECK(loaded.hooks[tick].tickPhase == BytecodeTickPhase::PreRender);
    CHECK(loaded.hooks[tick].tickInterval == 0.25);
    CHECK(loaded.hooks[tick].tickPriority == -3);
    CHECK(loaded.hooks[fixed].tickFlags == BytecodeTickIntervalSet);
    CHECK(loaded.hooks[fixed].tickInterval == 0.25);
    CHECK(loaded.hooks[late].tickFlags == 0);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains(
        "  hook Tick Spinner.on Tick phase=PreRender interval=0.25 priority=-3\n"));
    CHECK(dump.View().Contains("  hook FixedTick Spinner.on FixedTick interval=0.25\n"));
    CHECK(dump.View().Contains("  hook LateTick Spinner.on LateTick\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[enable].tickFlags = BytecodeTickIntervalSet;
              m.hooks[enable].tickInterval = 1.0;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[fixed].tickFlags |= BytecodeTickPhaseSet;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.hooks[tick].tickFlags |= 1u << 3; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.hooks[tick].tickInterval = -1.0; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[tick].tickInterval = NumericLimits<double>::Max() * 2.0;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.hooks[late].tickPriority = 5; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.hooks[late].tickInterval = 0.5; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[late].tickPhase = BytecodeTickPhase::PostPhysics;
          }) == BytecodeLoadError::BadTable);

    // 범위 밖 phase byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    loaded.hooks[tick].tickPhase = static_cast<BytecodeTickPhase>(7);
    Array<uint8> bad(allocator);
    REQUIRE(WriteBytecodeFile(loaded, bad));
    CHECK(ReadError(allocator, bad.View()) == BytecodeLoadError::BadTable);
}

// 물리 hook 재진입 정책(형식 18 — ScriptRuntime 15장 19.9절 f3-D3): 왕복이 정책을 보존하고 덤프가
// 보인다. verifier는 물리 hook이 아닌 항목의 정책과 await 없는 함수의 정책을, 읽기는 범위 밖
// 정책 byte를 거부한다.
TEST(SparksBytecodeFile_PhysicsHookReentry) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, PhysicsProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    auto hookOf = [&](BytecodeHookKind kind) noexcept {
        for (usize index = 0; index < loaded.hooks.Size(); ++index) {
            if (loaded.hooks[index].kind == kind) {
                return index;
            }
        }

        return loaded.hooks.Size();
    };
    const usize enter = hookOf(BytecodeHookKind::TriggerEnter);
    const usize exit = hookOf(BytecodeHookKind::TriggerExit);
    const usize hit = hookOf(BytecodeHookKind::CollisionEnter);
    const usize enable = hookOf(BytecodeHookKind::Enable);
    REQUIRE(enter < loaded.hooks.Size() && exit < loaded.hooks.Size());
    REQUIRE(hit < loaded.hooks.Size() && enable < loaded.hooks.Size());
    CHECK(loaded.hooks[enter].reentry == BytecodeReentry::SkipWhileBusy);
    CHECK(loaded.hooks[exit].reentry == BytecodeReentry::Restart);
    CHECK(loaded.hooks[hit].reentry == BytecodeReentry::None);
    CHECK(loaded.hooks[enable].reentry == BytecodeReentry::None);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("  hook TriggerEnter Gate.on TriggerEnter skipWhileBusy\n"));
    CHECK(dump.View().Contains("  hook TriggerExit Gate.on TriggerExit restart\n"));
    CHECK(dump.View().Contains("  hook CollisionEnter Gate.on CollisionEnter\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[enable].reentry = BytecodeReentry::SkipWhileBusy;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.hooks[hit].reentry = BytecodeReentry::Restart;
          }) == BytecodeLoadError::BadTable);

    // 범위 밖 정책 byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    loaded.hooks[enter].reentry = static_cast<BytecodeReentry>(3);
    Array<uint8> bad(allocator);
    REQUIRE(WriteBytecodeFile(loaded, bad));
    CHECK(ReadError(allocator, bad.View()) == BytecodeLoadError::BadTable);
}

// `@cvar` 표(형식 19 — ScriptRuntime 21장 25.9절 d4-D2): 왕복이 항목을 보존하고 덤프가 보인다.
// verifier는 범위 밖 클래스·필드 번호, 다른 클래스의 필드, bit 없는 필드의 항목, 항목 없는 bit
// 필드, 빈 이름·도움말, 정의 밖 범위 비트, 숫자가 아닌 종류의 범위, 표지 없는 범위 값, Min > Max,
// 종류에 맞지 않는 기본값을, 읽기는 범위 밖 종류 byte를 거부한다.
TEST(SparksBytecodeFile_CVarTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, CVarProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    REQUIRE(loaded.cvars.Size() == 3);
    REQUIRE(loaded.classes.Size() == 1);
    const BytecodeCVar& rate = loaded.cvars[0];
    CHECK(rate.classIndex == 0);
    CHECK(loaded.String(loaded.classFields[rate.field].name) == "Rate");
    CHECK((loaded.classFields[rate.field].attributes & BytecodeFieldCVar) != 0);
    CHECK(loaded.String(rate.name) == "game.keeper.rate");
    CHECK(loaded.String(rate.help) == "Keeper speed");
    CHECK(rate.kind == BytecodeCVarKind::Float);
    CHECK(rate.rangeFlags == BytecodeCVarRangeMask);
    CHECK(rate.min == 0.0);
    CHECK(rate.max == 10.0);
    CHECK(platform::BitCast<double>(rate.defaultValue) == 1.5);
    const BytecodeCVar& title = loaded.cvars[1];
    CHECK(loaded.String(loaded.classFields[title.field].name) == "Title");
    CHECK(title.kind == BytecodeCVarKind::String);
    CHECK(title.rangeFlags == 0);
    CHECK(loaded.String(static_cast<uint32>(title.defaultValue)) == "plain");
    const BytecodeCVar& on = loaded.cvars[2];
    CHECK(on.kind == BytecodeCVarKind::Bool);
    CHECK(on.defaultValue == 1);
    const uint32 plain = rate.field + 1;
    CHECK((loaded.classFields[plain].attributes & BytecodeFieldCVar) == 0);

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("  field Rate s0 x1 float cvar\n"));
    CHECK(dump.View().Contains("cvar0 = Keeper.Rate \"game.keeper.rate\" float default 1.5 min=0 "
                               "max=10 help \"Keeper speed\"\n"));
    CHECK(dump.View().Contains(
        "cvar1 = Keeper.Title \"game.keeper.title\" string default \"plain\" help "
        "\"Keeper title\"\n"));
    CHECK(dump.View().Contains(
        "cvar2 = Keeper.On \"game.keeper.on\" bool default true help \"Keeper switch\"\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].classIndex = 5; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].field = 99; }) ==
          BytecodeLoadError::BadTable);
    // bit 없는 필드(Plain)를 가리킨다.
    CHECK(verify([&](BytecodeModule& m) noexcept { m.cvars[0].field = plain; }) ==
          BytecodeLoadError::BadTable);
    // 항목 없는 bit 필드.
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.classFields[plain].attributes |= BytecodeFieldCVar;
          }) == BytecodeLoadError::BadTable);
    // bit를 잃은 필드의 항목.
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.classFields[m.cvars[2].field].attributes &= ~BytecodeFieldCVar;
          }) == BytecodeLoadError::BadTable);
    // 다른 클래스의 필드: 빈 클래스를 하나 더 두고 그 클래스를 가리킨다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              BytecodeClass other = m.classes[0];
              other.name = m.cvars[0].name; // 이름은 모듈 안에서 하나
              other.firstField = 0;
              other.fieldCount = 0;
              other.hookCount = 0;
              other.handlerCount = 0;
              other.eventCount = 0;
              other.id = {};
              for (uint16& slots : other.slots) {
                  slots = 0;
              }

              static_cast<void>(m.classes.TryPushBack(other));
              m.cvars[0].classIndex = 1;
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].name = m.cvars[0].help + 1000; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].rangeFlags |= 1u << 2; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[2].rangeFlags = BytecodeCVarMinSet; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].rangeFlags = BytecodeCVarMinSet; }) ==
          BytecodeLoadError::BadTable); // 표지 없는 Max 칸이 10
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[0].min = 11.0; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[2].defaultValue = 2; }) ==
          BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.cvars[0].defaultValue =
                  platform::BitCast<uint64>(NumericLimits<double>::Max() * 2.0);
          }) == BytecodeLoadError::BadTable);
    CHECK(verify([](BytecodeModule& m) noexcept { m.cvars[1].defaultValue = 1u << 30; }) ==
          BytecodeLoadError::BadTable);

    // 범위 밖 종류 byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    loaded.cvars[0].kind = static_cast<BytecodeCVarKind>(9);
    Array<uint8> bad(allocator);
    REQUIRE(WriteBytecodeFile(loaded, bad));
    CHECK(ReadError(allocator, bad.View()) == BytecodeLoadError::BadTable);
}

// 이름이 name인 클래스 필드의 번호다(없으면 NoBytecodeIndex).
uint32 ClassFieldNamed(const BytecodeModule& module, StringView name) noexcept {
    for (uint32 at = 0; at < module.classFields.Size(); ++at) {
        if (module.String(module.classFields[at].name) == name) {
            return at;
        }
    }

    return NoBytecodeIndex;
}

// `@editorButton` 함수 표(형식 26): 클래스·함수 순의 항목, 다시 쓰기, 덤프를 보고, verifier가 순서·
// 중복, 클래스 밖 함수, 메서드 아닌 본문(초기화·hook·handler), 인자나 돌려주는 값이 있는 함수, 겹친
// FunctionId를 거부한다.
TEST(SparksBytecodeFile_EditorButtonTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, EditorButtonProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    REQUIRE(loaded.classes.Size() == 2);
    REQUIRE(loaded.editorButtons.Size() == 3);
    auto nameOf = [&](usize at) noexcept {
        return loaded.String(loaded.functions[loaded.editorButtons[at].function].name);
    };
    CHECK(loaded.String(loaded.classes[0].name) == "Panel");
    CHECK(loaded.editorButtons[0].classIndex == 0);
    CHECK(nameOf(0) == "Panel.Reset");
    CHECK(loaded.editorButtons[1].classIndex == 0);
    CHECK(nameOf(1) == "Panel.Check");
    CHECK(loaded.editorButtons[2].classIndex == 1);
    CHECK(nameOf(2) == "Child.Extra");
    CHECK(loaded.editorButtons[0].id.IsZero()); // 발급 대기다

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("button0 = Panel.Reset\n"));
    CHECK(dump.View().Contains("button1 = Panel.Check\n"));
    CHECK(dump.View().Contains("button2 = Child.Extra\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    auto functionNamed = [&](StringView name) noexcept {
        for (uint32 at = 0; at < loaded.functions.Size(); ++at) {
            if (loaded.String(loaded.functions[at].name) == name) {
                return at;
            }
        }

        return NoBytecodeIndex;
    };
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    // 한 항목만 남긴 표에 함수를 바꿔 넣는다(순서 규칙과 섞이지 않게).
    auto withOnly = [&](uint32 classIndex, uint32 function) noexcept {
        return verify([&](BytecodeModule& m) noexcept {
            static_cast<void>(m.editorButtons.TryResize(1));
            m.editorButtons[0].classIndex = classIndex;
            m.editorButtons[0].function = function;
        });
    };
    const uint32 plain = functionNamed("Panel.Plain");
    const uint32 take = functionNamed("Panel.Take");
    const uint32 total = functionNamed("Panel.Total");
    REQUIRE(plain != NoBytecodeIndex);
    REQUIRE(take != NoBytecodeIndex);
    REQUIRE(total != NoBytecodeIndex);
    CHECK(withOnly(0, plain) == BytecodeLoadError::None);
    CHECK(withOnly(1, plain) == Bad); // 다른 클래스의 메서드
    CHECK(withOnly(2, plain) == Bad); // 없는 클래스
    CHECK(withOnly(0, NoBytecodeIndex) == Bad);
    CHECK(withOnly(0, take) == Bad); // 인자가 있다
    REQUIRE(loaded.classes[0].initializer != NoBytecodeIndex);
    REQUIRE(loaded.classes[0].hookCount == 1);
    REQUIRE(loaded.classes[0].handlerCount == 1);
    CHECK(withOnly(0, loaded.classes[0].initializer) == Bad);
    CHECK(withOnly(0, loaded.hooks[loaded.classes[0].firstHook].function) == Bad);
    CHECK(withOnly(0, loaded.handlers[loaded.classes[0].firstHandler].function) == Bad);
    // `int` 반환은 `Result<void>`와 같은 모양(Scalar 1 slot)이라 표에서는 갈리지 않는다. 언어
    // 검사가 막는다(S0621).
    CHECK(withOnly(0, total) == BytecodeLoadError::None);
    // 순서: 클래스 순이 뒤집힘, 함수 순이 뒤집힘, 같은 항목 둘.
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeEditorButton swapped = m.editorButtons[1];
              m.editorButtons[1] = m.editorButtons[2];
              m.editorButtons[2] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeEditorButton swapped = m.editorButtons[0];
              m.editorButtons[0] = m.editorButtons[1];
              m.editorButtons[1] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editorButtons[1] = m.editorButtons[0]; }) ==
          Bad);
    // FunctionId: 서로 다르면 되고 겹치면 안 된다(0은 여럿일 수 있다 — 위 원본).
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editorButtons[0].id = BytecodeStableId{1, 2};
              m.editorButtons[2].id = BytecodeStableId{1, 3};
          }) == BytecodeLoadError::None);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editorButtons[0].id = BytecodeStableId{1, 2};
              m.editorButtons[2].id = BytecodeStableId{1, 2};
          }) == Bad);
}

// RPC 테이블(형식 29): 선언한 RPC와 재정의가 클래스·함수 순으로 하나씩이고 재정의는 처음 선언의
// 값을 싣는다. 왕복이 같은 byte이고 덤프가 보인다. verifier는 순서·중복, 메서드가 아닌 함수,
// 돌려주는 값이 있거나 멈추는 함수, 대상에 맞지 않는 인자, 매개변수 밖의 bit를, 읽기는 정의 밖 대상
// byte를 거부한다.
TEST(SparksBytecodeFile_RpcTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, RpcProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    enum : usize {
        BaseTake,
        ChildTake,
        Tell,
        Ask
    };
    REQUIRE(loaded.rpcs.Size() == Ask + 1);
    const auto nameOf = [&](usize at) noexcept {
        return loaded.String(loaded.functions[loaded.rpcs[at].function].name);
    };
    CHECK((nameOf(BaseTake) == "Base.Take" && nameOf(ChildTake) == "Child.Take"));
    CHECK((nameOf(Tell) == "Child.Tell" && nameOf(Ask) == "Child.Ask"));
    constexpr usize Takes[] = {BaseTake, ChildTake};
    for (const usize at : Takes) {
        const BytecodeRpc& rpc = loaded.rpcs[at];
        CHECK(rpc.classIndex == at);
        CHECK(rpc.target == BytecodeRpcTarget::Server);
        CHECK(rpc.flags == (BytecodeRpcReliable | (at == ChildTake ? BytecodeRpcOverride : 0)));
        CHECK((rpc.rateLimit == 2.5 && rpc.burst == 7));
        CHECK(loaded.String(rpc.validator) == "Positive");
        CHECK(rpc.requiredRefs[0] == 2); // 둘째 객체만 null이면 안 된다
    }

    CHECK(loaded.rpcs[Tell].target == BytecodeRpcTarget::AllClients);
    CHECK(loaded.rpcs[Tell].flags == BytecodeRpcSkipOwner);
    CHECK(loaded.rpcs[Ask].target == BytecodeRpcTarget::OwnerClient);
    CHECK((loaded.rpcs[Ask].flags == 0 && loaded.rpcs[Ask].validator == NoBytecodeIndex));
    CHECK(loaded.String(loaded.rpcs[Ask].signature) == "");

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    CHECK(platform::MemoryCompare(again.Data(), file.Data(), file.Size()) == 0);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("rpc0 = Base.Take Server reliable "));
    CHECK(dump.View().Contains("rpc2 = Child.Tell AllClients "));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    constexpr BytecodeLoadError Good = BytecodeLoadError::None;
    using Rpc = BytecodeRpc;
    auto withEntry = [&](usize at, auto&& change) noexcept {
        return verify([&](BytecodeModule& m) noexcept { change(m.rpcs[at]); });
    };
    auto withFunction = [&](uint32 classIndex, StringView name) noexcept {
        return verify([&](BytecodeModule& m) noexcept {
            static_cast<void>(m.rpcs.TryResize(1));
            m.rpcs[0] = Rpc();
            m.rpcs[0].classIndex = classIndex;
            m.rpcs[0].signature = loaded.rpcs[Ask].signature;
            for (uint32 at = 0; at < m.functions.Size(); ++at) {
                if (m.String(m.functions[at].name) == name) {
                    m.rpcs[0].function = at;
                }
            }
        });
    };
    CHECK(verify([](BytecodeModule&) noexcept {}) == Good);
    CHECK(withFunction(0, "Base.Plain") == Good);
    CHECK(withFunction(1, "Base.Plain") == Bad); // 다른 클래스의 메서드
    CHECK(withFunction(2, "Base.Plain") == Bad); // 없는 클래스
    CHECK(withFunction(0, "Base.None") == Bad);
    CHECK(withFunction(1, "Child.$init") == Bad);
    CHECK(withFunction(1, "Child.Awake") == Bad);
    CHECK(withFunction(1, "Child.Total") == Bad); // 돌려주는 값이 있다
    CHECK(withFunction(0, "Base.Slow") == Bad);   // 멈출 수 있다

    // 대상에 맞지 않는 인자와 없는 문자열이다.
    CHECK(withEntry(Ask, [](Rpc& r) noexcept { r.target = BytecodeRpcTarget::Count; }) == Bad);
    CHECK(withEntry(Ask, [](Rpc& r) noexcept { r.flags = 0x80; }) == Bad);
    CHECK(withEntry(Ask, [](Rpc& r) noexcept { r.flags = BytecodeRpcSkipOwner; }) == Bad);
    CHECK(withEntry(Ask, [](Rpc& r) noexcept { r.rateLimit = 1.0; }) == Bad);
    CHECK(withEntry(Ask, [](Rpc& r) noexcept { r.signature = 9999; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.rpcs[Ask].validator = m.rpcs[BaseTake].validator;
          }) == Bad);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.burst = 0; }) == Good);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.burst = 0x8000'0000u; }) == Bad);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.rateLimit = 0.0; }) == Bad); // burst만 남았다
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.rateLimit = -1.0; }) == Bad);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept {
              r.rateLimit = NumericLimits<double>::Max() * 2.0;
          }) == Bad);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.validator = 9999; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.rpcs[BaseTake].validator = m.rpcs[Tell].signature; // 이름이 아니다
          }) == Bad);
    // null이면 안 되는 자리는 this를 뺀 객체 매개변수 안이다.
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.requiredRefs[0] = 3; }) == Good);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.requiredRefs[0] = 4; }) == Bad);
    CHECK(withEntry(BaseTake, [](Rpc& r) noexcept { r.requiredRefs[3] = uint64(1) << 63; }) == Bad);
    // 부르는 쪽의 참조도 같은 서명을 싣는다. 없으면 거부한다.
    usize call = 0;
    while (call + 1 < loaded.refs.Size() &&
           loaded.refs[call].kind != BytecodeRefKind::RpcFunction) {
        ++call;
    }

    REQUIRE(loaded.refs[call].kind == BytecodeRefKind::RpcFunction);
    CHECK(loaded.refs[call].detail == loaded.rpcs[Tell].signature);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.refs[call].detail = NoBytecodeIndex; }) ==
          Bad);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.refs[call].detail = static_cast<uint32>(m.stringOffsets.Size());
          }) == Bad);
    // 순서와 중복이다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              const Rpc swapped = m.rpcs[Tell];
              m.rpcs[Tell] = m.rpcs[Ask];
              m.rpcs[Ask] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.rpcs[Ask] = m.rpcs[Tell]; }) == Bad);

    // 정의 밖 대상 byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    BytecodeModule changed(allocator);
    REQUIRE(ReadBytecodeFile(file.View(), changed, rejection));
    changed.rpcs[Ask].target = static_cast<BytecodeRpcTarget>(9);
    Array<uint8> broken(allocator);
    REQUIRE(WriteBytecodeFile(changed, broken));
    CHECK(ReadError(allocator, broken.View()) == Bad);
}

// `@edit` 범위 표(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1): 클래스 필드 항목이 필드 순으로
// 먼저, struct 멤버 항목이 뒤에 오고 값은 필드 종류대로(정수 정확한 값, float32도 double)다. 왕복이
// 같은 byte이고 덤프가 보인다. verifier는 정의 밖 owner·종류·표지, 빈 표지, 범위 밖·bit 없는 필드,
// 순서·중복, 표지 없는 칸의 값, 비유한 실수, Min > Max, 필드 타입과 다른 종류·숫자 아닌 필드,
// 타입에 들지 않는 값(정수 비트 폭, float32 반올림 한계)을, 읽기는 정의 밖 owner·종류 byte를
// 거부한다.
TEST(SparksBytecodeFile_EditRangeTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, EditRangeProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    REQUIRE(loaded.editRanges.Size() == 4);
    const uint32 small = ClassFieldNamed(loaded, "Small");
    const uint32 plain = ClassFieldNamed(loaded, "Plain");
    REQUIRE(small != NoBytecodeIndex);
    REQUIRE(plain != NoBytecodeIndex);
    const BytecodeEditRange& first = loaded.editRanges[0];
    CHECK(first.owner == BytecodeEditOwner::ClassField);
    CHECK(first.field == small);
    CHECK(first.kind == BytecodeEditNumberKind::Int);
    CHECK(first.flags == BytecodeEditRangeMask);
    CHECK(static_cast<int64>(first.min) == -5);
    CHECK(static_cast<int64>(first.max) == 5);
    const BytecodeEditRange& speed = loaded.editRanges[1];
    CHECK(loaded.String(loaded.classFields[speed.field].name) == "Speed");
    CHECK(speed.kind == BytecodeEditNumberKind::Float);
    CHECK(speed.flags == BytecodeEditMaxSet);
    CHECK(speed.min == 0);
    CHECK(platform::BitCast<double>(speed.max) == 1.5);
    const BytecodeEditRange& count = loaded.editRanges[2];
    CHECK(loaded.String(loaded.classFields[count.field].name) == "Count");
    CHECK(count.kind == BytecodeEditNumberKind::UInt);
    CHECK(count.flags == BytecodeEditMinSet);
    CHECK(count.min == 2);
    const BytecodeEditRange& level = loaded.editRanges[3];
    CHECK(level.owner == BytecodeEditOwner::StructMember);
    CHECK(loaded.String(loaded.typeFields[level.field].name) == "Level");
    CHECK(level.kind == BytecodeEditNumberKind::UInt);
    CHECK(level.min == 0);
    CHECK(level.max == 255);
    const uint32 memberPlain = level.field + 1;
    CHECK(loaded.String(loaded.typeFields[memberPlain].name) == "Plain");

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("edit0 = Ranged.Small int min=-5 max=5\n"));
    CHECK(dump.View().Contains("edit1 = Ranged.Speed float max=1.5\n"));
    CHECK(dump.View().Contains("edit2 = Ranged.Count uint min=2\n"));
    CHECK(dump.View().Contains("edit3 = Tint.Level uint min=0 max=255\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].owner = static_cast<BytecodeEditOwner>(5);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].kind = static_cast<BytecodeEditNumberKind>(7);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[0].flags = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[0].flags |= 1u << 2; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[2].field = 99; }) == Bad);
    // 범위 없는 `@edit` 필드(Plain)는 되지만(bit가 있다) 순서를 지켜야 한다 — Small 뒤·Speed 앞.
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.editRanges[0].field = plain;
              m.editRanges[0].min = 0;
              m.editRanges[0].max = 0;
              m.editRanges[0].flags = BytecodeEditMinSet;
          }) == BytecodeLoadError::None);
    // bit 없는 필드(Paint).
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[2].field = ClassFieldNamed(m, "Paint");
          }) == Bad);
    // bit 없는 struct 멤버(Tint.Plain)·범위 밖 멤버 번호.
    CHECK(verify([&](BytecodeModule& m) noexcept { m.editRanges[3].field = memberPlain; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[3].field = 999; }) == Bad);
    // 순서: 필드 순이 뒤집힘, 같은 필드 둘, struct 멤버가 클래스 필드 앞.
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeEditRange swapped = m.editRanges[0];
              m.editRanges[0] = m.editRanges[1];
              m.editRanges[1] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[1] = m.editRanges[0]; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              const BytecodeEditRange swapped = m.editRanges[2];
              m.editRanges[2] = m.editRanges[3];
              m.editRanges[3] = swapped;
          }) == Bad);
    // 표지 없는 칸의 값, 비유한 실수, Min > Max(정수·부호 없음·실수).
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[1].min = 7; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].max = platform::BitCast<uint64>(NumericLimits<double>::Max() * 2.0);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].min = static_cast<uint64>(int64{6});
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[3].min = 300; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].flags = BytecodeEditRangeMask;
              m.editRanges[1].min = platform::BitCast<uint64>(2.0);
          }) == Bad);
    // 종류가 필드 타입과 다름(int8에 Float·UInt, float32에 Int), 숫자 아닌 필드(Label).
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].kind = BytecodeEditNumberKind::Float;
              m.editRanges[0].min = platform::BitCast<uint64>(-5.0);
              m.editRanges[0].max = platform::BitCast<uint64>(5.0);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].kind = BytecodeEditNumberKind::UInt;
              m.editRanges[0].min = 0;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].kind = BytecodeEditNumberKind::Int;
              m.editRanges[1].max = 1;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[2].field = ClassFieldNamed(m, "Label");
          }) == Bad);
    // 타입에 들지 않는 값: int8에 -129·128, uint8 멤버에 256, float32에 반올림 한계(무한대가 되는
    // 크기). 한계 바로 아래(FLT_MAX)와 int8 끝값은 된다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[0].min = static_cast<uint64>(int64{-129});
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[0].max = 128; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.editRanges[3].max = 256; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].max = platform::BitCast<uint64>(Float32RoundingLimit);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].flags = BytecodeEditRangeMask;
              m.editRanges[1].min = platform::BitCast<uint64>(-Float32RoundingLimit);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.editRanges[1].max =
                  platform::BitCast<uint64>(static_cast<double>(NumericLimits<float>::Max()));
              m.editRanges[0].min = static_cast<uint64>(int64{-128});
              m.editRanges[0].max = 127;
          }) == BytecodeLoadError::None);

    // 정의 밖 owner·종류 byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    for (usize which = 0; which < 2; ++which) {
        BytecodeModule changed(allocator);
        BytecodeRejection read;
        REQUIRE(ReadBytecodeFile(file.View(), changed, read));
        if (which == 0) {
            changed.editRanges[0].owner = static_cast<BytecodeEditOwner>(9);
        } else {
            changed.editRanges[0].kind = static_cast<BytecodeEditNumberKind>(9);
        }

        Array<uint8> bad(allocator);
        REQUIRE(WriteBytecodeFile(changed, bad));
        CHECK(ReadError(allocator, bad.View()) == Bad);
    }
}

// 복제 필드 표(형식 27 — ScriptRuntime 56장 7b-D5): `@net` 클래스 필드가 인자가 없어도 하나씩 필드
// 순으로, 그 뒤에 `@net` struct 멤버가 온다. 왕복이 같은 byte이고 덤프가 보인다. verifier는 정의 밖
// 값, 순서·중복, 짝이 없는 항목과 빠진 항목, 컴파일러가 거부하는 인자 조합을, 읽기는 정의 밖 owner·
// 조건·종류 byte를 거부한다.
TEST(SparksBytecodeFile_NetFieldTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, NetFieldProgram));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    enum Entry : usize {
        Plain,
        Charge,
        Marked,
        Small,
        Count,
        Names,
        Spot,
        Note,
        Held,
        Label,
        Fill
    };
    REQUIRE(loaded.netFields.Size() == Fill + 1);
    const auto nameOf = [&](usize at) noexcept {
        const BytecodeNetField& net = loaded.netFields[at];
        return loaded.String(net.owner == BytecodeEditOwner::ClassField
                                 ? loaded.classFields[net.field].name
                                 : loaded.typeFields[net.field].name);
    };
    CHECK(nameOf(Plain) == "Plain" && nameOf(Held) == "Held");
    CHECK(nameOf(Label) == "Label" && nameOf(Fill) == "Fill");
    CHECK(loaded.netFields[Plain].flags == 0);
    CHECK(loaded.netFields[Plain].group == NoBytecodeIndex);
    CHECK(loaded.netFields[Charge].condition == BytecodeNetCondition::OwnerOnly);
    CHECK(loaded.netFields[Charge].flags == BytecodeNetPredicted);
    CHECK(loaded.netFields[Marked].condition == BytecodeNetCondition::SkipOwner);
    CHECK(loaded.String(loaded.netFields[Marked].group) == "Team");
    CHECK(loaded.netFields[Small].flags == BytecodeNetRange);
    CHECK(loaded.netFields[Small].rangeKind == BytecodeEditNumberKind::Int);
    CHECK(static_cast<int64>(loaded.netFields[Small].min) == -5);
    CHECK(loaded.netFields[Small].max == 10);
    CHECK(loaded.netFields[Count].rangeKind == BytecodeEditNumberKind::UInt);
    CHECK(loaded.netFields[Names].maxCount == 4);
    CHECK(loaded.netFields[Names].maxElementBytes == 24);
    CHECK(loaded.netFields[Spot].condition == BytecodeNetCondition::InitialOnly);
    CHECK(loaded.netFields[Spot].precision == 0.1);
    CHECK(loaded.netFields[Note].maxCount == 32);
    CHECK(loaded.netFields[Label].owner == BytecodeEditOwner::StructMember);
    CHECK(platform::BitCast<double>(loaded.netFields[Fill].max) == 1.0);

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("net0 = Netted.Plain everyone\n"));
    CHECK(dump.View().Contains("net1 = Netted.Charge owner-only predicted\n"));
    CHECK(dump.View().Contains("net2 = Netted.Marked skip-owner group=Team\n"));
    CHECK(dump.View().Contains("net3 = Netted.Small everyone min=-5 max=10\n"));
    CHECK(dump.View().Contains("net5 = Netted.Names everyone count=4 element-bytes=24\n"));
    CHECK(dump.View().Contains("net9 = Gear.Label everyone count=16\n"));

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    // 항목 하나의 칸을 바꾼다.
    auto withEntry = [&](usize at, auto&& change) noexcept {
        return verify([&](BytecodeModule& m) noexcept { change(m.netFields[at]); });
    };
    using Net = BytecodeNetField;
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.owner = BytecodeEditOwner::Count; }) == Bad);
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.condition = BytecodeNetCondition::Count; }) ==
          Bad);
    CHECK(withEntry(Small, [](Net& n) noexcept { n.rangeKind = BytecodeEditNumberKind::Count; }) ==
          Bad);
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.flags = 1u << 2; }) == Bad);
    CHECK(withEntry(Held, [](Net& n) noexcept { n.field = 999; }) == Bad);
    // 그룹 이름: 없는 문자열, 식별자가 아닌 문자열.
    CHECK(withEntry(Marked, [](Net& n) noexcept { n.group = 9999; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.netFields[Marked].group = m.classFields[m.netFields[Names].field].type;
          }) == Bad);
    // Predicted는 조건 없음이나 OwnerOnly뿐이고 그룹이 없다.
    CHECK(withEntry(Marked, [](Net& n) noexcept { n.flags = BytecodeNetPredicted; }) == Bad);
    CHECK(withEntry(Charge, [](Net& n) noexcept {
              n.condition = BytecodeNetCondition::InitialOnly;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.netFields[Charge].group = m.netFields[Marked].group;
          }) == Bad);
    CHECK(withEntry(Charge, [](Net& n) noexcept { n.condition = BytecodeNetCondition::None; }) ==
          BytecodeLoadError::None);
    // 범위: 표지 없는 값, 같은 두 끝, 뒤집힘, 타입 밖, 다른 종류, 숫자가 아닌 필드.
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.max = 1; }) == Bad);
    CHECK(withEntry(Small, [](Net& n) noexcept { n.max = n.min; }) == Bad);
    CHECK(withEntry(Small, [](Net& n) noexcept { n.min = 11; }) == Bad);
    CHECK(withEntry(Small, [](Net& n) noexcept { n.max = 128; }) == Bad);
    CHECK(withEntry(Small, [](Net& n) noexcept {
              n.rangeKind = BytecodeEditNumberKind::UInt;
              n.min = 0;
          }) == Bad);
    CHECK(withEntry(Held, [](Net& n) noexcept {
              n.flags = BytecodeNetRange;
              n.max = 1;
          }) == Bad);
    // 실수 범위는 정밀도가 있어야 하고 칸 수가 2^32 - 1까지다.
    CHECK(withEntry(Fill, [](Net& n) noexcept { n.precision = 0.0; }) == Bad);
    CHECK(withEntry(Fill, [](Net& n) noexcept { n.precision = 1.0e-10; }) == Bad);
    CHECK(withEntry(Fill, [](Net& n) noexcept {
              n.max = platform::BitCast<uint64>(4294967295.0);
              n.precision = 1.0;
          }) == BytecodeLoadError::None);
    CHECK(withEntry(Fill, [](Net& n) noexcept {
              n.max = platform::BitCast<uint64>(4294967296.0);
              n.precision = 1.0;
          }) == Bad);
    // 정밀도는 실수와 vec3, 음수와 비유한은 아니다.
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.precision = 1.0; }) == Bad);
    CHECK(withEntry(Spot, [](Net& n) noexcept { n.precision = -1.0; }) == Bad);
    CHECK(withEntry(Spot, [](Net& n) noexcept {
              n.precision = NumericLimits<double>::Max() * 2.0;
          }) == Bad);
    // 상한: 값의 범위와 필드 타입.
    CHECK(withEntry(Note, [](Net& n) noexcept { n.maxCount = BytecodeNetMaxCount; }) ==
          BytecodeLoadError::None);
    CHECK(withEntry(Note, [](Net& n) noexcept { n.maxCount = BytecodeNetMaxCount + 1; }) == Bad);
    CHECK(withEntry(Names, [](Net& n) noexcept { n.maxElementBytes = BytecodeNetMaxCount + 1; }) ==
          Bad);
    CHECK(withEntry(Plain, [](Net& n) noexcept { n.maxCount = 1; }) == Bad);
    CHECK(withEntry(Note, [](Net& n) noexcept { n.maxElementBytes = 1; }) == Bad);
    // struct 멤버는 값 인자만, 하나 이상이다.
    CHECK(withEntry(Label, [](Net& n) noexcept { n.maxCount = 0; }) == Bad);
    CHECK(withEntry(Label,
                    [](Net& n) noexcept { n.condition = BytecodeNetCondition::OwnerOnly; }) == Bad);
    CHECK(withEntry(Label, [](Net& n) noexcept { n.flags = BytecodeNetPredicted; }) == Bad);
    // 순서·중복, 빠진 항목, `@net` bit가 없는 필드의 항목.
    CHECK(verify([](BytecodeModule& m) noexcept {
              const Net swapped = m.netFields[Plain];
              m.netFields[Plain] = m.netFields[Charge];
              m.netFields[Charge] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              const Net swapped = m.netFields[Held];
              m.netFields[Held] = m.netFields[Label];
              m.netFields[Label] = swapped;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.netFields[Charge] = m.netFields[Plain]; }) ==
          Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              static_cast<void>(m.netFields.TryResize(m.netFields.Size() - 1));
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classFields[m.netFields[Plain].field].attributes &= ~BytecodeFieldNet;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classFields[m.netFields[Plain].field + 1].attributes |= BytecodeFieldNet;
          }) == Bad);

    // 정의 밖 owner·조건·종류 byte는 읽기가 거부한다(쓰기는 값을 그대로 싣는다).
    for (usize which = 0; which < 3; ++which) {
        BytecodeModule changed(allocator);
        BytecodeRejection read;
        REQUIRE(ReadBytecodeFile(file.View(), changed, read));
        Net& entry = changed.netFields[Plain];
        if (which == 0) {
            entry.owner = static_cast<BytecodeEditOwner>(9);
        } else if (which == 1) {
            entry.condition = static_cast<BytecodeNetCondition>(9);
        } else {
            entry.rangeKind = static_cast<BytecodeEditNumberKind>(9);
        }

        Array<uint8> bad(allocator);
        REQUIRE(WriteBytecodeFile(changed, bad));
        CHECK(ReadError(allocator, bad.View()) == Bad);
    }
}

// 원소 이벤트 handler(형식 28 — ScriptRuntime 56장 7b-D27): 종류가 왕복에 남고, verifier는 감시
// 필드의 타입과 어긋나는 종류·이름·참조·재진입을 거부한다.
TEST(SparksBytecodeFile_ElementHandlers) {
    constexpr StringView Source = R"(class Bag : Actor {
    @net let Items = NetArray<int>();
    @net let Marks = NetSet<int>();
    @net(MaxElementBytes: 64) let Score = NetMap<string, int>();
    var Plain: Array<int> = [];

    on Items.ItemRemoved(item: int) { _ = item; }
    on Items.ItemAdded(item: int) { _ = item; }
    on Score.ItemChanged(key: string) { _ = key; }
    on Marks.Reset() {}
    on Marks.Changed() {}
    on Plain.Changed() {}
}
)";
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, Source));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    enum Entry : usize {
        Removed,
        Added,
        Changed,
        Reset,
        Whole,
        Other
    };
    REQUIRE(loaded.handlers.Size() == Other + 1);
    constexpr BytecodeElementEvent Expected[] = {
        BytecodeElementEvent::Removed, BytecodeElementEvent::Added, BytecodeElementEvent::Changed,
        BytecodeElementEvent::Reset,   BytecodeElementEvent::None,  BytecodeElementEvent::None};
    for (usize at = 0; at < loaded.handlers.Size(); ++at) {
        CHECK(loaded.handlers[at].element == Expected[at]);
        CHECK(loaded.handlers[at].eventRef == NoBytecodeIndex);
    }

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);
    auto withEntry = [&](usize at, auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module, module.handlers[at]);
        return VerifyBytecode(module).error;
    };
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    using Module = BytecodeModule;
    using Handler = BytecodeHandler;
    CHECK(withEntry(Added, [](Module&, Handler&) noexcept {}) == BytecodeLoadError::None);
    // 정의 밖 종류, 이름과 다른 종류, 종류와 다른 이름.
    CHECK(withEntry(Added, [](Module&, Handler& h) noexcept {
              h.element = BytecodeElementEvent::Count;
          }) == Bad);
    CHECK(withEntry(Added, [](Module&, Handler& h) noexcept {
              h.element = BytecodeElementEvent::Removed;
          }) == Bad);
    CHECK(withEntry(Added, [](Module& m, Handler& h) noexcept {
              h.event = m.handlers[Whole].event;
          }) == Bad);
    // 이벤트 참조, 재진입 표시, 빈 경로.
    CHECK(withEntry(Added, [](Module&, Handler& h) noexcept { h.eventRef = 0; }) == Bad);
    CHECK(withEntry(Added, [](Module&, Handler& h) noexcept {
              h.reentry = BytecodeReentry::Restart;
          }) == Bad);
    CHECK(withEntry(Added, [](Module&, Handler& h) noexcept { h.pathCount = 0; }) == Bad);
    // NetSet에는 바뀐 원소가 없고, 보통 배열에는 원소 이벤트가 없다.
    CHECK(withEntry(Changed, [](Module& m, Handler& h) noexcept {
              h.firstPath = m.handlers[Reset].firstPath;
          }) == Bad);
    CHECK(withEntry(Added, [](Module& m, Handler& h) noexcept {
              h.firstPath = m.handlers[Other].firstPath;
          }) == Bad);
    // 파일의 정의 밖 종류는 읽을 때 거부한다.
    BytecodeModule broken(allocator);
    REQUIRE(ReadBytecodeFile(file.View(), broken, rejection));
    broken.handlers[Added].element = BytecodeElementEvent::Count;
    Array<uint8> hostile(allocator);
    if (WriteBytecodeFile(broken, hostile)) {
        CHECK(ReadError(allocator, hostile.View()) == Bad);
    }
}

TEST(SparksBytecodeFile_AllocationFailureEverywhere) {
    SystemAllocator backing;
    Array<uint8> file(backing);
    REQUIRE(CompileFile(backing, file));
    uint64 readAttempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= readAttempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            BytecodeModule module(allocator);
            BytecodeRejection rejection;
            if (failAt != 0) {
                allocator.FailOnAttempt(failAt);
            }

            auto read = ReadBytecodeFile(file.View(), module, rejection);
            const uint64 attempts = allocator.Attempts();
            allocator.DisableFailure();
            if (failAt == 0) {
                REQUIRE(read);
                readAttempts = attempts;
            } else if (!read) {
                ++failures;
                CHECK(read.Error() == ErrorCode::OutOfMemory);
            }
        }
        CHECK(backing.Stats().liveAllocations == 1); // file만 남는다
    }

    CHECK(failures > 0);
}

// 엔진 재정의·interface 구현 표(형식 21 — ScriptRuntime 41장 33.8.2)와 클래스 interface 표(형식
// 23 — 45장 33.11 e-D1): 컴파일러가 싣는 항목, 왕복, 덤프, verifier 거부(범위·종류·ID·본문·function
// 중복·서술자(형식 22·23)·구현 이름·클래스 interface 범위와 ID·CALLN 참조 종류)와 읽기
// 거부(종류·채움 byte).
TEST(SparksBytecodeFile_ClassNativeTable) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(CompileFile(allocator, file, NativeProgram, NativeSchema));
    BytecodeModule loaded(allocator);
    BytecodeRejection rejection;
    REQUIRE(ReadBytecodeFile(file.View(), loaded, rejection));
    StringBuilder<16384> dump(allocator);
    REQUIRE(AppendBytecodeDump(dump, loaded));
    CHECK(dump.View().Contains("  native override owner 5a7e000000000000000000000000000b function "
                               "5a7e0000000000000000000000000b01 -> Hero.Ping \"x,"));
    // 재정의는 컴파일한 엔진 서술자를 싣는다(형식 22 — 44장 33.10.2 d-D3a).
    CHECK(dump.View().Contains("  native override owner 5a7e000000000000000000000000000b function "
                               "5a7e0000000000000000000000000b02 -> Hero.Signal \"x>void\"\n"));
    // interface 구현은 interface 함수의 서술자와 구현 이름을 싣는다(형식 23 — 45장 e-D1).
    CHECK(dump.View().Contains("  native interface owner 5a7e000000000000000000000000000e function "
                               "5a7e0000000000000000000000000e01 -> Hero.Wave \"x>void\" member "
                               "Wave\n"));
    CHECK(dump.View().Contains("  native interface owner 5a7e000000000000000000000000000d function "
                               "5a7e0000000000000000000000000d01 -> (inherited) \"x>void\" member "
                               "Greet\n"));
    // 클래스마다 항목(소속·순서·개수 — 리뷰 S5): Hero 5, Base 1, Kid 1(Greet는 Base 항목), Late 1,
    // Plainer 0, Inh 1(NoIndex), Mid 2, Leaf 1, Marked 0. 클래스 interface 표(형식 23): Hero는
    // IWave와 조상 IGreet, Base IGreet, Kid는 IWave만(IGreet는 Base가 썼다), Late 없음, Inh IGreet,
    // Marked 표지 IMark.
    StringBuilder<2048> summary(allocator);
    REQUIRE(AppendNativeSummary(dump.View(), summary));
    CHECK(summary.View() == StringView("Hero\n"
                                       "  override 000b 0b01 Hero.Ping\n"
                                       "  override 000b 0b02 Hero.Signal\n"
                                       "  override 000b 0c01 Hero.Score\n"
                                       "  interface 000e 0e01 Hero.Wave member Wave\n"
                                       "  interface 000d 0d01 Hero.Greet member Greet\n"
                                       "  implements 000e\n"
                                       "  implements 000d\n"
                                       "Base\n"
                                       "  interface 000d 0d01 Base.Greet member Greet\n"
                                       "  implements 000d\n"
                                       "Kid\n"
                                       "  interface 000e 0e01 Kid.Wave member Wave\n"
                                       "  implements 000e\n"
                                       "Late\n"
                                       "  interface 000d 0d01 Late.Greet member Greet\n"
                                       "Plainer\n"
                                       "Inh\n"
                                       "  interface 000d 0d01 (inherited) member Greet\n"
                                       "  implements 000d\n"
                                       "Mid\n"
                                       "  override 000b 0b01 Mid.Ping\n"
                                       "  override 000b 0b02 Mid.Signal\n"
                                       "Leaf\n"
                                       "  override 000b 0b01 Leaf.Ping\n"
                                       "Marked\n"
                                       "  implements 0010\n"));
    CHECK(loaded.classNatives.Size() == 12);
    CHECK(loaded.classInterfaces.Size() == 6);
    uint32 kid = NoBytecodeIndex;
    for (uint32 index = 0; index < loaded.classes.Size(); ++index) {
        kid = loaded.String(loaded.classes[index].name) == "Kid" ? index : kid;
    }

    REQUIRE(kid != NoBytecodeIndex);
    REQUIRE(loaded.classes[kid].nativeCount == 1);
    REQUIRE(loaded.classes[kid].initializer != NoBytecodeIndex);

    Array<uint8> again(allocator);
    REQUIRE(WriteBytecodeFile(loaded, again));
    REQUIRE(again.Size() == file.Size());
    bool same = true;
    for (usize index = 0; index < file.Size(); ++index) {
        same = same && file[index] == again[index];
    }

    CHECK(same);

    auto verify = [&](auto&& change) noexcept {
        BytecodeModule module(allocator);
        BytecodeRejection read;
        if (!ReadBytecodeFile(file.View(), module, read)) {
            return BytecodeLoadError::Truncated;
        }

        change(module);
        return VerifyBytecode(module).error;
    };
    // Hero는 첫 클래스이고 항목 0–2가 재정의, 3–4가 interface 구현이다.
    REQUIRE(loaded.String(loaded.classes[0].name) == "Hero");
    REQUIRE(loaded.classes[0].nativeCount == 5);
    const uint32 baseGreet = loaded.classNatives[loaded.classes[1].firstNative].body;
    constexpr BytecodeLoadError Bad = BytecodeLoadError::BadTable;
    CHECK(verify([](BytecodeModule&) noexcept {}) == BytecodeLoadError::None);
    CHECK(verify([](BytecodeModule& m) noexcept { ++m.classes[0].nativeCount; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { --m.classes[0].nativeCount; }) == Bad);
    // 마지막 클래스(Marked)는 항목이 없으니, 항목이 있는 마지막 클래스를 비운다.
    CHECK(verify([](BytecodeModule& m) noexcept {
              usize last = m.classes.Size();
              while (last > 0 && m.classes[last - 1].nativeCount == 0) {
                  --last;
              }

              m.classes[last - 1].nativeCount = 0;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[1].firstNative = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].kind = static_cast<BytecodeClassNativeKind>(2);
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].owner = BytecodeStableId{};
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].function = BytecodeStableId{};
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classNatives[0].body = NoBytecodeIndex; }) ==
          Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].body = static_cast<uint32>(m.functions.Size());
          }) == Bad);
    CHECK(verify([&](BytecodeModule& m) noexcept { m.classNatives[0].body = baseGreet; }) == Bad);
    // 본문은 그 클래스의 메서드만이다: 같은 접두의 초기화 본문(`Kid.$init`)은 거부한다(리뷰 S7).
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.classNatives[m.classes[kid].firstNative].body = m.classes[kid].initializer;
          }) == Bad);
    // 서술자는 문자열 표 안이어야 한다(재정의 형식 22, interface 구현 형식 23).
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].descriptor = NoBytecodeIndex;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].descriptor = static_cast<uint32>(m.stringOffsets.Size());
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[3].descriptor = NoBytecodeIndex;
          }) == Bad);
    // 구현 이름은 interface 구현만 싣는다(형식 23): 빠짐·범위 밖·재정의에 있음은 거부한다.
    CHECK(verify([](BytecodeModule& m) noexcept { m.classNatives[3].member = NoBytecodeIndex; }) ==
          Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[3].member = static_cast<uint32>(m.stringOffsets.Size());
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[0].member = m.classNatives[3].member;
          }) == Bad);
    // 클래스 interface 표(형식 23): 범위(넘침·모자람·빈틈), ID 0, 같은 클래스 안 중복.
    CHECK(verify([](BytecodeModule& m) noexcept { ++m.classes[0].interfaceCount; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { --m.classes[0].interfaceCount; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classes[1].firstInterface = 0; }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classInterfaces[0] = BytecodeStableId{}; }) ==
          Bad);
    CHECK(verify([](BytecodeModule& m) noexcept { m.classInterfaces[1] = m.classInterfaces[0]; }) ==
          Bad);
    // 같은 클래스 안 function 중복: 같은 종류(재정의 둘)와 다른 종류(재정의·interface).
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[1].function = m.classNatives[0].function;
          }) == Bad);
    CHECK(verify([](BytecodeModule& m) noexcept {
              m.classNatives[3].function = m.classNatives[0].function;
          }) == Bad);
    // interface 구현은 물려받은 구현(NoIndex)일 수 있다.
    CHECK(verify([](BytecodeModule& m) noexcept { m.classNatives[3].body = NoBytecodeIndex; }) ==
          BytecodeLoadError::None);
    // NativeBaseFunction은 CALLN이 부를 수 있고, CALL은 부를 수 없다.
    uint32 native = NoBytecodeIndex;
    uint32 local = NoBytecodeIndex;
    for (uint32 index = 0; index < loaded.refs.Size(); ++index) {
        native = loaded.refs[index].kind == BytecodeRefKind::NativeFunction ? index : native;
        local = loaded.refs[index].kind == BytecodeRefKind::Function ? index : local;
    }

    REQUIRE(native != NoBytecodeIndex);
    REQUIRE(local != NoBytecodeIndex);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.refs[native].kind = BytecodeRefKind::NativeBaseFunction;
          }) == BytecodeLoadError::None);
    CHECK(verify([&](BytecodeModule& m) noexcept {
              m.refs[native].kind = BytecodeRefKind::NativeBaseFunction;
              m.refs[native].id = BytecodeStableId{};
              m.refs[native].owner = BytecodeStableId{};
              m.refs[local].kind = BytecodeRefKind::NativeBaseFunction;
          }) != BytecodeLoadError::None);
    BytecodeModule based(allocator);
    BytecodeRejection basedRead;
    REQUIRE(ReadBytecodeFile(file.View(), based, basedRead));
    based.refs[native].kind = BytecodeRefKind::NativeBaseFunction;
    StringBuilder<16384> basedDump(allocator);
    REQUIRE(AppendBytecodeDump(basedDump, based));
    CHECK(basedDump.View().Contains("native-base"));

    // 읽기: 마지막 native 항목(48 byte)의 종류와 채움 byte. CLAS 구역에서 그 뒤에는 클래스
    // interface 표(형식 23), 버튼 테이블(형식 26), 복제 필드 테이블(형식 27), RPC 테이블(형식 29)이
    // 있다.
    usize classes = NoBytecodeIndex;
    for (usize section = 0; section < 16 && classes == NoBytecodeIndex; ++section) {
        const usize at = SectionAt(file.View(), section);
        if (at + 8 <= file.Size() && file[at] == 'C' && file[at + 1] == 'L' &&
            file[at + 2] == 'A' && file[at + 3] == 'S') {
            classes = at;
        }
    }

    REQUIRE(classes != NoBytecodeIndex);
    const usize length = uint32(file[classes + 4]) | (uint32(file[classes + 5]) << 8) |
                         (uint32(file[classes + 6]) << 16) | (uint32(file[classes + 7]) << 24);
    const usize interfaceTable = 4 + 16 * loaded.classInterfaces.Size();
    const usize buttonTable = 4 + 24 * loaded.editorButtons.Size();
    REQUIRE(loaded.netFields.IsEmpty());
    REQUIRE(loaded.rpcs.IsEmpty());
    constexpr usize NetTable = 4;
    constexpr usize RpcTable = 4;
    const usize last = classes + 8 + length - RpcTable - NetTable - buttonTable - interfaceTable -
                       (1 + 3 + 16 + 16 + 4 + 4 + 4);
    auto tampered = [&](usize offset, uint8 value) noexcept {
        Array<uint8> copy(allocator);
        static_cast<void>(copy.TryAppend(file.View()));
        copy[offset] = value;
        return ReadError(allocator, copy.View());
    };
    CHECK(file[last] == static_cast<uint8>(BytecodeClassNativeKind::Override));
    CHECK(tampered(last, 2) == Bad);
    CHECK(tampered(last + 1, 1) == Bad);
    CHECK(tampered(last + 3, 0x80) == Bad);
}

} // namespace sparks_bytecode_file_tests_file
