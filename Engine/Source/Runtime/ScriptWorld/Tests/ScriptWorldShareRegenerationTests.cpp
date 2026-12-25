#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// 공유 요청의 R3 재생성 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.44절 EI6c4c). 한
// TypeRegistry 위의 두 World가 같은 모듈을 쓰고(main이 lead, side가 합류) 공유 객체의 reload가
// runtime 사슬로 돈다: 기반 변경은 두 World의 Actor를 모두 같은 Entity의 새 Actor로 바꾸고, 안쪽
// runtime이 거부하면 바깥 runtime이 이미 끝낸 Actor를 옛 revision으로 다시 만든다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_share_regeneration_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// 첫 revision: Walker는 Actor에서 바로 나온다. Gone은 다음 revision이 지운다(거부 시험). 종료
// hook(Disable)은 다음 revision이 바꾸는 struct Pace 값을 자기 필드에 쓴다(31장 32.66절 c5e-D1 —
// 값 타입 새 revision이 등록된 동안의 종료 hook과 거부 되돌리기).
constexpr StringView ProgramV1 = R"(struct Pace {
    var Step: int = 1;
}

// Walker가 소유하는 Sparks component다(공유 사슬의 부분 재생성·되돌리기 — 32.71절).
class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Walker : Actor {
    let Gear = Counter();
    var Steps: int = 0;
    var Last = Pace();
    on Tick() {
        Steps += 1;
    }
    on Disable() {
        Last = Pace(Step: Steps + 10);
    }
}

class Gone : Actor {
    var Mark: int = 0;
}
)";

// Walker의 기반을 새 Sparks 클래스 Base로 바꾸고 Gone을 지우고 Pace에 필드를 더한 revision이다(R3
// — 재생성, 값 타입 새 revision).
constexpr StringView ProgramRebase = R"(struct Pace {
    var Step: int = 1;
    var Gait: int = 2;
}

open class Base : Actor {
    var Level: int = 7;
}

class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Walker : Base {
    let Gear = Counter();
    var Steps: int = 0;
    var Last = Pace();
    on Tick() {
        Steps += 1;
    }
    on Disable() {
        Last = Pace(Step: Steps + 10);
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pace", "id": "00000000000000000000000000000f04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pace.Step", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Last", "id": "00000000000000000000000000000f15", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gone", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gone.Mark", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000f05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Value", "id": "00000000000000000000000000000f17", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Walker.Gear", "id": "00000000000000000000000000000f18", "aliases": [], "retired": false }
] })json";

constexpr StringView RebaseManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pace", "id": "00000000000000000000000000000f04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pace.Step", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pace.Gait", "id": "00000000000000000000000000000f16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Last", "id": "00000000000000000000000000000f15", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000f05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Value", "id": "00000000000000000000000000000f17", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Walker.Gear", "id": "00000000000000000000000000000f18", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xf01};
constexpr TypeId GoneType{0, 0xf02};
constexpr TypeId PaceType{0, 0xf04};
constexpr Guid StepsId{0, 0xf11};
constexpr Guid LevelId{0, 0xf13};
constexpr Guid StepId{0, 0xf14};
constexpr Guid LastId{0, 0xf15};
constexpr Guid GaitId{0, 0xf16};
constexpr Guid ValueId{0, 0xf17};
constexpr Guid GearId{0, 0xf18};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// World 하나와 그 session이다.
struct Place {
    explicit Place(Allocator& allocator, ScriptTypeShare* share) noexcept
        : session(allocator, share) {
    }

    ScriptSession session;
    UniquePtr<World> world;
};

// 타입·공유 객체·컴파일(두 revision)과 두 자리다. 소멸은 World Shutdown → EndWorld → World 소멸 →
// session Close → 공유 객체 → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), share(allocator, types), schema(allocator),
          first(allocator), rebase(allocator), main(allocator, &share), side(allocator, &share),
          reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        End(main);
        End(side);
        CHECK(share.RuntimeCount() == 0);
        CHECK(modules.Unregister().IsOk());
    }

    void End(Place& place) noexcept {
        if (place.world) {
            CHECK(place.world->Shutdown().IsOk());
            if (place.session.BoundWorld() == place.world.Get()) {
                CHECK(place.session.EndWorld(*place.world).IsOk());
            }

            place.world.Reset();
        }

        CHECK(place.session.Close().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", Manifest);
        rebased = rebase.Build(schema.View(), ProgramRebase, "Main.spark", RebaseManifest);
        if (v1 == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        if (rebased == nullptr) {
            return FailWith("compile", rebase.FirstDiagnostic());
        }

        return (main.session.AddModule(*v1, reason) && side.session.AddModule(*v1, reason)) ||
               FailWith("module", reason.View());
    }

    bool Open(Place& place, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "ShareRegeneration";
        desc.context = {0x53524547ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &place.session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        place.world = Move(created.Value());
        return (place.world->Initialize() && place.world->BeginPlay()) ||
               FailWith("world", "start");
    }

    bool Tick(Place& place) noexcept {
        return static_cast<bool>(place.world->Tick(Frame)) || FailWith("world", "tick");
    }

    Result<ScriptReloadReport> Rebase() noexcept {
        const sparks::BytecodeModule* const program[] = {rebased};
        reason.Clear();
        return share.ReloadModules(program, sparks::VmReloadExecutions::Cancel, reason);
    }

    // object의 Last.Step이다(없으면 -1).
    int64 LastStep(Place& place, ObjectHandle object) noexcept {
        FieldValue value(allocator);
        const PathStep steps[] = {PathStep{LastId}, PathStep{StepId}};
        auto read = PathRead(place.world->Objects(), place.world->Access(), object,
                             PropertyPath{Span<const PathStep>(steps, 2)}, value);
        return read ? value.signedInteger : -1;
    }

    // owner의 선언 subobject 가운데 id 항목이다(없으면 null).
    ObjectHandle Declared(Place& place, ObjectHandle owner, Guid id) noexcept {
        DeclaredSubobjectValue parts[MaxClassSubobjects];
        auto read =
            place.world->Objects().ReadDeclaredSubobjects(place.world->Access(), owner, parts);
        for (usize index = 0; read && index < read.Value(); ++index) {
            if (parts[index].id == id) {
                return parts[index].object;
            }
        }

        return ObjectHandle{};
    }

    bool WriteInt(Place& place, ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(place.world->Objects(), place.world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "int");
    }

    int64 Int(Place& place, ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(place.world->Objects(), place.world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    ScriptTypeShare share;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled rebase;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* rebased = nullptr;
    Place main;
    Place side;
    StringBuilder<256> reason;
    bool prepared = false;
};

} // namespace

// 공유 요청의 기반 변경이 두 World의 Walker를 모두 같은 Entity의 새 Actor로 바꾼다: 쓴 Steps는
// 그대로, 새 기반 필드는 기본값, 보고는 두 runtime의 합이다. 다음 tick이 이어진다.
TEST(ScriptWorld_ShareRegenerationRebasesBothWorlds) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Open(fixture.side, 2));
    REQUIRE(fixture.share.RuntimeCount() == 2);
    World& mainWorld = *fixture.main.world;
    World& sideWorld = *fixture.side.world;
    auto mainWalker = mainWorld.SpawnActor(WalkerType);
    auto sideWalker = sideWorld.SpawnActor(WalkerType);
    REQUIRE(mainWalker && sideWalker);
    const Guid mainEntity = mainWorld.GetEntityId(mainWalker.Value());
    const Guid sideEntity = sideWorld.GetEntityId(sideWalker.Value());
    const ObjectHandle mainGear = fixture.Declared(fixture.main, mainWalker.Value(), GearId);
    REQUIRE(!mainGear.IsNull());
    REQUIRE(fixture.WriteInt(fixture.main, mainGear, ValueId, 42));
    REQUIRE(fixture.Tick(fixture.main));
    REQUIRE(fixture.Tick(fixture.main));
    REQUIRE(fixture.Tick(fixture.side));

    auto applied = fixture.Rebase();
    REQUIRE(applied);
    CHECK(applied.Value().regenerated == 2);
    CHECK(applied.Value().regenerationLost == 0);
    // 쓴 필드: 두 Walker Steps, main Gear Value. 소유 component(Gear와 기본 root)는 두 World에서
    // 짝이다(32.71절).
    CHECK(applied.Value().regenerationValues.moved == 3);
    CHECK(applied.Value().regeneratedParts == 4);

    const ObjectHandle mainFresh = mainWorld.FindActorByEntityId(mainEntity);
    const ObjectHandle sideFresh = sideWorld.FindActorByEntityId(sideEntity);
    REQUIRE(!mainFresh.IsNull() && !sideFresh.IsNull());
    CHECK(mainFresh != mainWalker.Value());
    CHECK(sideFresh != sideWalker.Value());
    CHECK(fixture.Int(fixture.main, mainFresh, StepsId) == 2);
    CHECK(fixture.Int(fixture.side, sideFresh, StepsId) == 1);
    CHECK(fixture.Int(fixture.main, mainFresh, LevelId) == 7);
    CHECK(fixture.Int(fixture.side, sideFresh, LevelId) == 7);
    const ObjectHandle freshGear = fixture.Declared(fixture.main, mainFresh, GearId);
    REQUIRE(!freshGear.IsNull());
    CHECK(freshGear != mainGear);
    CHECK(fixture.Int(fixture.main, freshGear, ValueId) == 42);
    CHECK(fixture.Int(fixture.side, fixture.Declared(fixture.side, sideFresh, GearId), ValueId) ==
          1);

    REQUIRE(fixture.Tick(fixture.main));
    REQUIRE(fixture.Tick(fixture.side));
    CHECK(fixture.Int(fixture.main, mainFresh, StepsId) == 3);
    CHECK(fixture.Int(fixture.side, sideFresh, StepsId) == 2);
    CHECK(!logs.Contains("was lost while it was regenerated"));

    // 등록 runtime(main)이 먼저 떠나도 side World에서 끝낸 옛 Actor가 쥔 옛 revision 기록은 공유
    // 객체가 이어 쥐고(c4c-D5), 마지막 runtime은 넘겨받은 기반·파생 등록을 파생부터 푼다(c4c-D6).
    fixture.End(fixture.main);
    fixture.End(fixture.side);
    CHECK(fixture.share.ClassCount() == 0);
    CHECK(fixture.types.Acquire(WalkerType).Error() == ErrorCode::NotFound);
}

// 바깥 runtime(main)이 Walker를 끝낸 뒤 안쪽 runtime(side)이 거부하면(지울 Gone의 객체가 있다) 모든
// runtime이 옛 revision으로 남고, main의 Walker는 옛 revision으로 같은 Entity에 다시 만들어진다(쓴
// 값 유지, Warning 로그). 두 World 모두 계속 돈다.
TEST(ScriptWorld_ShareRegenerationRollsBackWhenInnerRefuses) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Open(fixture.side, 2));
    World& mainWorld = *fixture.main.world;
    World& sideWorld = *fixture.side.world;
    auto walker = mainWorld.SpawnActor(WalkerType);
    auto gone = sideWorld.SpawnActor(GoneType);
    REQUIRE(walker && gone);
    const Guid entity = mainWorld.GetEntityId(walker.Value());
    const ObjectHandle gear = fixture.Declared(fixture.main, walker.Value(), GearId);
    REQUIRE(!gear.IsNull());
    REQUIRE(fixture.WriteInt(fixture.main, gear, ValueId, 42));
    REQUIRE(fixture.Tick(fixture.main));

    auto applied = fixture.Rebase();
    REQUIRE(!applied);
    CHECK(applied.Error() == ErrorCode::Unsupported);
    CHECK(fixture.reason.View().Find("has instances", StringComparison::CaseSensitive) !=
          StringView::NotFound);
    CHECK(logs.Contains("1 were made again with the previous revision and 0 were lost"));

    const ObjectHandle again = mainWorld.FindActorByEntityId(entity);
    REQUIRE(!again.IsNull());
    CHECK(again != walker.Value());
    CHECK(fixture.Int(fixture.main, again, StepsId) == 1);
    CHECK(fixture.Int(fixture.main, again, LevelId) == -1); // 옛 revision — Base 필드가 없다
    CHECK(fixture.types.Acquire(GoneType).IsOk());
    // 종료 hook이 쓴 Last는 캡처 뒤라 옮기지 않는다 — 다시 만든 Walker는 캡처 값(기본 1)이다.
    CHECK(fixture.LastStep(fixture.main, again) == 1);
    // 소유 component도 옛 revision으로 다시 만들어 값을 잇는다(부분 있는 되돌리기 — 32.71절).
    const ObjectHandle gearAgain = fixture.Declared(fixture.main, again, GearId);
    REQUIRE(!gearAgain.IsNull());
    CHECK(gearAgain != gear);
    CHECK(fixture.Int(fixture.main, gearAgain, ValueId) == 42);
    // 값 타입도 옛 revision이다 — Pace에 Gait가 없다(32.66절 c5e1 되돌리기).
    auto pace = fixture.types.AcquireValueType(PaceType, TypeKind::Struct);
    REQUIRE(pace);
    CHECK(pace.Value().FieldIndex(StepId) != TypeLease::NoField);
    CHECK(pace.Value().FieldIndex(GaitId) == TypeLease::NoField);

    REQUIRE(fixture.Tick(fixture.main));
    REQUIRE(fixture.Tick(fixture.side));
    CHECK(fixture.Int(fixture.main, again, StepsId) == 2);
}

} // namespace script_world_share_regeneration_tests_file
