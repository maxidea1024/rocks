#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// 순환 묶음 적재 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D8): 서로 import하는
// 모듈 A·B를 한꺼번에 링크하고 모듈 단위 타입 의존 순(타입이 필요한 모듈이 먼저)으로 등록한다.
// 묶이지 않은 session·묶인 session·travel 꼬리·CloseSession 뒤 다시 묶기, 모듈 단위 타입 순환 거부,
// 등록 실패의 묶음 되돌리기, 링크 실패, 안정 순서, reload의 추가 묶음 순서와 순서 바뀜 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_module_group_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// A는 B의 클래스를 기반으로, B의 enum을 struct 멤버로 쓴다(타입 의존 A → B). B는 A의 함수만
// 부른다(함수 import는 서로 — 순환 묶음). Hero의 Level은 Bump(1) = 11(B의 Awake), Trace는
// Twice(11) + P.Count = 23(A의 Enable)이다. 다른 모듈 Sparks 필드 접근은 아직 없으므로 A는 Level을
// 읽지 않는다.
constexpr StringView ProgramA = R"(import B;

struct Pair {
    var Feel: Mood = Mood.Wild;
    var Count: int = 1;
}

class Hero : Base {
    var Trace: int = 0;
    var P = Pair();

    on Enable() {
        Trace = Twice(11) + P.Count;
    }
}

fn Bump(value: int): int {
    return value + 10;
}
)";

constexpr StringView ProgramB = R"(import A;

enum Mood {
    Calm,
    Wild
}

open class Base : Actor {
    var Level: int = 0;

    on Awake() {
        Level = Bump(1);
    }
}

fn Twice(value: int): int {
    return value * 2;
}
)";

// A가 B 클래스의 필드(Level)를 읽는다: 다른 모듈 Sparks 클래스 필드는 아직 묶을 수 없어 링크가
// 원인 문장과 함께 거부한다(엔진 필드 ID 누락과 구별).
constexpr StringView ProgramAReads = R"(import B;

struct Pair {
    var Feel: Mood = Mood.Wild;
    var Count: int = 1;
}

class Hero : Base {
    var Trace: int = 0;
    var P = Pair();

    on Enable() {
        Trace = Twice(Level) + P.Count;
    }
}

fn Bump(value: int): int {
    return value + 10;
}
)";

// B의 기반 클래스가 A의 struct를 값 필드로 쓴다: A와 함께면 모듈 단위 타입 순환이다.
constexpr StringView ProgramBHeld = R"(import A;

enum Mood {
    Calm,
    Wild
}

open class Base : Actor {
    var Level: int = 0;
    var Held = Pair();

    on Awake() {
        Level = Bump(1);
    }
}

fn Twice(value: int): int {
    return value * 2;
}
)";

// A의 Loner는 TypeId가 발급 대기라 등록이 실패한다(B를 먼저 등록한 뒤 — 묶음 되돌리기).
constexpr StringView ProgramALoner = R"(import B;

struct Pair {
    var Feel: Mood = Mood.Wild;
    var Count: int = 1;
}

class Hero : Base {
    var Trace: int = 0;
    var P = Pair();
}

class Loner : Actor {
    var Count: int = 0;
}

fn Bump(value: int): int {
    return value + 10;
}
)";

// B에 의존하지 않는 A다(Hero 기반이 Actor, Pair에 Mood 없음): ProgramBHeld와 함께면 B → A 한
// 방향이다(지금 표 순서 B, A를 뒤집는다).
constexpr StringView ProgramAPlain = R"(import B;

struct Pair {
    var Count: int = 1;
}

class Hero : Actor {
    var Trace: int = 0;
    var P = Pair();

    on Enable() {
        Trace = Twice(1) + P.Count;
    }
}

fn Bump(value: int): int {
    return value + 10;
}
)";

// 서로 의존하지 않는 두 모듈이다(안정 순서).
constexpr StringView ProgramX = R"(class Xa : Actor {
    var V: int = 0;
}
)";

constexpr StringView ProgramY = R"(class Ya : Actor {
    var V: int = 0;
}
)";

// ProgramA·ProgramB(ProgramALoner도 — Loner는 발급 대기)의 안정 ID다.
constexpr StringView MutualManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/A.Hero", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.P", "id": "00000000000000000000000000000b12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/A.Pair", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Pair.Feel", "id": "00000000000000000000000000000b13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Pair.Count", "id": "00000000000000000000000000000b14", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Base", "id": "00000000000000000000000000000b03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/B.Base.Level", "id": "00000000000000000000000000000b15", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Mood", "id": "00000000000000000000000000000b04", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Calm", "id": "00000000000000000000000000000b16", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Wild", "id": "00000000000000000000000000000b17", "aliases": [], "retired": false }
] })json";

// ProgramA·ProgramBHeld의 안정 ID다.
constexpr StringView HeldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/A.Hero", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.P", "id": "00000000000000000000000000000b12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/A.Pair", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Pair.Feel", "id": "00000000000000000000000000000b13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Pair.Count", "id": "00000000000000000000000000000b14", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Base", "id": "00000000000000000000000000000b03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/B.Base.Level", "id": "00000000000000000000000000000b15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/B.Base.Held", "id": "00000000000000000000000000000b18", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Mood", "id": "00000000000000000000000000000b04", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Calm", "id": "00000000000000000000000000000b16", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Wild", "id": "00000000000000000000000000000b17", "aliases": [], "retired": false }
] })json";

// ProgramAPlain·ProgramBHeld의 안정 ID다(Pair.Feel 없음).
constexpr StringView PlainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/A.Hero", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Hero.P", "id": "00000000000000000000000000000b12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/A.Pair", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/A.Pair.Count", "id": "00000000000000000000000000000b14", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Base", "id": "00000000000000000000000000000b03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/B.Base.Level", "id": "00000000000000000000000000000b15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/B.Base.Held", "id": "00000000000000000000000000000b18", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/B.Mood", "id": "00000000000000000000000000000b04", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Calm", "id": "00000000000000000000000000000b16", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/B.Mood.Wild", "id": "00000000000000000000000000000b17", "aliases": [], "retired": false }
] })json";

// ProgramX·ProgramY의 안정 ID다.
constexpr StringView SplitManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/X.Xa", "id": "00000000000000000000000000000b05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/X.Xa.V", "id": "00000000000000000000000000000b19", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Y.Ya", "id": "00000000000000000000000000000b06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Y.Ya.V", "id": "00000000000000000000000000000b1a", "aliases": [], "retired": false }
] })json";

constexpr TypeId HeroType{0, 0xb01};
constexpr TypeId BaseType{0, 0xb03};
constexpr Guid HeroTraceId{0, 0xb11};
constexpr Guid BaseLevelId{0, 0xb15};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 한 패키지의 모듈 둘을 컴파일한 것이다(Module은 경로로 고른다).
struct CompiledPair {
    explicit CompiledPair(Allocator& allocator) noexcept : compiled(allocator) {
    }

    bool Build(StringView schema, StringView firstFile, StringView first, StringView secondFile,
               StringView second, StringView manifest) noexcept {
        if (!compiled.BuildPair(schema, firstFile, first, secondFile, second, manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return true;
    }

    // 경로가 name인 모듈이다.
    const sparks::BytecodeModule* Named(StringView name) const noexcept {
        for (uint32 index = 0; index < 2; ++index) {
            const sparks::BytecodeModule* module = compiled.Module(index);
            if (module != nullptr && module->path != sparks::NoBytecodeIndex &&
                module->String(module->path) == name) {
                return module;
            }
        }

        return nullptr;
    }

    Compiled compiled;
};

// 모듈 경로가 name인지다(runtime 표 순서 확인).
bool PathIs(const sparks::BytecodeModule& module, StringView name) noexcept {
    return module.path != sparks::NoBytecodeIndex && module.String(module.path) == name;
}

// 타입·컴파일 넷·session과 World 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session →
// 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), mutual(allocator),
          held(allocator), loner(allocator), plain(allocator), split(allocator), reads(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        return mutual.Build(schema.View(), "A.spark", ProgramA, "B.spark", ProgramB,
                            MutualManifest) &&
               held.Build(schema.View(), "A.spark", ProgramA, "B.spark", ProgramBHeld,
                          HeldManifest) &&
               loner.Build(schema.View(), "A.spark", ProgramALoner, "B.spark", ProgramB,
                           MutualManifest) &&
               plain.Build(schema.View(), "A.spark", ProgramAPlain, "B.spark", ProgramBHeld,
                           PlainManifest) &&
               split.Build(schema.View(), "X.spark", ProgramX, "Y.spark", ProgramY,
                           SplitManifest) &&
               reads.Build(schema.View(), "A.spark", ProgramAReads, "B.spark", ProgramB,
                           MutualManifest);
    }

    // 목록 순서 A, B의 묶음이다.
    void Group(const CompiledPair& pair, const sparks::BytecodeModule* out[2]) const noexcept {
        out[0] = pair.Named("A");
        out[1] = pair.Named("B");
    }

    // 묶음을 더한다(실패하면 사유를 실패 기록으로 남긴다).
    bool Add(ScriptSession& target, const sparks::BytecodeModule* const* group,
             usize count) noexcept {
        reason.Clear();
        if (!target.AddModules(Span<const sparks::BytecodeModule* const>(group, count), reason)) {
            return FailWith("add", reason.View());
        }

        return true;
    }

    UniquePtr<World> Make(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Group";
        desc.context = {0x47525550ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool Open(uint64 context) noexcept {
        world = Make(context);
        if (!world || !world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "open");
        }

        return true;
    }

    // 지금 World를 끝낸다(Shutdown → EndWorld(end) → 소멸).
    bool End(ScriptWorldEnd end) noexcept {
        if (!world->Shutdown() || !session.EndWorld(*world, end)) {
            return FailWith("world", "end");
        }

        world.Reset();
        return true;
    }

    // Hero를 만들어 Awake(B의 Base — A의 Bump)·Enable(A — B의 Twice) 결과를 본다.
    bool HeroRuns() noexcept {
        auto hero = world->SpawnActor(HeroType);
        if (!hero) {
            return FailWith("spawn", ErrorCodeName(hero.Error()));
        }

        return IntIs(hero.Value(), BaseLevelId, 11) && IntIs(hero.Value(), HeroTraceId, 23);
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(value.signedInteger));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    CompiledPair mutual;
    CompiledPair held;
    CompiledPair loner;
    CompiledPair plain;
    CompiledPair split;
    CompiledPair reads;
    ScriptSession session;
    StringBuilder<512> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// 묶이지 않은 session에 더한 순환 묶음은 BindWorld가 등록한다: 목록 순서가 A, B여도 타입이 필요한
// B가 먼저 들어가고, 서로의 함수를 부르는 hook이 돈다. CloseSession 뒤 다시 묶어도 같다.
TEST(ScriptWorld_ModuleGroupUnbound) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.mutual, group);
    REQUIRE(group[0] != nullptr);
    REQUIRE(group[1] != nullptr);
    REQUIRE(fixture.Add(fixture.session, group, 2));
    CHECK(fixture.session.ModuleCount() == 2);
    REQUIRE(fixture.Open(1));
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime != nullptr);
    REQUIRE(runtime->ModuleCount() == 2);
    CHECK(PathIs(runtime->ModuleAt(0), "B"));
    CHECK(PathIs(runtime->ModuleAt(1), "A"));
    CHECK(runtime->ClassCount() == 2);
    CHECK(fixture.HeroRuns());

    REQUIRE(fixture.End(ScriptWorldEnd::CloseSession));
    CHECK(fixture.session.Runtime() == nullptr);
    REQUIRE(fixture.Open(2));
    CHECK(fixture.session.Runtime()->ClassCount() == 2);
    CHECK(fixture.HeroRuns());
    CHECK(logs.Warnings() == 0);
}

// 묶인 session에는 바로 등록한다. 묶음 없이 A 하나만 더하면 B를 찾지 못해 링크가 거부된다.
TEST(ScriptWorld_ModuleGroupBound) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(1));
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.mutual, group);
    CHECK(!fixture.session.AddModule(*group[0], fixture.reason));
    CHECK(fixture.session.ModuleCount() == 0);
    CHECK(fixture.session.Runtime()->ModuleCount() == 0);
    fixture.reason.Clear();
    REQUIRE(fixture.Add(fixture.session, group, 2));
    CHECK(fixture.session.ModuleCount() == 2);
    CHECK(fixture.session.Runtime()->ClassCount() == 2);
    CHECK(fixture.HeroRuns());
    CHECK(logs.Warnings() == 0);
}

// 모듈 단위 타입 순환(A 클래스의 기반이 B, B 클래스의 값 필드가 A struct)은 링크 전에 거부한다:
// 두 모듈과 두 타입을 말하고 아무것도 더하지 않는다. 빈 묶음·null 모듈은 InvalidArgument다.
TEST(ScriptWorld_ModuleGroupTypeCycle) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(1));
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.held, group);
    auto refused = fixture.session.AddModules(Span<const sparks::BytecodeModule* const>(group, 2),
                                              fixture.reason);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(fixture.reason.View().Contains("depend on each other's types"));
    CHECK(fixture.reason.View().Contains("type 'Hero' needs"));
    CHECK(fixture.reason.View().Contains("type 'Base' needs"));
    CHECK(fixture.reason.View().Contains("move the shared types into one module"));
    CHECK(fixture.session.ModuleCount() == 0);
    CHECK(fixture.session.Runtime()->ModuleCount() == 0);

    fixture.reason.Clear();
    CHECK(fixture.session.AddModules(Span<const sparks::BytecodeModule* const>(), fixture.reason)
              .Error() == ErrorCode::InvalidArgument);
    const sparks::BytecodeModule* withNull[2] = {group[0], nullptr};
    CHECK(fixture.session
              .AddModules(Span<const sparks::BytecodeModule* const>(withNull, 2), fixture.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.session.ModuleCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 다른 모듈 Sparks 클래스 필드 읽기는 아직 묶을 수 없다: 링크가 원인 문장으로 거부하고 아무것도
// 더하지 않는다(34장 32.92절 EI6e1 발견 — VM 링크는 host 거부를 자기 오류 하나로 돌려준다).
TEST(ScriptWorld_ModuleGroupForeignField) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(1));
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.reads, group);
    CHECK(!fixture.session.AddModules(Span<const sparks::BytecodeModule* const>(group, 2),
                                      fixture.reason));
    CHECK(fixture.reason.View().Contains("'B:Base.Level'"));
    CHECK(fixture.reason.View().Contains(
        "fields of a Sparks class in another module cannot be used yet"));
    CHECK(fixture.session.ModuleCount() == 0);
    CHECK(fixture.session.Runtime()->ModuleCount() == 0);
}

// 묶음 뒤 모듈(A — 먼저 등록한 B 다음)의 등록이 실패하면 B의 등록도 되돌린다: 클래스 수·
// TypeRegistry가 그대로이고 session 목록에도 넣지 않는다(링크한 모듈은 runtime에 남는다 — Warning).
TEST(ScriptWorld_ModuleGroupRegistrationRollback) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(1));
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.loner, group);
    CHECK(!fixture.session.AddModules(Span<const sparks::BytecodeModule* const>(group, 2),
                                      fixture.reason));
    CHECK(fixture.reason.View().Contains("Loner"));
    CHECK(fixture.session.ModuleCount() == 0);
    CHECK(fixture.session.Runtime()->ClassCount() == 0);
    CHECK(!fixture.types.Acquire(BaseType));
    CHECK(!fixture.types.Acquire(HeroType));
    CHECK(logs.Contains("could not be registered"));
}

// 의존 없는 두 모듈은 목록 순서 그대로 들어간다(안정 위상 정렬 — 같은 입력이면 같은 순서).
TEST(ScriptWorld_ModuleGroupStableOrder) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* reversed[2] = {fixture.split.Named("Y"),
                                                 fixture.split.Named("X")};
    REQUIRE(reversed[0] != nullptr);
    REQUIRE(reversed[1] != nullptr);
    REQUIRE(fixture.Add(fixture.session, reversed, 2));
    REQUIRE(fixture.Open(1));
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime->ModuleCount() == 2);
    CHECK(PathIs(runtime->ModuleAt(0), "Y"));
    CHECK(PathIs(runtime->ModuleAt(1), "X"));
    CHECK(logs.Warnings() == 0);
}

// travel 사이 더한 묶음은 다음 묶기가 꼬리 경계대로 등록한다. 꼬리의 첫 묶음이 실패하면 그 묶음
// 모듈이 모두 빠지고 멈춘다 — 뒤 묶음은 목록에 남아 그 다음 묶기가 등록한다.
TEST(ScriptWorld_ModuleGroupTravelTail) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* x = fixture.split.Named("X");
    REQUIRE(x != nullptr);
    REQUIRE(fixture.session.AddModule(*x, fixture.reason));
    REQUIRE(fixture.Open(1));
    REQUIRE(fixture.End(ScriptWorldEnd::Travel));

    const sparks::BytecodeModule* failing[2] = {};
    fixture.Group(fixture.loner, failing);
    const sparks::BytecodeModule* y = fixture.split.Named("Y");
    REQUIRE(y != nullptr);
    REQUIRE(fixture.Add(fixture.session, failing, 2));
    REQUIRE(fixture.session.AddModule(*y, fixture.reason));
    CHECK(fixture.session.ModuleCount() == 4);
    {
        UniquePtr<World> refused = fixture.Make(2);
        REQUIRE(refused);
        CHECK(!refused->Initialize());
        CHECK(fixture.session.BoundWorld() == nullptr);
        CHECK(refused->Shutdown().IsOk());
    }

    CHECK(logs.Contains("dropped a module group of 2 added while unbound"));
    CHECK(fixture.session.ModuleCount() == 2);
    REQUIRE(fixture.Open(3));
    CHECK(fixture.session.Runtime()->ClassCount() == 2);
    REQUIRE(fixture.End(ScriptWorldEnd::Travel));

    // 꼬리 묶음 성공은 새 session에서 본다(실패한 A·B 경로는 링크된 채 이 runtime에 남는다).
    ScriptSession fresh(fixture.allocator);
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.mutual, group);
    {
        UniquePtr<World> first;
        WorldDesc desc;
        desc.name = "Fresh";
        desc.context = {0x46524553ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &fresh};
        auto made =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        REQUIRE(made);
        first = Move(made.Value());
        REQUIRE(first->Initialize());
        REQUIRE(first->Shutdown());
        REQUIRE(fresh.EndWorld(*first, ScriptWorldEnd::Travel));
        REQUIRE(
            fresh.AddModules(Span<const sparks::BytecodeModule* const>(group, 2), fixture.reason));
        desc.context = {0x46524553ull, 2};
        auto second =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        REQUIRE(second);
        REQUIRE(second.Value()->Initialize());
        CHECK(fresh.Runtime()->ClassCount() == 2);
        CHECK(PathIs(fresh.Runtime()->ModuleAt(0), "B"));
        REQUIRE(second.Value()->Shutdown());
        REQUIRE(fresh.EndWorld(*second.Value()));
    }

    CHECK(fresh.Close().IsOk());
}

// reload가 더하는 순환 묶음은 같은 순서 계산으로 등록한다(B 먼저). 남는 모듈의 의존 방향이
// 뒤집히면(표 앞 B가 표 뒤 A의 struct를 쓰게 됨) 순서 바뀜으로 거부하고 앞 revision을 둔다.
TEST(ScriptWorld_ModuleGroupReloadOrder) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* x = fixture.split.Named("X");
    REQUIRE(fixture.session.AddModule(*x, fixture.reason));
    REQUIRE(fixture.Open(1));
    const sparks::BytecodeModule* group[2] = {};
    fixture.Group(fixture.mutual, group);
    const sparks::BytecodeModule* added[3] = {x, group[0], group[1]};
    REQUIRE(fixture.session.RequestReload(Span<const sparks::BytecodeModule* const>(added, 3),
                                          sparks::VmReloadExecutions::Cancel));
    if (!fixture.session.ApplyPendingReload()) {
        FailWith("reload", fixture.session.LastReload().reason);
    }

    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime->ModuleCount() == 3);
    CHECK(PathIs(runtime->ModuleAt(1), "B"));
    CHECK(PathIs(runtime->ModuleAt(2), "A"));
    CHECK(runtime->ClassCount() == 3);
    CHECK(fixture.HeroRuns());

    const sparks::BytecodeModule* flipped[2] = {};
    fixture.Group(fixture.plain, flipped);
    const sparks::BytecodeModule* next[3] = {x, flipped[0], flipped[1]};
    REQUIRE(fixture.session.RequestReload(Span<const sparks::BytecodeModule* const>(next, 3),
                                          sparks::VmReloadExecutions::Cancel));
    CHECK(fixture.session.ApplyPendingReload().Error() == ErrorCode::Unsupported);
    CHECK(fixture.session.LastReload().reason.Contains(
        "the type dependency order of Sparks modules changed"));
    CHECK(fixture.session.LastReload().reason.Contains("restart the script session"));
    CHECK(PathIs(runtime->ModuleAt(1), "B"));
    CHECK(fixture.HeroRuns());
}

} // namespace script_world_module_group_tests_file
