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
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 실행 중 더한 component의 reload 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.54절
// c5c-D1·D3·D5): native Actor에 더한 Sparks component의 클래스 기반이 바뀌면 소유 Actor는 그대로
// 두고 component만 같은 Actor·같은 자리에 새로 만든다(UE ReplaceObjectHelper). 소유 Sparks Actor가
// 재생성되면 실행 중 component는 새 Actor에 다시 생긴다(32.62절 c5c3 — 값·부착·참조·부분 수).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_runtime_component_regeneration_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// 첫 revision: Counter는 실행 중 더하는 Sparks component, Rig은 Sparks Actor, Watcher가 참조한다.
constexpr StringView ProgramV1 = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// Counter의 기반만 바꾼다(Counter 객체만 재생성 집합에 든다).
constexpr StringView ProgramRebase = R"(open class CounterBase : ScriptableComponent {
    var Level: int = 3;
}

class Counter : CounterBase {
    var Value: int = 1;
}

class Rig : Actor {
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// Rig의 기반만 바꾼다(Rig만 집합 뿌리 — 실행 중 component는 그 부분이다).
constexpr StringView ProgramRig = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

open class RigBase : Actor {
    var Mark: int = 2;
}

class Rig : RigBase {
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// Counter와 Rig의 기반을 함께 바꾼다(Rig과 그 실행 중 Counter가 같이 집합에 든다).
constexpr StringView ProgramBoth = R"(open class CounterBase : ScriptableComponent {
    var Level: int = 3;
}

class Counter : CounterBase {
    var Value: int = 1;
}

open class RigBase : Actor {
    var Mark: int = 2;
}

class Rig : RigBase {
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// clang-format off
#define ROCKS_RUNTIME_ENTRY(kind, name, id)                                                        \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
#define ROCKS_RUNTIME_COMMON                                                                       \
    ROCKS_RUNTIME_ENTRY("type", "Counter", "00000000000000000000000000000e01") ","                 \
    ROCKS_RUNTIME_ENTRY("type", "Rig", "00000000000000000000000000000e02") ","                     \
    ROCKS_RUNTIME_ENTRY("type", "Watcher", "00000000000000000000000000000e03") ","                 \
    ROCKS_RUNTIME_ENTRY("field", "Counter.Value", "00000000000000000000000000000e11") ","          \
    ROCKS_RUNTIME_ENTRY("field", "Rig.Hits", "00000000000000000000000000000e12") ","               \
    ROCKS_RUNTIME_ENTRY("field", "Watcher.Target", "00000000000000000000000000000e13")
#define ROCKS_RUNTIME_COUNTER_BASE                                                                 \
    "," ROCKS_RUNTIME_ENTRY("type", "CounterBase", "00000000000000000000000000000e04") ","         \
    ROCKS_RUNTIME_ENTRY("field", "CounterBase.Level", "00000000000000000000000000000e14")
#define ROCKS_RUNTIME_RIG_BASE                                                                     \
    "," ROCKS_RUNTIME_ENTRY("type", "RigBase", "00000000000000000000000000000e05") ","             \
    ROCKS_RUNTIME_ENTRY("field", "RigBase.Mark", "00000000000000000000000000000e15")

constexpr StringView ManifestV1 = "{ \"schema\": 1, \"entries\": [" ROCKS_RUNTIME_COMMON "] }";
constexpr StringView ManifestRebase =
    "{ \"schema\": 1, \"entries\": [" ROCKS_RUNTIME_COMMON ROCKS_RUNTIME_COUNTER_BASE "] }";
constexpr StringView ManifestRig =
    "{ \"schema\": 1, \"entries\": [" ROCKS_RUNTIME_COMMON ROCKS_RUNTIME_RIG_BASE "] }";
constexpr StringView ManifestBoth = "{ \"schema\": 1, \"entries\": [" ROCKS_RUNTIME_COMMON
    ROCKS_RUNTIME_COUNTER_BASE ROCKS_RUNTIME_RIG_BASE "] }";
// clang-format on

#undef ROCKS_RUNTIME_RIG_BASE
#undef ROCKS_RUNTIME_COUNTER_BASE
#undef ROCKS_RUNTIME_COMMON
#undef ROCKS_RUNTIME_ENTRY

constexpr TypeId CounterType{0, 0xe01};
constexpr TypeId RigType{0, 0xe02};
constexpr TypeId WatcherType{0, 0xe03};
constexpr Guid ValueId{0, 0xe11};
constexpr Guid HitsId{0, 0xe12};
constexpr Guid TargetId{0, 0xe13};
constexpr Guid LevelId{0, 0xe14};
constexpr Guid MarkId{0, 0xe15};
// Counter 앞뒤의 엔진 component 사이 자리다(Head 0, Counter 1, Tail 2).
constexpr usize CounterPosition = 1;

enum class Revision : uint32 {
    Rebase,
    Rig,
    Both,
    Count
};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(첫 revision과 바꾼 revision 셋)·session·World 하나다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          rebase(allocator), rig(allocator), both(allocator), session(allocator),
          reason(allocator) {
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

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", ManifestV1);
        revisions[static_cast<uint32>(Revision::Rebase)] =
            rebase.Build(schema.View(), ProgramRebase, "Main.spark", ManifestRebase);
        revisions[static_cast<uint32>(Revision::Rig)] =
            rig.Build(schema.View(), ProgramRig, "Main.spark", ManifestRig);
        revisions[static_cast<uint32>(Revision::Both)] =
            both.Build(schema.View(), ProgramBoth, "Main.spark", ManifestBoth);
        Compiled* const compilers[] = {&rebase, &rig, &both};
        if (v1 == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        for (uint32 at = 0; at < static_cast<uint32>(Revision::Count); ++at) {
            if (revisions[at] == nullptr) {
                return FailWith("compile", compilers[at]->FirstDiagnostic());
            }
        }

        return session.AddModule(*v1, reason) || FailWith("module", reason.View());
    }

    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "RuntimeComponentRegeneration";
        desc.context = {0x52434d50ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return (world->Initialize() && world->BeginPlay()) || FailWith("world", "start");
    }

    bool Tick() noexcept {
        return static_cast<bool>(world->Tick(Frame)) || FailWith("world", "tick");
    }

    bool Request(Revision revision) noexcept {
        const sparks::BytecodeModule* const program[] = {revisions[static_cast<uint32>(revision)]};
        return static_cast<bool>(
                   session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
               FailWith("reload", "request");
    }

    int64 Int(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "int");
    }

    ObjectHandle Ref(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.reference : ObjectHandle{};
    }

    bool WriteRef(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "reference");
    }

    // actor의 component 목록 position 자리 항목이다(없으면 null).
    ObjectHandle ComponentAt(ObjectHandle actor, usize position) noexcept {
        auto found = world->With<Actor>(actor, [position](Actor& owner) noexcept {
            const Span<const ObjectHandle> list = owner.Components();
            return position < list.Size() ? list[position] : ObjectHandle{};
        });
        return found ? found.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled rebase;
    Compiled rig;
    Compiled both;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* revisions[static_cast<uint32>(Revision::Count)] = {};
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

// host Actor에 Head·Counter·Tail을 차례로 더하고 Counter Value 42·꺼짐, Watcher Target = Counter다.
struct Scene {
    ObjectHandle host;
    ObjectHandle head;
    ObjectHandle counter;
    ObjectHandle tail;
    ObjectHandle watcher;
    // Head의 component 목록 자리다(앞은 host가 이미 가진 component — Sparks Actor의 기본 root).
    usize first = 0;
};

bool Populate(Fixture& fixture, ObjectHandle host, Scene& scene) noexcept {
    World& world = *fixture.world;
    scene.host = host;
    auto present =
        world.With<Actor>(host, [](Actor& actor) noexcept { return actor.Components().Size(); });
    if (!present) {
        return FailWith("populate", "host");
    }

    scene.first = present.Value();
    auto head = world.AddComponent<SceneComponent>(host);
    auto counter = world.AddComponent(host, CounterType);
    auto tail = world.AddComponent<SceneComponent>(host);
    auto watcher = world.SpawnActor(WatcherType);
    if (!head || !counter || !tail || !watcher) {
        return FailWith("populate", "add");
    }

    scene.head = head.Value();
    scene.counter = counter.Value();
    scene.tail = tail.Value();
    scene.watcher = watcher.Value();
    if (fixture.ComponentAt(host, scene.first + CounterPosition) != scene.counter) {
        return FailWith("populate", "position");
    }

    return fixture.WriteInt(scene.counter, ValueId, 42) &&
           fixture.WriteRef(scene.watcher, TargetId, scene.counter) &&
           static_cast<bool>(world.With<Component>(
               scene.counter,
               [](Component& component) noexcept { return component.SetEnabled(false); })) &&
           fixture.Tick();
}

} // namespace

// native Actor에 더한 Sparks component의 기반 변경: Actor는 그대로, component만 같은 자리에 새로
// 생긴다 — Sparks 값·꺼짐이 옮고 새 기반 필드는 기본값, 다른 Actor의 참조는 새 component로 간다.
TEST(ScriptWorld_RegenerationReplacesRuntimeComponentAlone) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto host = fixture.world->SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(host);
    Scene scene;
    REQUIRE(Populate(fixture, host.Value(), scene));

    REQUIRE(fixture.Request(Revision::Rebase));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 0);
    CHECK(result.report.regenerationValues.moved == 1);
    // 기준과 다른 엔진 필드는 꺼짐 하나다.
    CHECK(result.report.regenerationFields == 1);
    CHECK(result.report.regenerationFieldsDropped == 0);
    CHECK(result.report.regenerationFieldsLost == 0);
    CHECK(!logs.Contains("was lost while it was regenerated"));

    const ObjectHandle counter = fixture.ComponentAt(scene.host, CounterPosition);
    REQUIRE(!counter.IsNull());
    CHECK(counter != scene.counter);
    CHECK(fixture.ComponentAt(scene.host, 0) == scene.head);
    CHECK(fixture.ComponentAt(scene.host, 2) == scene.tail);
    CHECK(!fixture.world->GetComponentState(scene.counter));
    CHECK(fixture.Int(counter, ValueId) == 42);
    CHECK(fixture.Int(counter, LevelId) == 3);
    CHECK(fixture.Ref(scene.watcher, TargetId) == counter);
    auto enabled = fixture.world->With<Component>(
        counter, [](Component& component) noexcept { return component.IsEnabled(); });
    CHECK(enabled && !enabled.Value());

    // 새 component는 다음 Tick에도 살아 있고 값을 지킨다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.ComponentAt(scene.host, CounterPosition) == counter);
    CHECK(fixture.Int(counter, ValueId) == 42);
}

// 같은 Actor의 실행 중 Counter 둘을 함께 재생성해도 원래 순서·값이다(만드는 순서와 무관 —
// 자리는 아직 만들지 않은 앞 component 수만큼 줄여 넘긴다).
TEST(ScriptWorld_RegenerationKeepsRuntimeComponentOrder) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto host = fixture.world->SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(host);
    Scene scene;
    REQUIRE(Populate(fixture, host.Value(), scene));
    auto second = fixture.world->AddComponent(scene.host, CounterType);
    REQUIRE(second);
    REQUIRE(fixture.WriteInt(second.Value(), ValueId, 7));

    REQUIRE(fixture.Request(Revision::Rebase));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 2);
    CHECK(result.report.regenerationLost == 0);
    // [Head, Counter, Tail, Second] 그대로다.
    const ObjectHandle counter = fixture.ComponentAt(scene.host, CounterPosition);
    const ObjectHandle later = fixture.ComponentAt(scene.host, 3);
    REQUIRE(!counter.IsNull() && !later.IsNull());
    CHECK(fixture.ComponentAt(scene.host, 0) == scene.head);
    CHECK(fixture.ComponentAt(scene.host, 2) == scene.tail);
    CHECK(counter != scene.counter);
    CHECK(later != second.Value());
    CHECK(fixture.Int(counter, ValueId) == 42);
    CHECK(fixture.Int(later, ValueId) == 7);
    CHECK(fixture.Int(later, LevelId) == 3);
}

// Sparks Actor Rig에 실행 중 더한 Head·Counter·Tail(Head에 부착)과 Rig을 세운다.
struct RigScene {
    Scene scene;
    Guid entity{};
};

bool PopulateRig(Fixture& fixture, RigScene& rig) noexcept {
    auto spawned = fixture.world->SpawnActor(RigType);
    if (!spawned || !fixture.WriteInt(spawned.Value(), HitsId, 4)) {
        return FailWith("spawn", "rig");
    }

    rig.entity = fixture.world->GetEntityId(spawned.Value());
    if (!Populate(fixture, spawned.Value(), rig.scene)) {
        return false;
    }

    const ObjectHandle head = rig.scene.head;
    return static_cast<bool>(fixture.world->With<SceneComponent>(
               rig.scene.tail,
               [head](SceneComponent& scene) noexcept { return scene.AttachTo(head); })) ||
           FailWith("attach", "tail");
}

ObjectHandle ParentOf(Fixture& fixture, ObjectHandle component) noexcept {
    auto parent = fixture.world->With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

// 새 Rig에 실행 중 component가 옛 순서로 다시 생기고 값·꺼짐·부착·참조가 옮는다.
void CheckCarried(Fixture& fixture, const RigScene& rig, ObjectHandle fresh) noexcept {
    CHECK(fresh != rig.scene.host);
    const usize first = rig.scene.first;
    const ObjectHandle head = fixture.ComponentAt(fresh, first);
    const ObjectHandle counter = fixture.ComponentAt(fresh, first + CounterPosition);
    const ObjectHandle tail = fixture.ComponentAt(fresh, first + 2);
    REQUIRE(!head.IsNull() && !counter.IsNull() && !tail.IsNull());
    CHECK(head != rig.scene.head);
    CHECK(counter != rig.scene.counter);
    CHECK(tail != rig.scene.tail);
    CHECK(ParentOf(fixture, tail) == head);
    CHECK(fixture.Int(counter, ValueId) == 42);
    CHECK(fixture.Int(fresh, HitsId) == 4);
    CHECK(fixture.Int(fresh, MarkId) == 2);
    CHECK(fixture.Ref(rig.scene.watcher, TargetId) == counter);
    auto enabled = fixture.world->With<Component>(
        counter, [](Component& component) noexcept { return component.IsEnabled(); });
    CHECK(enabled && !enabled.Value());
    CHECK(!fixture.world->GetComponentState(rig.scene.counter));
}

// Rig 기반 변경: 실행 중 Head·Counter·Tail이 새 Rig에 순서대로 다시 생긴다(부분 4 — 기본 root
// 포함).
TEST(ScriptWorld_RegenerationCarriesRuntimeComponents) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    RigScene rig;
    REQUIRE(PopulateRig(fixture, rig));
    // native Actor가 Rig을 owner로 가리킨다(반사 밖 handle — 32.63절 c5d).
    auto follower = fixture.world->SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(follower);
    const ObjectHandle owner = rig.scene.host;
    REQUIRE(fixture.world->With<Actor>(follower.Value(), [owner](Actor& actor) noexcept {
        return actor.SetOwner(owner).IsOk() && actor.SetInstigator(owner).IsOk();
    }));

    REQUIRE(fixture.Request(Revision::Rig));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 4);
    CHECK(result.report.regenerationDroppedParts == 0);
    CHECK(!logs.Contains("could not be made again"));
    CHECK(!logs.Contains("Native handles"));
    const ObjectHandle fresh = fixture.world->FindActorByEntityId(rig.entity);
    REQUIRE(!fresh.IsNull());
    CheckCarried(fixture, rig, fresh);
    auto followed = fixture.world->With<Actor>(follower.Value(), [fresh](Actor& actor) noexcept {
        return actor.Owner() == fresh && actor.Instigator() == fresh;
    });
    CHECK(followed && followed.Value());

    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(fixture.ComponentAt(fresh, rig.scene.first + CounterPosition), ValueId) ==
          42);
}

// Rig과 그 실행 중 Counter가 함께 바뀌어도 Counter는 Rig의 부분이다(단독 뿌리에서 옮긴다): 새
// Counter는 새 기반 필드 기본값이다.
TEST(ScriptWorld_RegenerationCarriesChangedRuntimeComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    RigScene rig;
    REQUIRE(PopulateRig(fixture, rig));

    REQUIRE(fixture.Request(Revision::Both));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 4);
    CHECK(!logs.Contains("listed for regeneration on its own"));
    const ObjectHandle fresh = fixture.world->FindActorByEntityId(rig.entity);
    REQUIRE(!fresh.IsNull());
    CheckCarried(fixture, rig, fresh);
    CHECK(fixture.Int(fixture.ComponentAt(fresh, rig.scene.first + CounterPosition), LevelId) == 3);
    REQUIRE(fixture.Tick());
}

} // namespace script_world_runtime_component_regeneration_tests_file
