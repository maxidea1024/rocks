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
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorld/TraceHit.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// 장면 질의 시험이다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D6 — EI5i2·EI5i3): Sparks
// `World.Physics.Raycast`가 물리 장면이 있는 World의 상자를 맞혀
// `TraceHit`(Hit·HitActor·HitComponent)을 돌려주고, 빗나가거나 응답이 Ignore면 null이다.
// `World.Physics.OverlapSphere`는 겹친 Actor를 중복 없이 처음 나온 순서로 max개까지 준다(31.4절
// i3-D5). 물리 장면이 없는 World는 경고 없이 null·빈 배열이다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_query_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 질의 line의 x 끝(cm)과 빗나가는 line의 y(cm — 상자 반폭보다 멀다)다.
constexpr double TraceReach = 1000.0;
constexpr double MissOffset = 500.0;
// 상자 반폭(cm)이다(원점 상자 — line은 x = -BoxHalf에서 맞는다).
constexpr double BoxHalf = 10.0;
// 거리 대조 허용 오차(cm — Jolt float m 좌표)다.
constexpr double DistanceTolerance = 1.0e-3;
// 충돌 profile 표 없는 World의 상자 하나가 내는 경고 수다(CollisionProfileMissing).
constexpr uint32 BoxProfileWarnings = 1;
// fixture 상자 수다(Target의 원점 상자·옆 상자, Other의 상자).
constexpr uint32 FixtureBoxes = 3;
// 옆 상자들의 y 자리(cm — x축 line은 닿지 않고 OverlapRadius 구는 닿는다)다.
constexpr double SideOffset = 40.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "PrimitiveComponent", "id": @{PrimitiveComponent}, "kind": "object", "base": "Component" },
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
  { "name": "Physics", "computed": true, "getter": @{ScriptWorldContext:Physics}, "type": "PhysicsSystem", "access": "read" } ] }
] })";

// Seer가 Tick마다 x축 line(Mode 1이면 y = MissOffset)으로 질의하고 결과를 센다. Mode 2부터는
// 원점 구 겹침이다(3: max 1, 4: 먼 구, 5: 반경 0, 6: max 0, 7: 원점 상자만 닿는 작은 구).
constexpr StringView Program = R"(class Seer : Actor {
    var Mode: int = 0;
    var Hits: int = 0;
    var Misses: int = 0;
    var ActorHits: int = 0;
    var ComponentHits: int = 0;
    var Distance: float = 0.0;
    var ImpactX: float = 0.0;
    var Target: Actor?;
    var TargetBox: PrimitiveComponent?;
    var Overlaps: int = 0;
    var FirstIsTarget: int = 0;

    on Tick() {
        if (Mode >= 2) {
            Overlap();
        } else {
            Trace();
        }
    }

    fn Overlap() {
        var center = vec3(0.0, 0.0, 0.0);
        var radius = 60.0;
        var max: int32 = 8;
        if (Mode == 3) {
            max = 1;
        }

        if (Mode == 4) {
            center = vec3(5000.0, 0.0, 0.0);
        }

        if (Mode == 5) {
            radius = 0.0;
        }

        if (Mode == 6) {
            max = 0;
        }

        if (Mode == 7) {
            radius = 5.0;
        }

        let found = World.Physics.OverlapSphere(center, radius, CollisionChannel.Visibility, max);
        Overlaps = found.AliveCount();
        if (let first = found[0]) {
            if (first == Target) {
                FirstIsTarget += 1;
            }
        }
    }

    fn Trace() {
        var y = 0.0;
        if (Mode == 1) {
            y = 500.0;
        }

        if (let found = World.Physics.Raycast(vec3(-1000.0, y, 0.0), vec3(1000.0, y, 0.0), CollisionChannel.Visibility)) {
            Hits += 1;
            Distance = found.Hit.Distance;
            ImpactX = found.Hit.ImpactPoint.X;
            if (found.HitActor == Target) {
                ActorHits += 1;
            }

            if (found.HitComponent == TargetBox) {
                ComponentHits += 1;
            }
        } else {
            Misses += 1;
        }
    }
}
)";

constexpr TypeId SeerType{0, 0xa01};
constexpr Guid ModeId{0, 0xa11};
constexpr Guid HitsId{0, 0xa12};
constexpr Guid MissesId{0, 0xa13};
constexpr Guid ActorHitsId{0, 0xa14};
constexpr Guid ComponentHitsId{0, 0xa15};
constexpr Guid DistanceId{0, 0xa16};
constexpr Guid ImpactXId{0, 0xa17};
constexpr Guid TargetId{0, 0xa18};
constexpr Guid TargetBoxId{0, 0xa19};
constexpr Guid OverlapsId{0, 0xa1a};
constexpr Guid FirstIsTargetId{0, 0xa1b};
// Seer의 겹침 질의 반경(cm)이다(옆 상자까지 닿는다).
constexpr double OverlapRadius = 60.0;

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Seer", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Mode", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Hits", "id": "00000000000000000000000000000a12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Misses", "id": "00000000000000000000000000000a13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.ActorHits", "id": "00000000000000000000000000000a14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.ComponentHits", "id": "00000000000000000000000000000a15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Distance", "id": "00000000000000000000000000000a16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.ImpactX", "id": "00000000000000000000000000000a17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Target", "id": "00000000000000000000000000000a18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.TargetBox", "id": "00000000000000000000000000000a19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.Overlaps", "id": "00000000000000000000000000000a1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seer.FirstIsTarget", "id": "00000000000000000000000000000a1b", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType WithPhysics[] = {ScriptWorldSubsystem::Type(),
                                          PhysicsWorldSubsystem::Type()};
const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session·World 한 벌이다: Seer, 원점 상자(반폭 BoxHalf)와 y = SideOffset 상자를 가진
// Target, y = -SideOffset 상자를 가진 Other. physics가 거짓이면 물리 장면이 없는 World다. 소멸은
// Shutdown → EndWorld → World 소멸 → 타입 순이다.
struct Fixture {
    explicit Fixture(bool physics) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare(physics);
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

    bool Prepare(bool physics) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {{"CollisionChannel", TypeIdOf<CollisionChannel>()}};
        if (!ExpandSchema(types, Span<const NamedTypeId>(named, 1), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "ScriptQuery";
        desc.context = {0x53515259ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = physics ? Span<const WorldSubsystemType>(WithPhysics)
                                  : Span<const WorldSubsystemType>(ScriptOnly);
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        auto madeTarget = world->SpawnActor<Actor>();
        if (!madeTarget) {
            return FailWith("spawn", "target");
        }

        target = madeTarget.Value();
        auto madeBox = world->AddComponent<BoxComponent>(target);
        if (!madeBox) {
            return FailWith("spawn", "box");
        }

        box = madeBox.Value();
        if (!Size(box)) {
            return false;
        }

        // 같은 Actor의 둘째 상자와 다른 Actor의 상자(겹침 중복 없음·순서 시험 — x축 line 밖).
        auto madeSide = world->AddComponent<BoxComponent>(target);
        auto madeOther = world->SpawnActor<Actor>();
        if (!madeSide || !madeOther) {
            return FailWith("spawn", "side boxes");
        }

        other = madeOther.Value();
        auto madeOtherBox = world->AddComponent<BoxComponent>(other);
        if (!madeOtherBox || !Size(madeSide.Value()) || !Size(madeOtherBox.Value()) ||
            !Place(madeSide.Value(), SideOffset) || !Place(madeOtherBox.Value(), -SideOffset)) {
            return FailWith("spawn", "side box shape");
        }

        auto madeSeer = world->SpawnActorDeferred(SeerType);
        if (!madeSeer) {
            return FailWith("spawn", "seer");
        }

        seer = madeSeer.Value();
        if (!WriteRef(TargetId, target) || !WriteRef(TargetBoxId, box) ||
            !world->FinishSpawning(seer)) {
            return FailWith("spawn", "seer fields");
        }

        return true;
    }

    bool Size(ObjectHandle shape) noexcept {
        auto sized = world->With<BoxComponent>(shape, [](BoxComponent& value) noexcept {
            return value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        });
        return sized ? true : FailWith("box", "extent");
    }

    bool Place(ObjectHandle shape, double y) noexcept {
        auto placed = world->With<SceneComponent>(shape, [y](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(0.0, y, 0.0));
        });
        return placed ? true : FailWith("box", "location");
    }

    bool WriteRef(Guid id, ObjectHandle value) noexcept {
        FieldValue written(allocator);
        written.kind = ValueKind::WeakObjectReference;
        written.reference = value;
        return Write(id, written);
    }

    bool WriteInt(Guid id, int64 value) noexcept {
        FieldValue written(allocator);
        written.kind = ValueKind::Int64;
        written.signedInteger = value;
        return Write(id, written);
    }

    bool Write(Guid id, const FieldValue& value) noexcept {
        const PathStep step{id};
        if (auto written = PathWrite(world->Objects(), world->Access(), seer,
                                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !written) {
            return FailWith("write", ErrorCodeName(written.Error()));
        }

        return true;
    }

    bool Read(Guid id, FieldValue& value) noexcept {
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), seer,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return true;
    }

    bool IntIs(Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        if (!Read(id, value)) {
            return false;
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "%lld != %lld",
                     static_cast<long long>(value.signedInteger), static_cast<long long>(expected));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    bool NearIs(Guid id, double expected) noexcept {
        FieldValue value(allocator);
        if (!Read(id, value)) {
            return false;
        }

        const double difference = value.float64 - expected;
        if (difference > DistanceTolerance || difference < -DistanceTolerance) {
            char text[96];
            snprintf(text, sizeof(text), "%f != %f", value.float64, expected);
            return FailWith("value", StringView(text));
        }

        return true;
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<4096> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<512> reason;
    UniquePtr<World> world;
    ObjectHandle target;
    ObjectHandle other;
    ObjectHandle box;
    ObjectHandle seer;
    bool prepared = false;
};

} // namespace

// 상자를 맞힌 질의는 엔진 LineTraceFirst와 같은 거리·접점, 맞은 Actor·컴포넌트를 준다. 빗나간
// line과 Visibility를 Ignore하는 상자는 null이다.
TEST(ScriptWorldQuery_RaycastHitsAndMisses) {
    Logs logs;
    Fixture fixture(true);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Tick());

    HitResult expected;
    REQUIRE(LineTraceFirst(
        *fixture.world, Vec3d(-TraceReach, 0.0, 0.0), Vec3d(TraceReach, 0.0, 0.0),
        QueryFilter::ByChannel(CollisionChannel::Visibility), QueryParams{}, expected));
    CHECK(expected.actor == fixture.target);
    CHECK(fixture.IntIs(HitsId, 1));
    CHECK(fixture.IntIs(MissesId, 0));
    CHECK(fixture.IntIs(ActorHitsId, 1));
    CHECK(fixture.IntIs(ComponentHitsId, 1));
    CHECK(fixture.NearIs(DistanceId, expected.distance));
    CHECK(fixture.NearIs(ImpactXId, expected.impactPoint.x));
    CHECK(fixture.NearIs(ImpactXId, -BoxHalf));

    // 빗나간 line.
    CHECK(!LineTraceTest(*fixture.world, Vec3d(-TraceReach, MissOffset, 0.0),
                         Vec3d(TraceReach, MissOffset, 0.0),
                         QueryFilter::ByChannel(CollisionChannel::Visibility), QueryParams{}));
    REQUIRE(fixture.WriteInt(ModeId, 1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(HitsId, 1));
    CHECK(fixture.IntIs(MissesId, 1));

    // Visibility를 Ignore하는 상자는 막지 않는다.
    REQUIRE(fixture.WriteInt(ModeId, 0));
    auto ignored = fixture.world->With<BoxComponent>(fixture.box, [](BoxComponent& shape) noexcept {
        return shape.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                   CollisionResponse::Ignore);
    });
    REQUIRE(ignored);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(HitsId, 1));
    CHECK(fixture.IntIs(MissesId, 2));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == BoxProfileWarnings * FixtureBoxes);
}

// 겹침 질의는 엔진 OverlapAll의 소유 Actor를 중복 없이 처음 나온 순서로 준다: 세 상자(Target에
// 둘)는 Actor 둘이고, max 1은 앞 하나, 먼 구와 작은 구는 0개·1개다. 반경 0과 max 0은 빈 배열과
// Warning 한 줄씩이다.
TEST(ScriptWorldQuery_OverlapSphereCollectsActors) {
    Logs logs;
    Fixture fixture(true);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Tick());

    Array<OverlapResult> expected(fixture.allocator);
    auto all = OverlapAll(
        *fixture.world, Vec3d(0.0, 0.0, 0.0), Quatd(), CollisionShape::Sphere(OverlapRadius),
        QueryFilter::ByChannel(CollisionChannel::Visibility), QueryParams{}, expected);
    REQUIRE(all);
    REQUIRE(expected.Size() == FixtureBoxes);
    const int64 firstIsTarget = expected[0].actor == fixture.target ? 1 : 0;

    REQUIRE(fixture.WriteInt(ModeId, 2));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 2));
    CHECK(fixture.IntIs(FirstIsTargetId, firstIsTarget));

    REQUIRE(fixture.WriteInt(ModeId, 3));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 1));
    CHECK(fixture.IntIs(FirstIsTargetId, firstIsTarget * 2));

    REQUIRE(fixture.WriteInt(ModeId, 4));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 0));

    REQUIRE(fixture.WriteInt(ModeId, 7));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 1));
    CHECK(fixture.IntIs(FirstIsTargetId, firstIsTarget * 2 + 1));
    CHECK(logs.Warnings() == BoxProfileWarnings * FixtureBoxes);

    REQUIRE(fixture.WriteInt(ModeId, 5));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 0));
    CHECK(logs.Warnings() == BoxProfileWarnings * FixtureBoxes + 1);
    REQUIRE(fixture.WriteInt(ModeId, 6));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 0));
    CHECK(logs.Warnings() == BoxProfileWarnings * FixtureBoxes + 2);
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
}

// 물리 장면이 없는 World의 질의는 질의 경고 없이 null·빈 배열이다(엔진 규칙 — 경고는 상자의
// profile 없음뿐).
TEST(ScriptWorldQuery_NoPhysicsSceneFindsNothing) {
    Logs logs;
    Fixture fixture(false);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(HitsId, 0));
    CHECK(fixture.IntIs(MissesId, 1));
    REQUIRE(fixture.WriteInt(ModeId, 2));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(OverlapsId, 0));
    CHECK(fixture.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == BoxProfileWarnings * FixtureBoxes);
}

} // namespace script_world_query_tests_file
