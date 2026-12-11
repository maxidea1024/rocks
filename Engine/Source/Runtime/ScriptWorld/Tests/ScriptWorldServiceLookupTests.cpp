#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorld/WorldService.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// `World.Service<T>()` 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.7절 f2c-D6): generic
// 엔진 함수 ScriptWorldContext::Service가 타입 인자 TypeId를 첫 ClassRef 인자로 받아 그 World의
// instance를 돌려준다. service·Actor가 받고, 만들기 전 service를 찾으면 null 금지 결과의 계약
// 위반으로 생성이 실패하며, ClassRef 첫 매개변수가 없는 엔진 함수에 타입 인자를 단 schema는 링크가
// 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_service_lookup_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ], "functions": [
  { "name": "Service", "id": @{ScriptWorldContext:Service}, "typeParameters": [ { "name": "T", "constraint": "WorldService" } ], "returns": "T", "pure": true } ] }
] })";

// service는 모듈 안 클래스 순으로 만든다(19.5절 f2b-D3). Tally의 Awake는 앞서 만든 Score를 찾아
// 쓰고, Coin(Actor)은 Start에서 같은 instance를 고친다(다른 객체의 필드는 읽기만 하므로 Score의
// 함수로 더한다). Early의 Awake는 뒤에 만들 Score를 찾는다(null — 계약 위반).
constexpr StringView Program = R"(class Early : WorldService {
    var Seen: int = 0;

    on Awake() {
        Seen = World.Service<Score>().Total;
    }
}

class Score : WorldService {
    var Total: int = 0;

    fn Add(amount: int) {
        Total = Total + amount;
    }
}

class Tally : WorldService {
    var Seen: int = 0;

    on Awake() {
        World.Service<Score>().Add(5);
        Seen = World.Service<Score>().Total;
    }
}

class Coin : Actor {
    var Seen: int = 0;

    on Start() {
        let score = World.Service<Score>();
        score.Add(10);
        Seen = score.Total;
    }
}
)";

constexpr TypeId ScoreType{0, 0xA01};
constexpr TypeId TallyType{0, 0xA02};
constexpr TypeId CoinType{0, 0xA03};
constexpr Guid ScoreTotalId{0, 0xA11};
constexpr Guid TallySeenId{0, 0xA21};
constexpr Guid CoinSeenId{0, 0xA31};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Score", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Tally", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Coin", "id": "00000000000000000000000000000a03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Early", "id": "00000000000000000000000000000a04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Total", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Tally.Seen", "id": "00000000000000000000000000000a21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Coin.Seen", "id": "00000000000000000000000000000a31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Early.Seen", "id": "00000000000000000000000000000a41", "aliases": [], "retired": false }
] })json";

constexpr StringView ScoreAndTally =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Score", "Main.Tally"] })";
constexpr StringView EarlyAndScore =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Early", "Main.Score"] })";

// Actor의 엔진 함수 RequestDestroy(매개변수 없음)를 generic `Pick<T>`로 잘못 적은 schema다.
constexpr StringView PickSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Pick", "id": @{Actor:RequestDestroy}, "typeParameters": [ { "name": "T", "constraint": "WorldService" } ] } ] },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView PickProgram = R"(class Score : WorldService {
    var Total: int = 0;
}

class Picker : Actor {
    on Start() {
        Pick<Score>();
    }
}
)";

constexpr StringView PickManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Score", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Picker", "id": "00000000000000000000000000000a05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Total", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false }
] })json";

constexpr StringView ScoreOnly =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Score"] })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 소유 순서(계약)를 따른다: Shutdown → EndWorld →
// World 소멸 → session → 타입.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 컴파일해 session에 더한다(거짓이면 원인은 reason 또는 실패 기록).
    bool Prepare(StringView schemaText, StringView program, StringView manifest,
                 StringView package) noexcept {
        if (!RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "ScriptWorld types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), schemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest, package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason).IsOk();
    }

    bool Make() noexcept {
        WorldDesc desc;
        desc.name = "ServiceLookup";
        desc.context = {0x534c4b50ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return true;
    }

    ScriptWorldSubsystem& Subsystem() noexcept {
        return *world->GetSubsystem<ScriptWorldSubsystem>();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    // 문맥 객체의 C++ Service(type)다(닿지 못하면 실패 기록 뒤 null).
    ObjectHandle Lookup(TypeId type) noexcept {
        auto borrowed =
            world->Objects().Resolve<ScriptWorldContext>(world->Access(), Subsystem().Context());
        auto pointer = borrowed ? borrowed.Value().Get()
                                : Result<ScriptWorldContext*>::Failure(borrowed.Error());
        if (!pointer) {
            FailWith("context", ErrorCodeName(pointer.Error()));
            return ObjectHandle{};
        }

        return pointer.Value()->Service(ClassRef<WorldService>(type)).Handle();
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
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
};

} // namespace

// service와 Actor가 `World.Service<T>()`로 그 World의 같은 instance를 받는다(f2c-D5): Tally의
// Awake는 앞서 만든 Score를, Coin의 Start는 BeginPlay 뒤 같은 Score를 고친다. C++ Service는 정확한
// 클래스만 찾고(기반 클래스·모르는 클래스는 null), EndPlay 뒤에는 비었다.
TEST(ScriptWorldServices_LookupByType) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare(SchemaText, Program, Manifest, ScoreAndTally));
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ScriptWorldSubsystem& subsystem = fixture.Subsystem();
    REQUIRE(subsystem.ServiceCount() == 2);
    const ObjectHandle score = subsystem.Service(0);
    const ObjectHandle tally = subsystem.Service(1);
    CHECK(fixture.Lookup(ScoreType) == score);
    CHECK(fixture.Lookup(TallyType) == tally);
    CHECK(fixture.Lookup(TypeIdOf<WorldService>()).IsNull());
    CHECK(fixture.Lookup(CoinType).IsNull());
    CHECK(fixture.IntIs(score, ScoreTotalId, 5));
    CHECK(fixture.IntIs(tally, TallySeenId, 5));

    REQUIRE(world.BeginPlay());
    auto coin = world.SpawnActorDeferred(CoinType);
    REQUIRE(coin);
    REQUIRE(world.FinishSpawning(coin.Value()));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(score, ScoreTotalId, 15));
    CHECK(fixture.IntIs(coin.Value(), CoinSeenId, 15));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);

    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(fixture.Lookup(ScoreType).IsNull());
    CHECK(!logs.Contains("returned null"));
}

// 만들기 전 service(f2c-D5): 먼저 만드는 Early의 Awake가 뒤의 Score를 찾으면 null 금지 결과가
// null이라 계약 위반이다(원인 Error — f2c-D4). 그 Awake fault로 World 초기화가 실패한다.
TEST(ScriptWorldServices_LookupBeforeCreatedFaults) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare(SchemaText, Program, Manifest, EarlyAndScore));
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    CHECK(world.Initialize().Error() == ErrorCode::DependencyFailed);
    CHECK(logs.Contains("'World.Service<Score>' returned null, but the script expects a value"));
    CHECK(logs.Contains("its Awake hook faulted"));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 1);
    CHECK(fixture.session.Runtime()->Session().AttachedCount() == 0);
}

// 타입 인자는 C++ 첫 ClassRef 매개변수로 넣는다(f2c-D3): 그런 매개변수가 없는 엔진 함수에 타입
// 매개변수를 단 schema는 모듈 링크(World 초기화의 session 묶기)가 거부한다.
TEST(ScriptWorldServices_TypeArgumentNeedsClassRef) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare(PickSchemaText, PickProgram, PickManifest, ScoreOnly));
    REQUIRE(fixture.Make());
    CHECK(!fixture.world->Initialize());
    CHECK(logs.Contains("Pick<Score>"));
    CHECK(logs.Contains("a type argument needs a ClassRef first parameter"));
}

} // namespace script_world_service_lookup_tests_file
