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
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Random stream 시험이다(SL 6.3절): instance마다 stream 하나를 모든 실행이 이어 쓰고, seed는 World
// seed와 객체의 안정 key에서 온다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_random_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Start가 떼어 낸 실행은 두 프레임을 기다린 뒤 다시 뽑는다. 그 사이 Tick이 같은 instance의
// stream에서 뽑는다.
constexpr StringView Program = R"(class Dice : Actor {
    var Awoken = 0;
    var Started = 0;
    var Before = 0;
    var After = 0;
    var Between = 0;

    on Awake() {
        Awoken = Random.Int(1, 1000000000);
    }

    on Start() {
        Started = Random.Int(1, 1000000000);
        Launch(Later());
    }

    async fn Later() {
        Before = Random.Int(1, 1000000000);
        await NextTick();
        await NextTick();
        After = Random.Int(1, 1000000000);
    }

    on Tick() {
        if (Between == 0) {
            Between = Random.Int(1, 1000000000);
        }
    }

    fn Draw(): int {
        return Random.Int(1, 1000000000);
    }
}

class Asker : Actor {
    var Target: Dice?;
    var First = 0;
    var Second = 0;

    on Tick() {
        if (First != 0) {
            return;
        }

        if (let other = Target) {
            First = other.Draw();
        } else {
            First = Random.Int(1, 1000000000);
        }

        Second = Random.Int(1, 1000000000);
    }
}
)";

constexpr TypeId DiceType{0, 0xA01};
constexpr Guid FieldIds[] = {{0, 0xA11}, {0, 0xA12}, {0, 0xA13}, {0, 0xA14}, {0, 0xA15}};
constexpr uint32 FieldCount = 5;
constexpr TypeId AskerType{0, 0xA02};
constexpr Guid TargetId{0, 0xA21};
constexpr Guid DrawnIds[] = {{0, 0xA22}, {0, 0xA23}};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Dice", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dice.Awoken", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dice.Started", "id": "00000000000000000000000000000a12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dice.Before", "id": "00000000000000000000000000000a13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dice.After", "id": "00000000000000000000000000000a14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dice.Between", "id": "00000000000000000000000000000a15", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Asker", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Asker.Target", "id": "00000000000000000000000000000a21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Asker.First", "id": "00000000000000000000000000000a22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Asker.Second", "id": "00000000000000000000000000000a23", "aliases": [], "retired": false }
] })json";

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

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

    // 컴파일해 session에 더하고 World를 만들어 시작한다(거짓이면 원인 기록).
    bool Start(uint64 seed) noexcept {
        if (!RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "ScriptWorld types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "Random";
        desc.seed = seed;
        desc.context = {0x524e444dull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (auto initialized = world->Initialize(); !initialized) {
            return FailWith("initialize", ErrorCodeName(initialized.Error()));
        }

        if (auto began = world->BeginPlay(); !began) {
            return FailWith("begin play", ErrorCodeName(began.Error()));
        }

        return true;
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    ObjectHandle Spawn(TypeId type) noexcept {
        auto spawned = world->SpawnActor(type);
        if (!spawned) {
            FailWith("spawn", ErrorCodeName(spawned.Error()));
            return ObjectHandle{};
        }

        return spawned.Value();
    }

    // object의 참조 필드를 target으로 바꾼다.
    bool Point(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    usize Faults() noexcept {
        return session.Runtime()->Session().Faults().Size();
    }

    // 필드의 정수다(못 읽으면 원인을 남기고 -1).
    int64 Int(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            FailWith("read", ErrorCodeName(read.Error()));
            return -1;
        }

        return value.signedInteger;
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

// 한 instance의 hook과 정지했다 재개한 실행이 stream 하나를 이어 쓴다: 어느 두 번도 같은 자리에서
// 뽑지 않는다(hook마다 처음부터 다시 뽑거나, 정지 때 복사한 stream을 재개가 다시 쓰지 않는다).
// 같은 클래스의 두 객체는 다른 값을 뽑는다.
TEST(ScriptWorldRandom_InstanceContinuesOneStream) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start(11));
    const ObjectHandle dice[2] = {fixture.Spawn(DiceType), fixture.Spawn(DiceType)};
    REQUIRE(!dice[0].IsNull() && !dice[1].IsNull());
    for (uint32 frame = 0; frame < 5; ++frame) {
        REQUIRE(fixture.Tick());
    }

    CHECK(fixture.Faults() == 0);
    int64 values[2 * FieldCount] = {};
    for (uint32 at = 0; at < 2 * FieldCount; ++at) {
        values[at] = fixture.Int(dice[at / FieldCount], FieldIds[at % FieldCount]);
        CHECK(values[at] > 0);
        for (uint32 other = 0; other < at; ++other) {
            CHECK(values[at] != values[other]);
        }
    }
}

// 다른 객체의 함수를 불러도 실행을 시작한 instance의 stream에서 뽑는다(SD103). 불린 객체가 이미
// 몇 번 뽑았든 부른 쪽의 값은 같다.
TEST(ScriptWorldRandom_CallingAnotherObjectKeepsTheCallersStream) {
    Logs logs;
    constexpr uint32 RunCount = 2;
    int64 values[RunCount][2] = {};
    for (uint32 run = 0; run < RunCount; ++run) {
        Fixture fixture;
        REQUIRE(fixture.Start(11));
        const ObjectHandle asker = fixture.Spawn(AskerType);
        const ObjectHandle dice = fixture.Spawn(DiceType);
        REQUIRE(!asker.IsNull() && !dice.IsNull());
        // 첫 실행은 스스로 뽑고, 둘째 실행은 Dice의 함수로 뽑는다.
        REQUIRE(run == 0 || fixture.Point(asker, TargetId, dice));
        REQUIRE(fixture.Tick());
        REQUIRE(fixture.Tick());
        CHECK(fixture.Faults() == 0);
        for (uint32 at = 0; at < 2; ++at) {
            values[run][at] = fixture.Int(asker, DrawnIds[at]);
            CHECK(values[run][at] > 0);
        }
    }

    CHECK(values[0][0] != values[0][1]);
    CHECK(values[0][0] == values[1][0]);
    CHECK(values[0][1] == values[1][1]);
}

// 같은 World seed로 같은 실행을 되풀이하면 같은 값이고, 다른 seed면 다르다.
TEST(ScriptWorldRandom_WorldSeedRepeatsValues) {
    Logs logs;
    int64 values[3][FieldCount] = {};
    const uint64 seeds[3] = {11, 11, 12};
    for (uint32 run = 0; run < 3; ++run) {
        Fixture fixture;
        REQUIRE(fixture.Start(seeds[run]));
        const ObjectHandle dice = fixture.Spawn(DiceType);
        REQUIRE(!dice.IsNull());
        for (uint32 frame = 0; frame < 5; ++frame) {
            REQUIRE(fixture.Tick());
        }

        for (uint32 at = 0; at < FieldCount; ++at) {
            values[run][at] = fixture.Int(dice, FieldIds[at]);
        }
    }

    for (uint32 at = 0; at < FieldCount; ++at) {
        CHECK(values[0][at] == values[1][at]);
        CHECK(values[0][at] != values[2][at]);
    }
}

} // namespace script_world_random_tests_file
