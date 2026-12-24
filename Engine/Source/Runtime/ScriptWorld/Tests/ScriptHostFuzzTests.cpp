#include <ReflectionTestFixtures/ScriptEventFixture.generated.h>
#include <ReflectionTestFixtures/ScriptExposureFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptPhysicsSystem.generated.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/ScriptableComponent.generated.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorld/TraceHit.generated.h>
#include <SparksTestHost/Tests/SparksFuzzSupport.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// 외부 bytecode가 실제 엔진 host를 무너뜨리지 못하는지의 fuzz Gate다(Docs/Design/
// SparksRelease.ko.md 7.8절). 엔진 클래스를 잇고 엔진 함수(Spawn·컴포넌트 추가·물리 질의)·엔진
// 이벤트·대기·저장 필드를 쓰는 모듈을 바꿔, World를 열고 몇 프레임 돌린 뒤 다시 바꾼 모듈로
// reload하고 닫는다. 거부나 fault는 괜찮고, assert·메모리 접근 오류(시험 실행 파일이 죽는다)·닫지
// 못하는 World·남은 등록과 버퍼는 실패다. 규칙마다의 단위 시험은 `SparksVmHostile_*`이고, 언어
// 전체의 같은 시험은 가짜 host를 쓰는 `SparksFuzz_*`다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using namespace rocks::test::sparks_fuzz;
using reflection_fixture::BeaconMood;
using reflection_fixture::EventBeacon;
using reflection_fixture::ScriptExposurePair;
namespace script_host_fuzz_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
constexpr StringView CaseName = "Host";
// 원점 상자의 반폭(cm)이다(질의가 맞는다).
constexpr double BoxHalf = 10.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "PrimitiveComponent", "id": @{PrimitiveComponent}, "kind": "object", "base": "Component" },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "AddComponent", "id": "00000000535741430000004144444301", "parameters": [ { "name": "type", "type": "Class<Component>" } ], "returns": "Result<Component>", "effects": [ "spawn" ] } ] },
{ "name": "CollisionChannel", "id": @{CollisionChannel}, "kind": "enum", "cases": [ "WorldStatic", "WorldDynamic", "Pawn", "Visibility", "Camera" ] },
{ "name": "HitResult", "id": @{HitResult}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Distance", "id": @{HitResult.distance}, "type": "float64", "access": "read" },
  { "name": "ImpactPoint", "id": @{HitResult.impactPoint}, "type": "vec3", "access": "read" } ] },
{ "name": "TraceHit", "id": @{TraceHit}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Hit", "id": @{TraceHit.hit}, "type": "HitResult", "access": "read" },
  { "name": "HitActor", "id": @{TraceHit.actor}, "type": "Actor?", "access": "read" },
  { "name": "HitComponent", "id": @{TraceHit.component}, "type": "PrimitiveComponent?", "access": "read" } ] },
{ "name": "PhysicsSystem", "id": @{ScriptPhysicsSystem}, "kind": "object", "functions": [
  { "name": "Raycast", "id": @{ScriptPhysicsSystem:Raycast}, "parameters": [ { "name": "from", "type": "vec3" }, { "name": "to", "type": "vec3" }, { "name": "channel", "type": "CollisionChannel" } ], "returns": "TraceHit?", "pure": true },
  { "name": "OverlapSphere", "id": @{ScriptPhysicsSystem:OverlapSphere}, "parameters": [ { "name": "center", "type": "vec3" }, { "name": "radius", "type": "float64" }, { "name": "channel", "type": "CollisionChannel" }, { "name": "max", "type": "int32" } ], "returns": "Array<Actor>", "pure": true } ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "fields": [
  { "name": "Physics", "computed": true, "getter": @{ScriptWorldContext:Physics}, "type": "PhysicsSystem", "access": "read" } ], "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "parameters": [ { "name": "type", "type": "Class<Actor>" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] },
{ "name": "BeaconMood", "id": @{BeaconMood}, "kind": "enum", "cases": ["Calm", "Alert"] },
{ "name": "Pair", "id": @{ScriptExposurePair}, "kind": "struct", "fields": [
  { "name": "Fixed", "id": @{ScriptExposurePair.fixed}, "type": "int32", "access": "read" },
  { "name": "Open", "id": @{ScriptExposurePair.open}, "type": "int32", "access": "readWrite" } ] },
{ "name": "EventBeacon", "id": @{EventBeacon}, "kind": "object", "events": [
  { "name": "Scored", "id": @{EventBeacon.scored}, "parameters": [ { "name": "amount", "type": "int32" } ] },
  { "name": "Tagged", "id": @{EventBeacon.tagged}, "parameters": [ { "name": "label", "type": "string" }, { "name": "mood", "type": "BeaconMood" } ] },
  { "name": "Linked", "id": @{EventBeacon.linked}, "parameters": [ { "name": "other", "type": "EventBeacon?" } ] },
  { "name": "Paired", "id": @{EventBeacon.paired}, "parameters": [ { "name": "pair", "type": "Pair" } ] },
  { "name": "Moved", "id": @{EventBeacon.moved}, "parameters": [ { "name": "where", "type": "vec3" } ] },
  { "name": "Noted", "id": @{EventBeacon.noted}, "parameters": [ { "name": "note", "type": "string?" } ] } ] }
] })";

constexpr StringView Program = R"(struct Reading {
    var Where: vec3 = vec3(0.0, 0.0, 0.0);
    var Count: int32 = 0;
}

class Gauge : ScriptableComponent {
    @save var Value: int = 1;
    var Trail: Array<vec3>;

    on Awake() {
        Value = 10;
    }

    on Enable() {
        Value += 1;
    }

    on Tick(dt: float) {
        Trail.Add(vec3(dt, Time.Delta, 1.0));
        if (Trail.Count > 3) {
            Trail.RemoveAt(0);
        }
    }

    fn Raise(by: int): int {
        Value += by;
        return Value;
    }
}

open class Crate : Actor {
    @save var Value: int = 1;
    @edit var Label: string = "crate";

    on Awake() {
        Value = 10;
    }

    open fn Weight(): float {
        return 1.5;
    }
}

class HeavyCrate : Crate {
    let Meter = Gauge();

    override fn Weight(): float {
        return 20.0;
    }
}

class Prober : Actor {
    @save var CrateKind: Class<Actor>? = null;
    var GaugeKind: Class<Component>? = null;
    var Source: EventBeacon?;
    var Target: Actor?;
    var Made: Array<Actor>;
    var Names: Map<string, int>;
    var Readings: Array<Reading>;
    var Frames: int = 0;
    var Total: int = 0;
    var Heavy: float = 0.0;
    var Seen: int = 0;
    var Mood: BeaconMood = BeaconMood.Calm;
    let Own = Gauge();

    on Start() {
        SpawnCrates();
    }

    on Tick(_: float) {
        Frames += 1;
        Probe();
        Names["frame {Frames}"] = Frames;
        if (Frames % 2 == 0) {
            Names.Clear();
        }

        Total += Own.Raise(Frames);
        for (spawned in Made) {
            if (let crate = spawned as? Crate) {
                Heavy += crate.Weight();
            }
        }
    }

    @restart
    on Source.Scored(amount: int32) {
        Total += int(amount);
        await Watch();
    }

    on Source.Tagged(label: string, feeling: BeaconMood) {
        Mood = feeling;
        if (label == "hi") {
            Seen += 1;
        }
    }

    on Source.Linked(other: EventBeacon?) {
        if (other == null) {
            Seen += 1;
        }
    }

    on Source.Paired(pair: Pair) {
        Seen += int(pair.Fixed + pair.Open);
    }

    on Source.Moved(where: vec3) {
        Readings.Add(Reading(Where: where, Count: 1));
    }

    on Source.Noted(note: string?) {
        if (let text = note) {
            Seen += text.Length;
        }
    }

    fn SpawnCrates() {
        if (let kind = CrateKind) {
            for (step in 0..<3) {
                let result = World.SpawnActor(kind, Transform(Location: vec3(100.0 * float(step), 0.0, 0.0)));
                if (let actor = result.Value) {
                    Made.Add(actor);
                } else if (result.Error == Error.SpawnFailed) {
                    Seen -= 1;
                }
            }
        }

        if (let kind = GaugeKind) {
            let added = AddComponent(kind);
            if (let gauge = added.Value as? Gauge) {
                Total += gauge.Raise(2);
            }
        }
    }

    async fn Watch() {
        while (Frames < 4) {
            await NextTick();
            Total += 1;
        }
    }

    fn Probe() {
        if (let found = World.Physics.Raycast(vec3(-1000.0, 0.0, 0.0), vec3(1000.0, 0.0, 0.0), CollisionChannel.Visibility)) {
            Readings.Add(Reading(Where: found.Hit.ImpactPoint, Count: int32(Readings.Count)));
            if (found.HitActor == Target) {
                Total += 1;
            }
        }

        let near = World.Physics.OverlapSphere(vec3(0.0, 0.0, 0.0), 60.0, CollisionChannel.Visibility, 8);
        for (actor in near) {
            if (actor == Target) {
                Total += 1;
            }
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Reading", "id": "00000000000000000000000000003101", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reading.Where", "id": "00000000000000000000000000003201", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reading.Count", "id": "00000000000000000000000000003202", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gauge", "id": "00000000000000000000000000003102", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gauge.Value", "id": "00000000000000000000000000003203", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gauge.Trail", "id": "00000000000000000000000000003204", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Crate", "id": "00000000000000000000000000003103", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Crate.Value", "id": "00000000000000000000000000003205", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Crate.Label", "id": "00000000000000000000000000003206", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.HeavyCrate", "id": "00000000000000000000000000003104", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.HeavyCrate.Meter", "id": "00000000000000000000000000003207", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Prober", "id": "00000000000000000000000000003105", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.CrateKind", "id": "00000000000000000000000000003208", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.GaugeKind", "id": "00000000000000000000000000003209", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Source", "id": "0000000000000000000000000000320a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Target", "id": "0000000000000000000000000000320b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Made", "id": "0000000000000000000000000000320c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Names", "id": "0000000000000000000000000000320d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Readings", "id": "0000000000000000000000000000320e", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Frames", "id": "0000000000000000000000000000320f", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Total", "id": "00000000000000000000000000003210", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Heavy", "id": "00000000000000000000000000003211", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Seen", "id": "00000000000000000000000000003212", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Prober.Mood", "id": "00000000000000000000000000003213", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Prober.Own", "id": "00000000000000000000000000003214", "aliases": [], "retired": false }
] })json";

constexpr TypeId GaugeType{0, 0x3102};
constexpr TypeId HeavyCrateType{0, 0x3104};
constexpr TypeId ProberType{0, 0x3105};
constexpr Guid CrateKindId{0, 0x3208};
constexpr Guid GaugeKindId{0, 0x3209};
constexpr Guid SourceId{0, 0x320a};
constexpr Guid TargetId{0, 0x320b};

const WorldSubsystemType WithPhysics[] = {ScriptWorldSubsystem::Type(),
                                          PhysicsWorldSubsystem::Type()};

// 바꾸지 않은 모듈의 `.sparkc` byte다. 컴파일러와 schema는 여기서만 쓴다.
bool CompileFile(TypeRegistry& types, Array<uint8>& file) noexcept {
    SystemAllocator allocator;
    StringBuilder<8192> schema(allocator);
    const NamedTypeId named[] = {{"CollisionChannel", TypeIdOf<CollisionChannel>()},
                                 {"BeaconMood", GeneratedType<BeaconMood>::Id()}};
    if (!ExpandSchema(types, named, SchemaText, schema)) {
        return FailWith("schema", schema.View());
    }

    Compiled compiled(allocator);
    const sparks::BytecodeModule* module =
        compiled.Build(schema.View(), Program, "Main.spark", Manifest);
    if (module == nullptr) {
        return FailWith("compile", compiled.FirstDiagnostic());
    }

    return sparks::WriteBytecodeFile(*module, file).IsOk();
}

// 한 회의 World다. 스크립트 쪽(session·모듈)은 큰 할당을 거부하는 allocator를 쓴다.
struct HostRound {
    HostRound(TypeRegistry& registry, FuzzAllocator& scripts) noexcept
        : types(registry), session(scripts), reason(scripts) {
    }

    // 묶인 World를 닫는다. 어떤 모듈이든 닫을 수 있어야 한다.
    ~HostRound() {
        beacon = RootRef<EventBeacon>();
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }
    }

    // World를 열고 준비한다. 거부는 거짓이다(바꾼 모듈이면 시험 실패가 아니다).
    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "HostFuzz";
        desc.context = {0x48465a5aull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = WithPhysics;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(engine, engine, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return false;
        }

        auto made =
            world->Objects().NewObject<EventBeacon>(world->Access(), TypeIdOf<EventBeacon>());
        auto spawned = world->SpawnActor<Actor>();
        if (!made || !spawned) {
            return false;
        }

        beacon = Move(made.Value());
        target = spawned.Value();
        auto box = world->AddComponent<BoxComponent>(target);
        return box && world->With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
            return value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        });
    }

    // Prober를 만들고 필드를 준다. 바꾼 모듈에는 그 클래스나 필드가 없을 수 있다.
    void SpawnProber() noexcept {
        auto made = world->SpawnActorDeferred(ProberType);
        if (!made) {
            return;
        }

        prober = made.Value();
        WriteClass(CrateKindId, HeavyCrateType);
        WriteClass(GaugeKindId, GaugeType);
        WriteRef(SourceId, beacon.Handle());
        WriteRef(TargetId, target);
        static_cast<void>(world->FinishSpawning(prober));
    }

    void WriteClass(Guid id, TypeId type) noexcept {
        FieldValue value(engine);
        value.kind = ValueKind::ClassReference;
        value.guid = type;
        Write(id, value);
    }

    void WriteRef(Guid id, ObjectHandle object) noexcept {
        FieldValue value(engine);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = object;
        Write(id, value);
    }

    void Write(Guid id, const FieldValue& value) noexcept {
        const PathStep step{id};
        static_cast<void>(PathWrite(world->Objects(), world->Access(), prober,
                                    PropertyPath{Span<const PathStep>(&step, 1)}, value));
    }

    // 엔진 이벤트를 모두 한 번씩 낸다.
    void Broadcast() noexcept {
        auto borrow =
            world->Objects().ResolveForWrite<EventBeacon>(world->Access(), beacon.Handle());
        auto object = borrow ? borrow.Value().Get() : Result<EventBeacon*>::Failure(borrow.Error());
        String text(engine);
        if (!object || !text.TryAssign("hi")) {
            return;
        }

        EventBeacon& source = *object.Value();
        const ObjectAccessContext access = world->Access();
        const EventContext context{world->Objects(), access, beacon.Handle()};
        Optional<String> note;
        source.scored.Broadcast(context, 3);
        source.tagged.Broadcast(context, text, BeaconMood::Alert);
        source.linked.Broadcast(context, WeakObjectRef<EventBeacon>(beacon.Handle()));
        source.paired.Broadcast(context, ScriptExposurePair());
        source.moved.Broadcast(context, Vec3d{1.5, 0.25, -2.0});
        source.noted.Broadcast(context, note);
    }

    void Ticks(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            static_cast<void>(world->Tick(Frame));
        }
    }

    SystemAllocator engine;
    TypeRegistry& types;
    ScriptSession session;
    StringBuilder<512> reason;
    UniquePtr<World> world;
    RootRef<EventBeacon> beacon;
    ObjectHandle target;
    ObjectHandle prober;
};

// 한 회다: first로 열고 돌리다가 second로 reload한다. 읽지 못한 모듈은 null이다(그 단계를
// 건너뛴다). 돌린 World가 있으면 참이다.
bool RunRound(TypeRegistry& types, FuzzAllocator& scripts, const sparks::BytecodeModule* first,
              const sparks::BytecodeModule* second) noexcept {
    HostRound round(types, scripts);
    if (first == nullptr || !round.session.AddModule(*first, round.reason) || !round.Open()) {
        return false;
    }

    round.SpawnProber();
    round.Ticks(2);
    round.Broadcast();
    round.Ticks(2);
    if (second != nullptr) {
        const sparks::BytecodeModule* const program[] = {second};
        static_cast<void>(round.session.RequestReload(program, sparks::VmReloadExecutions::Cancel));
        round.Ticks(1);
    }

    round.Broadcast();
    round.Ticks(2);
    static_cast<void>(round.world->DestroyActor(round.prober));
    round.Ticks(1);
    return true;
}

} // namespace

// 세 회에 하나씩 처음 모듈만, reload할 모듈만, 둘 다 바꾼다. 회수와 씨앗은 FuzzOptions의 환경
// 변수로 바꾼다(`ROCKS_SPARKS_FUZZ_ONLY`의 사례 이름은 `Host`다).
TEST(ScriptHostFuzz_MutatedModulesNeverBreakTheEngine) {
    Logs logs;
    SystemAllocator engine;
    TypeRegistry types(engine);
    ModuleRegistration modules(types, engine);
    REQUIRE(RegisterWorldTypes(modules) && RegisterScriptWorldTypes(modules) &&
            generated::ReflectionTestFixtures::RegisterModuleTypes(modules));
    const uint32 registered = types.Stats().registeredTypes;
    FuzzAllocator scripts;
    {
        FuzzOptions options(scripts);
        REQUIRE(options.Read(scripts, 60));
        Array<uint8> file(scripts);
        REQUIRE(CompileFile(types, file));
        {
            // 바꾸지 않은 모듈은 경고 없이 끝까지 돈다(시험 장면의 확인).
            sparks::BytecodeModule plain(scripts);
            sparks::BytecodeModule again(scripts);
            sparks::BytecodeRejection rejection;
            REQUIRE(sparks::ReadBytecodeFile(file.View(), plain, rejection));
            REQUIRE(sparks::ReadBytecodeFile(file.View(), again, rejection));
            CHECK(RunRound(types, scripts, &plain, &again));
            CHECK(!logs.Contains("fault") && logs.Errors() == 0);
        }

        BytecodeMutator mutator(scripts, options.seed);
        uint32 opened = 0;
        uint32 rounds = 0;
        for (uint32 round = 0; round < options.rounds; ++round) {
            if (!options.Runs(CaseName, round)) {
                continue;
            }

            ++rounds;
            mutator.Begin(CaseName, round);
            sparks::BytecodeModule first(scripts);
            sparks::BytecodeModule second(scripts);
            sparks::BytecodeModule* const read[] = {&first, &second};
            const sparks::BytecodeModule* use[] = {nullptr, nullptr};
            for (uint32 at = 0; at < 2; ++at) {
                Array<uint8> bytes(scripts);
                if (round % 3 == 2 || round % 3 == at) {
                    REQUIRE(mutator.Mutate(file.View(), bytes));
                } else {
                    REQUIRE(bytes.TryAppend(file.View()));
                }

                sparks::BytecodeRejection rejection;
                if (sparks::ReadBytecodeFile(bytes.View(), *read[at], rejection)) {
                    use[at] = read[at];
                }
            }

            opened += RunRound(types, scripts, use[0], use[1]) ? 1 : 0;
            // 닫은 뒤에는 스크립트 타입 등록이 남지 않는다.
            if (types.Stats().registeredTypes != registered) {
                printf("fuzz: round %u left registered types\n", round);
                CHECK(types.Stats().registeredTypes == registered);
                break;
            }
        }

        // 대부분이 거부되면 엔진을 시험하지 못한다.
        if (!options.IsSingle()) {
            CHECK(opened * 4 > rounds);
        }

        printf("fuzz: %u rounds, %u worlds\n", rounds, opened);
    }
    CHECK(scripts.refused == 0);
    CHECK(scripts.system.Stats().liveAllocations == 0);
    CHECK(modules.Unregister().IsOk());
}

} // namespace script_host_fuzz_tests_file
