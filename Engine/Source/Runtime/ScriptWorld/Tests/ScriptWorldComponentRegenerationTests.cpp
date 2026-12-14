#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/TypeSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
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

// 소유 component(`let` 선언 subobject)가 있는 Actor의 reload 시험이다(Docs/Design/ScriptRuntime/
// 28-EI6-Plan.ko.md 32.47절 EI6c5a): 구성이 같으면 제자리 R2, 구성이 바뀌면 Actor graph를 새로
// 만들어 같은 SubobjectGuid·타입 component를 짝 짓고(Sparks 값·다른 Actor 참조가 새 component로)
// 지운 component는 버린다. Sparks component 클래스의 기반 변경은 소유 Actor를 다시 만든다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_component_regeneration_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// 첫 revision: Rig이 Sparks component Gear를 소유한다.
constexpr StringView ProgramV1 = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Gear = Counter();
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// 구성은 그대로 두고 Rig에 필드를 더한다(제자리 R2).
constexpr StringView ProgramField = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Gear = Counter();
    var Hits: int = 0;
    var Extra: int = 5;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// 소유 component를 더한다(Sparks Spare, 엔진 Lamp — 배치 변경, 재생성).
constexpr StringView ProgramGrow = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Gear = Counter();
    let Spare = Counter();
    let Lamp = SceneComponent();
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// 소유 component Gear를 지운다(재생성, 버린 부분 1).
constexpr StringView ProgramShrink = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// Sparks component 클래스 Counter의 기반을 바꾼다(Rig은 그대로 — 소유 Actor가 다시 만들어진다).
constexpr StringView ProgramRebase = R"(open class CounterBase : ScriptableComponent {
    var Level: int = 3;
}

class Counter : CounterBase {
    var Value: int = 1;
}

class Rig : Actor {
    let Gear = Counter();
    var Hits: int = 0;
}

class Watcher : Actor {
    var Target: Component?;
}
)";

#define ROCKS_REGEN_ENTRY(kind, name, id)                                                          \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
#define ROCKS_REGEN_COMMON                                                                                                                 \
    ROCKS_REGEN_ENTRY("type", "Rig", "00000000000000000000000000000f01")                                                                   \
    "," ROCKS_REGEN_ENTRY("type", "Counter", "00000000000000000000000000000f02") "," ROCKS_REGEN_ENTRY(                                    \
        "type", "Watcher",                                                                                                                 \
        "00000000000000000000000000000f03") "," ROCKS_REGEN_ENTRY("field", "Rig.Hits",                                                     \
                                                                  "00000000000000000000000000000f"                                         \
                                                                  "12") "," ROCKS_REGEN_ENTRY("fi"                                         \
                                                                                              "el"                                         \
                                                                                              "d",                                         \
                                                                                              "Co"                                         \
                                                                                              "un"                                         \
                                                                                              "te"                                         \
                                                                                              "r."                                         \
                                                                                              "Va"                                         \
                                                                                              "lu"                                         \
                                                                                              "e",                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "00"                                         \
                                                                                              "0f"                                         \
                                                                                              "1"                                          \
                                                                                              "3") "," ROCKS_REGEN_ENTRY("field",          \
                                                                                                                         "Watcher.Target", \
                                                                                                                         "00000000000000000000000000000f14")
#define ROCKS_REGEN_GEAR                                                                           \
    "," ROCKS_REGEN_ENTRY("subobject", "Rig.Gear", "00000000000000000000000000000f11")

constexpr StringView ManifestV1 =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR "] }";
constexpr StringView ManifestField =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR
    "," ROCKS_REGEN_ENTRY("field", "Rig.Extra", "00000000000000000000000000000f15") "] }";
constexpr StringView ManifestGrow =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR "," ROCKS_REGEN_ENTRY(
        "subobject", "Rig.Spare",
        "00000000000000000000000000000f16") "," ROCKS_REGEN_ENTRY("subobject", "Rig.Lamp",
                                                                  "00000000000000000000000000000f1"
                                                                  "7") "] }";
constexpr StringView ManifestShrink = "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON "] }";
constexpr StringView ManifestRebase =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR "," ROCKS_REGEN_ENTRY(
        "type", "CounterBase",
        "00000000000000000000000000000f04") "," ROCKS_REGEN_ENTRY("field", "CounterBase.Level",
                                                                  "00000000000000000000000000000f1"
                                                                  "8") "] }";

#undef ROCKS_REGEN_GEAR
#undef ROCKS_REGEN_COMMON
#undef ROCKS_REGEN_ENTRY

constexpr TypeId RigType{0, 0xf01};
constexpr TypeId WatcherType{0, 0xf03};
constexpr Guid GearId{0, 0xf11};
constexpr Guid HitsId{0, 0xf12};
constexpr Guid ValueId{0, 0xf13};
constexpr Guid TargetId{0, 0xf14};
constexpr Guid ExtraId{0, 0xf15};
constexpr Guid SpareId{0, 0xf16};
constexpr Guid LampId{0, 0xf17};
constexpr Guid LevelId{0, 0xf18};

enum class Revision : uint32 {
    Field,
    Grow,
    Shrink,
    Rebase,
    Count
};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(첫 revision과 바꾼 revision 넷)·session·World 하나다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          field(allocator), grow(allocator), shrink(allocator), rebase(allocator),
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

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", ManifestV1);
        revisions[static_cast<uint32>(Revision::Field)] =
            field.Build(schema.View(), ProgramField, "Main.spark", ManifestField);
        revisions[static_cast<uint32>(Revision::Grow)] =
            grow.Build(schema.View(), ProgramGrow, "Main.spark", ManifestGrow);
        revisions[static_cast<uint32>(Revision::Shrink)] =
            shrink.Build(schema.View(), ProgramShrink, "Main.spark", ManifestShrink);
        revisions[static_cast<uint32>(Revision::Rebase)] =
            rebase.Build(schema.View(), ProgramRebase, "Main.spark", ManifestRebase);
        Compiled* const compilers[] = {&field, &grow, &shrink, &rebase};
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
        desc.name = "ComponentRegeneration";
        desc.context = {0x52454743ull, 1};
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

    // owner의 선언 subobject 가운데 id 항목이다(없으면 null).
    ObjectHandle Declared(ObjectHandle owner, Guid id) noexcept {
        DeclaredSubobjectValue parts[MaxClassSubobjects];
        auto read = world->Objects().ReadDeclaredSubobjects(world->Access(), owner, parts);
        for (usize index = 0; read && index < read.Value(); ++index) {
            if (parts[index].id == id) {
                return parts[index].object;
            }
        }

        return ObjectHandle{};
    }

    usize DeclaredCount(ObjectHandle owner) noexcept {
        DeclaredSubobjectValue parts[MaxClassSubobjects];
        auto read = world->Objects().ReadDeclaredSubobjects(world->Access(), owner, parts);
        return read ? read.Value() : ~usize{0};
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

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled field;
    Compiled grow;
    Compiled shrink;
    Compiled rebase;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* revisions[static_cast<uint32>(Revision::Count)] = {};
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

// Rig·Gear·Watcher를 만들고 값을 쓴다(Gear Value 42, Rig Hits 4, Watcher Target = Gear).
struct Scene {
    ObjectHandle rig;
    ObjectHandle gear;
    ObjectHandle watcher;
    Guid entity{};
};

bool Populate(Fixture& fixture, Scene& scene) noexcept {
    World& world = *fixture.world;
    auto rig = world.SpawnActor(RigType);
    auto watcher = world.SpawnActor(WatcherType);
    if (!rig || !watcher) {
        return FailWith("spawn", "rig");
    }

    scene.rig = rig.Value();
    scene.watcher = watcher.Value();
    scene.entity = world.GetEntityId(scene.rig);
    scene.gear = fixture.Declared(scene.rig, GearId);
    if (scene.gear.IsNull()) {
        return FailWith("declared", "gear");
    }

    return fixture.WriteInt(scene.gear, ValueId, 42) && fixture.WriteInt(scene.rig, HitsId, 4) &&
           fixture.WriteRef(scene.watcher, TargetId, scene.gear) && fixture.Tick();
}

} // namespace

// 구성이 같으면 소유 component가 있어도 제자리 R2다: 같은 Actor·같은 component, 값 그대로, 새
// 필드는 기본값이다.
TEST(ScriptWorld_ReloadKeepsOwnedComponentsInPlace) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Field));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 0);
    CHECK(result.report.regeneratedParts == 0);
    CHECK(fixture.world->FindActorByEntityId(scene.entity) == scene.rig);
    CHECK(fixture.Declared(scene.rig, GearId) == scene.gear);
    CHECK(fixture.Int(scene.gear, ValueId) == 42);
    CHECK(fixture.Int(scene.rig, HitsId) == 4);
    CHECK(fixture.Int(scene.rig, ExtraId) == 5);
    CHECK(fixture.Ref(scene.watcher, TargetId) == scene.gear);
}

// 소유 component를 더하면 Rig을 새로 만든다: 옛 Gear는 같은 SubobjectGuid의 새 Gear와 짝이고(Sparks
// 값이 옮고 Watcher 참조가 새 Gear로), 더한 Spare·Lamp는 새로 생긴다(Spare는 기본값).
TEST(ScriptWorld_RegenerationAddsOwnedComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 1);
    CHECK(result.report.regenerationDroppedParts == 0);
    // 쓴 필드: Rig Hits, Gear Value.
    CHECK(result.report.regenerationValues.moved == 2);

    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    CHECK(rig != scene.rig);
    CHECK(fixture.DeclaredCount(rig) == 3);
    const ObjectHandle gear = fixture.Declared(rig, GearId);
    const ObjectHandle spare = fixture.Declared(rig, SpareId);
    REQUIRE(!gear.IsNull() && !spare.IsNull());
    CHECK(gear != scene.gear);
    CHECK(!fixture.Declared(rig, LampId).IsNull());
    CHECK(fixture.Int(gear, ValueId) == 42);
    CHECK(fixture.Int(spare, ValueId) == 1);
    CHECK(fixture.Int(rig, HitsId) == 4);
    CHECK(fixture.Ref(scene.watcher, TargetId) == gear);
    CHECK(!logs.Contains("was lost while it was regenerated"));
    CHECK(!logs.Contains("were lost"));

    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(gear, ValueId) == 42);
}

// 소유 component를 지우면 Rig을 새로 만들고 옛 Gear는 짝이 없어 버린다.
TEST(ScriptWorld_RegenerationDropsRemovedComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Shrink));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 0);
    CHECK(result.report.regenerationDroppedParts == 1);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    CHECK(rig != scene.rig);
    CHECK(fixture.DeclaredCount(rig) == 0);
    CHECK(fixture.Int(rig, HitsId) == 4);
    // Watcher는 끝난 옛 Gear를 가리킨다(짝이 없다 — stale).
    CHECK(fixture.Ref(scene.watcher, TargetId) != scene.rig);
}

// Sparks component 클래스의 기반 변경은 소유 Rig을 새로 만든다(Rig 클래스는 그대로): Gear 값이 옮고
// 새 기반 필드는 기본값이다.
TEST(ScriptWorld_RegenerationRebasesComponentClass) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Rebase));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 1);
    CHECK(result.report.regenerationDroppedParts == 0);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    CHECK(rig != scene.rig);
    const ObjectHandle gear = fixture.Declared(rig, GearId);
    REQUIRE(!gear.IsNull());
    CHECK(gear != scene.gear);
    CHECK(fixture.Int(gear, ValueId) == 42);
    CHECK(fixture.Int(gear, LevelId) == 3);
    CHECK(fixture.Int(rig, HitsId) == 4);
    CHECK(fixture.Ref(scene.watcher, TargetId) == gear);

    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(gear, ValueId) == 42);
}

} // namespace script_world_component_regeneration_tests_file
