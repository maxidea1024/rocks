#include <Base/InitializerList.h>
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
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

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
    var Seen: int = 0;

    on Tick() {
        Seen = Gear.Value;
    }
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
    var Seen: int = 0;

    on Tick() {
        Seen = Gear.Value;
    }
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
    var Seen: int = 0;

    on Tick() {
        Seen = Gear.Value;
    }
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
    var Seen: int = 0;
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
    var Seen: int = 0;

    on Tick() {
        Seen = Gear.Value;
    }
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// Grow에서 소유 component를 하나 더한다(두 번째 재생성 — 엔진 부분 Lamp의 VM 참조가 옮는다, 28장
// 32.70절).
constexpr StringView ProgramGrowMore = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Gear = Counter();
    let Spare = Counter();
    let Lamp = SceneComponent();
    let Bolt = Counter();
    var Hits: int = 0;
    var Seen: int = 0;

    on Tick() {
        Seen = Gear.Value;
    }
}

class Watcher : Actor {
    var Target: Component?;
}
)";

// clang-format off
#define ROCKS_REGEN_ENTRY(kind, name, id)                                                          \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
#define ROCKS_REGEN_COMMON                                                                         \
    ROCKS_REGEN_ENTRY("type", "Rig", "00000000000000000000000000000f01") ","                       \
    ROCKS_REGEN_ENTRY("type", "Counter", "00000000000000000000000000000f02") ","                   \
    ROCKS_REGEN_ENTRY("type", "Watcher", "00000000000000000000000000000f03") ","                   \
    ROCKS_REGEN_ENTRY("field", "Rig.Hits", "00000000000000000000000000000f12") ","                 \
    ROCKS_REGEN_ENTRY("field", "Counter.Value", "00000000000000000000000000000f13") ","            \
    ROCKS_REGEN_ENTRY("field", "Watcher.Target", "00000000000000000000000000000f14") ","           \
    ROCKS_REGEN_ENTRY("field", "Rig.Seen", "00000000000000000000000000000f19")
#define ROCKS_REGEN_GEAR                                                                           \
    "," ROCKS_REGEN_ENTRY("subobject", "Rig.Gear", "00000000000000000000000000000f11")

constexpr StringView ManifestV1 =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR "] }";
constexpr StringView ManifestField =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR ","
    ROCKS_REGEN_ENTRY("field", "Rig.Extra", "00000000000000000000000000000f15") "] }";
constexpr StringView ManifestGrow =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR ","
    ROCKS_REGEN_ENTRY("subobject", "Rig.Spare", "00000000000000000000000000000f16") ","
    ROCKS_REGEN_ENTRY("subobject", "Rig.Lamp", "00000000000000000000000000000f17") "] }";
constexpr StringView ManifestGrowMore =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR ","
    ROCKS_REGEN_ENTRY("subobject", "Rig.Spare", "00000000000000000000000000000f16") ","
    ROCKS_REGEN_ENTRY("subobject", "Rig.Lamp", "00000000000000000000000000000f17") ","
    ROCKS_REGEN_ENTRY("subobject", "Rig.Bolt", "00000000000000000000000000000f1a") "] }";
constexpr StringView ManifestShrink = "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON "] }";
constexpr StringView ManifestRebase =
    "{ \"schema\": 1, \"entries\": [" ROCKS_REGEN_COMMON ROCKS_REGEN_GEAR ","
    ROCKS_REGEN_ENTRY("type", "CounterBase", "00000000000000000000000000000f04") ","
    ROCKS_REGEN_ENTRY("field", "CounterBase.Level", "00000000000000000000000000000f18") "] }";
// clang-format on

#undef ROCKS_REGEN_GEAR
#undef ROCKS_REGEN_COMMON
#undef ROCKS_REGEN_ENTRY

constexpr TypeId RigType{0, 0xf01};
constexpr TypeId CounterType{0, 0xf02};
constexpr TypeId WatcherType{0, 0xf03};
constexpr Guid GearId{0, 0xf11};
constexpr Guid HitsId{0, 0xf12};
constexpr Guid ValueId{0, 0xf13};
constexpr Guid TargetId{0, 0xf14};
constexpr Guid ExtraId{0, 0xf15};
constexpr Guid SpareId{0, 0xf16};
constexpr Guid LampId{0, 0xf17};
constexpr Guid LevelId{0, 0xf18};
constexpr Guid SeenId{0, 0xf19};
constexpr Guid BoltId{0, 0xf1a};
// 재생성은 기준(클래스·선언 component 기본값 레코드 — 31장 32.57절 c5b3-D5)과 다른 엔진 필드만
// 옮긴다(32.50절 c5b-D2): 아래 시험은 Rig label·Gear enabled를 하나씩 바꾼다.
constexpr uint32 ActorEngineFields = 1;
constexpr uint32 ComponentEngineFields = 1;

enum class Revision : uint32 {
    Field,
    Grow,
    Shrink,
    Rebase,
    GrowMore,
    Count
};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 할당 실패 전수의 시도 상한이다(상한 안에서 실패 없이 끝나는 시도에 이른다).
constexpr uint64 MaxRegenerationAllocations = 6000;

// 타입·컴파일(첫 revision과 바꾼 revision 다섯)·session·World 하나다. session은 Restart로 다른
// allocator(할당 실패 전수의 failing)에 다시 만들 수 있다 — 컴파일은 한 번이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          field(allocator), grow(allocator), shrink(allocator), rebase(allocator),
          growMore(allocator), reason(allocator) {
        prepared = Prepare() && Restart(allocator);
    }

    ~Fixture() {
        Stop();
        CHECK(modules.Unregister().IsOk());
    }

    // World와 session을 닫는다(Shutdown → EndWorld → World 소멸 → session Close).
    void Stop() noexcept {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session && session->BoundWorld() == world.Get()) {
                CHECK(session->EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        if (session) {
            CHECK(session->Close().IsOk());
            session.Reset();
        }
    }

    // 앞 World·session을 닫고 sessionAllocator로 새 session을 만들어 첫 revision 모듈을 넣는다
    // (Open은 따로 부른다).
    bool Restart(Allocator& sessionAllocator) noexcept {
        Stop();
        auto made = UniquePtr<ScriptSession>::TryMake(allocator, sessionAllocator);
        if (!made) {
            return FailWith("session", ErrorCodeName(made.Error()));
        }

        session = Move(made.Value());
        return session->AddModule(*v1, reason) || FailWith("module", reason.View());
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
        revisions[static_cast<uint32>(Revision::GrowMore)] =
            growMore.Build(schema.View(), ProgramGrowMore, "Main.spark", ManifestGrowMore);
        Compiled* const compilers[] = {&field, &grow, &shrink, &rebase, &growMore};
        if (v1 == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        for (uint32 at = 0; at < static_cast<uint32>(Revision::Count); ++at) {
            if (revisions[at] == nullptr) {
                return FailWith("compile", compilers[at]->FirstDiagnostic());
            }
        }

        return true;
    }

    bool Open() noexcept {
        return Open(allocator);
    }

    // worldAllocator로 World를 연다(World 할당 실패 전수는 failing — 32장 32.77절 c6a3-D3).
    bool Open(Allocator& worldAllocator) noexcept {
        WorldDesc desc;
        desc.name = "ComponentRegeneration";
        desc.context = {0x52454743ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, session.Get()};
        auto created = UniquePtr<World>::TryMake(allocator, worldAllocator, types, desc);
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
                   session->RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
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
    // 할당 실패 전수가 session이나 World에 준다(꺼 두면 allocator 그대로 — 둘보다 오래 산다).
    test::NFailAllocator failing{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled field;
    Compiled grow;
    Compiled shrink;
    Compiled rebase;
    Compiled growMore;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* revisions[static_cast<uint32>(Revision::Count)] = {};
    UniquePtr<ScriptSession> session;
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

// 외부 장부 통지 기록이다(release 수와 마지막 칸).
struct RegenerationLedgerLog {
    uint32 count = 0;
    uint32 entry = 0;
    uint32 instance = 0;
};

void RecordRegenerationRelease(ObjectHandle, uint32 entry, uint32 instance, void* user) noexcept {
    auto* log = static_cast<RegenerationLedgerLog*>(user);
    ++log->count;
    log->entry = entry;
    log->instance = instance;
}

// 장부 칸 묶음(5·9)으로 편입한 Rig(선언 Gear 포함)과 Watcher를 세우고 값을 쓴다(Populate와 같은
// 값). Rig에 실행 중 Counter(값 9)를 더한다.
constexpr uint32 TrackedLedgerEntry = 5;
constexpr uint32 TrackedLedgerInstance = 9;

bool PopulateTracked(Fixture& fixture, Scene& scene) noexcept {
    World& world = *fixture.world;
    RootRef<Object> held[1];
    {
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return FailWith("adopt", "permit");
        }

        auto context = permit.Value().CreateContext(fixture.allocator);
        if (!context) {
            return FailWith("adopt", "context");
        }

        auto actor = context.Value()->Create<Actor>(RigType);
        ObjectHandle parts[MaxClassSubobjects];
        if (!actor || !context.Value()->CreateDeclaredSubobjects(
                          actor.Value(), Span<ObjectHandle>(parts, MaxClassSubobjects))) {
            return FailWith("adopt", "create");
        }

        const ObjectHandle roots[] = {actor.Value()};
        if (!context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                     Span<RootRef<Object>>(held, 1))) {
            return FailWith("adopt", "commit");
        }
    }

    ActorAdoptGroup group;
    group.actorCount = 1;
    group.ledgerEntry = TrackedLedgerEntry;
    group.ledgerInstance = TrackedLedgerInstance;
    const Guid ids[] = {Guid{0x5C21, 1u}};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    if (!world.AdoptActors(held, options)) {
        return FailWith("adopt", "actors");
    }

    auto watcher = world.SpawnActor(WatcherType);
    scene.entity = ids[0];
    scene.rig = world.FindActorByEntityId(ids[0]);
    scene.gear = fixture.Declared(scene.rig, GearId);
    if (!watcher || scene.rig.IsNull() || scene.gear.IsNull()) {
        return FailWith("adopt", "rig");
    }

    scene.watcher = watcher.Value();
    auto counter = world.AddComponent(scene.rig, CounterType);
    if (!counter) {
        return FailWith("adopt", "counter");
    }

    return fixture.WriteInt(counter.Value(), ValueId, 9) &&
           fixture.WriteInt(scene.gear, ValueId, 42) && fixture.WriteInt(scene.rig, HitsId, 4) &&
           fixture.WriteRef(scene.watcher, TargetId, scene.gear) && fixture.Tick();
}

// rig의 실행 중 Counter(Runtime 출처 — 선언 Gear·Spare가 아닌 것)다(없으면 null).
ObjectHandle RuntimeCounterOf(Fixture& fixture, ObjectHandle rig) noexcept {
    World& world = *fixture.world;
    auto found = world.With<Actor>(rig, [&world](Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            auto type = world.Objects().AcquireType(world.Access(), component);
            auto origin = world.Objects().GetOrigin(world.Access(), component);
            if (type && origin && type.Value().Id() == CounterType &&
                origin.Value() == ObjectOrigin::Runtime) {
                return component;
            }
        }

        return ObjectHandle{};
    });
    return found ? found.Value() : ObjectHandle{};
}

} // namespace

// 구성이 같으면 소유 component가 있어도 제자리 R2다: 같은 Actor·같은 component, 값 그대로, 새
// 필드는 기본값이다.
namespace {

// reload 관찰자가 받은 재생성 결과의 사본이다(32장 32.80절 c6c — span은 다음 적용까지만 유효하다).
struct OutcomeSeen {
    explicit OutcomeSeen(Allocator& allocator) noexcept : pairs(allocator), ended(allocator) {
    }

    Array<ScriptRegenerationPair> pairs;
    Array<ObjectHandle> ended;
    uint32 calls = 0;
    bool incomplete = false;
};

void OutcomeObserve(void* context, const ScriptSessionReload& result) noexcept {
    auto& seen = *static_cast<OutcomeSeen*>(context);
    ++seen.calls;
    seen.pairs.Clear();
    seen.ended.Clear();
    CHECK(seen.pairs.TryAppend(result.regeneration.pairs).IsOk());
    CHECK(seen.ended.TryAppend(result.regeneration.ended).IsOk());
    seen.incomplete = result.regeneration.incomplete;
}

bool OutcomeSamePairs(Span<const ScriptRegenerationPair> left,
                      Span<const ScriptRegenerationPair> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at].old != right[at].old || left[at].fresh != right[at].fresh) {
            return false;
        }
    }

    return true;
}

// revision을 바꾼 클래스 목록에 type이 있는지다(f3-D6).
bool RevisedHas(Span<const TypeId> revised, TypeId type) noexcept {
    for (const TypeId id : revised) {
        if (id == type) {
            return true;
        }
    }

    return false;
}

bool OutcomeHasPair(Span<const ScriptRegenerationPair> pairs, ObjectHandle old,
                    ObjectHandle fresh) noexcept {
    for (const ScriptRegenerationPair& pair : pairs) {
        if (pair.old == old && pair.fresh == fresh) {
            return true;
        }
    }

    return false;
}

bool OutcomeHasEnded(Span<const ObjectHandle> ended, ObjectHandle old) noexcept {
    for (const ObjectHandle handle : ended) {
        if (handle == old) {
            return true;
        }
    }

    return false;
}

// World 장부 밖 handle listener가 본 것이다(32장 32.80절 c6c-D5 — 묶음을 끝내면 늘 한 번, 32.81절
// c6c2-D5 — 옮김 표 할당 실패에도 짝은 옮긴다).
struct OutcomeRemapSeen {
    ObjectHandle old;
    ObjectHandle moved;
    uint32 calls = 0;
};

uint32 OutcomeCountRemap(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
    auto& seen = *static_cast<OutcomeRemapSeen*>(owner);
    ++seen.calls;
    seen.moved = remap(user, seen.old);
    return 0;
}

} // namespace

TEST(ScriptWorld_ReloadKeepsOwnedComponentsInPlace) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Field));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 0);
    CHECK(result.report.regeneratedParts == 0);
    CHECK(fixture.world->FindActorByEntityId(scene.entity) == scene.rig);
    CHECK(fixture.Declared(scene.rig, GearId) == scene.gear);
    CHECK(fixture.Int(scene.gear, ValueId) == 42);
    CHECK(fixture.Int(scene.rig, HitsId) == 4);
    CHECK(fixture.Int(scene.rig, ExtraId) == 5);
    CHECK(fixture.Ref(scene.watcher, TargetId) == scene.gear);

    // Rig의 소유 Ref(Gear)가 옛 handle 그대로다(32.51절 c5a2-D1): Tick이 Gear를 읽는다.
    REQUIRE(fixture.WriteInt(scene.gear, ValueId, 77));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(scene.rig, SeenId) == 77);
    CHECK(!logs.Contains("fault"));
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
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 1);
    // Lamp가 root가 되어 옛 기본 root(08장 f9-D2)는 짝이 없다.
    CHECK(result.report.regenerationDroppedParts == 1);
    // 쓴 필드: Rig Hits·Seen, Gear Value.
    CHECK(result.report.regenerationValues.moved == 3);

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
    // 새 Rig의 VM Gear Ref가 새 Gear를 가리킨다.
    REQUIRE(fixture.WriteInt(gear, ValueId, 77));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(rig, SeenId) == 77);
}

// 두 번째 재생성: 앞 재생성이 만든 엔진 부분(Lamp)을 가리키는 VM 참조(Watcher Target)가 새 Rig의
// 새 Lamp로 옮는다. 짝 지은 부분은 셋(Gear·Spare·Lamp)이다(31장 32.70절 c5e3).
TEST(ScriptWorld_RegenerationMovesEnginePartReferences) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.session->LastReload().error == ErrorCode::None);
    const ObjectHandle grown = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!grown.IsNull());
    const ObjectHandle lamp = fixture.Declared(grown, LampId);
    REQUIRE(!lamp.IsNull());
    REQUIRE(fixture.WriteRef(scene.watcher, TargetId, lamp));
    // native handle도 가리킨다(이동의 갱신 대상 — 32.71절).
    auto mover = fixture.world->SpawnActor<Actor>();
    REQUIRE(mover);
    auto projectile = fixture.world->AddComponent<ProjectileMovementComponent>(mover.Value());
    REQUIRE(projectile);
    REQUIRE(fixture.world->With<ProjectileMovementComponent>(
        projectile.Value(), [lamp](ProjectileMovementComponent& movement) noexcept {
            return movement.SetUpdatedComponent(lamp);
        }));

    REQUIRE(fixture.Request(Revision::GrowMore));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 3);
    CHECK(result.report.regenerationDroppedParts == 0);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    CHECK(rig != grown);
    CHECK(fixture.DeclaredCount(rig) == 4);
    const ObjectHandle freshLamp = fixture.Declared(rig, LampId);
    REQUIRE(!freshLamp.IsNull());
    CHECK(freshLamp != lamp);
    CHECK(fixture.Ref(scene.watcher, TargetId) == freshLamp);
    auto updated = fixture.world->With<ProjectileMovementComponent>(
        projectile.Value(),
        [](ProjectileMovementComponent& movement) noexcept { return movement.UpdatedComponent(); });
    CHECK(updated && updated.Value() == freshLamp);
    // 새 Lamp의 볼륨 구독은 정확히 하나다(갱신 대상 재설정이 옛 구독을 풀고 하나만 더한다).
    auto subscribed =
        fixture.world->With<SceneComponent>(freshLamp, [](SceneComponent& scene) noexcept {
            return scene.physicsVolumeChanged.BoundCount();
        });
    CHECK(subscribed && subscribed.Value() == 1);
    CHECK(fixture.Int(fixture.Declared(rig, GearId), ValueId) == 42);
    CHECK(fixture.Int(fixture.Declared(rig, BoltId), ValueId) == 1);
    CHECK(!logs.Contains("were lost"));

    // 다음 Tick 뒤에도 갱신 대상은 새 Lamp다(끝난 대상 해제 경로가 새 대상에 걸리지 않는다).
    REQUIRE(fixture.Tick());
    auto kept = fixture.world->With<ProjectileMovementComponent>(
        projectile.Value(),
        [](ProjectileMovementComponent& movement) noexcept { return movement.UpdatedComponent(); });
    CHECK(kept && kept.Value() == freshLamp);
    auto keptSubscription =
        fixture.world->With<SceneComponent>(freshLamp, [](SceneComponent& scene) noexcept {
            return scene.physicsVolumeChanged.BoundCount();
        });
    CHECK(keptSubscription && keptSubscription.Value() == 1);
}

// 할당 실패 전수(32장 32.74절 c5e6-D1): 소유 component를 더하는(Grow)·지우는(Shrink) R3 reload의
// n번째 session 할당(runtime·VM·재생성 처리기)이 실패해도 결과는 성공이거나 OutOfMemory 거부다.
// 거부면 옛 Rig·값이 그대로이고 같은 reload를 다시 하면 재생성한다. 성공이면 재생성했거나 잃은
// 객체를 수로 알린다. 어느 쪽이든 재생성 표지가 남지 않고 다음 Tick이 정상이다. 상한 안에서 실패가
// 닿지 않는 시도(실패 없는 reload)에 이른다.
TEST(ScriptWorld_RegenerationAllocationFailures) {
    for (const Revision revision : {Revision::Grow, Revision::Shrink}) {
        Fixture fixture;
        REQUIRE(fixture.prepared);
        bool reached = false;
        uint64 refused = 0;
        uint64 partValuesLost = 0;
        uint64 incomplete = 0;
        uint64 unpaired = 0;
        for (uint64 attempt = 1; !reached && attempt < MaxRegenerationAllocations; ++attempt) {
            Logs logs;
            REQUIRE(fixture.Restart(fixture.failing));
            REQUIRE(fixture.Open());
            Scene scene;
            REQUIRE(Populate(fixture, scene));
            // World 장부 밖 handle listener(32장 32.80절 c6c-D5): 객체를 끝낸 시도마다 한 번이다.
            OutcomeRemapSeen remaps;
            remaps.old = scene.rig;
            REQUIRE(fixture.world->AddRegenerationHandleListener(&OutcomeCountRemap, &remaps));
            REQUIRE(fixture.Request(revision));
            fixture.failing.FailOnAttempt(attempt);
            (void)fixture.world->Tick(Frame);
            reached = fixture.failing.Attempts() < attempt;
            fixture.failing.DisableFailure();

            const ScriptSessionReload& result = fixture.session->LastReload();
            REQUIRE((result.error == ErrorCode::None || result.error == ErrorCode::OutOfMemory) ||
                    FailWith("reload", result.reason));
            CHECK(fixture.session->Runtime()->RegenerationMarkers() == 0);
            // 재생성 결과(c6c-D2): 못 담았으면 incomplete·Error 로그다.
            const ScriptRegenerationOutcome outcome = result.regeneration;
            if (outcome.incomplete) {
                ++incomplete;
                CHECK(outcome.pairs.IsEmpty() && outcome.ended.IsEmpty());
                // runtime 기록(c6c-D2)이나 session 사본(c6c2-D5) 할당 실패다.
                CHECK(logs.Contains("could not be recorded") ||
                      logs.Contains("could not be copied"));
            }

            const ObjectHandle now = fixture.world->FindActorByEntityId(scene.entity);
            const bool ended = result.error == ErrorCode::None || now != scene.rig;
            CHECK(remaps.calls == (ended ? 1u : 0u));
            // 살아 있는 새 Rig(재생성·옛 revision으로 다시 만듦)은 listener에서 옮겨졌다.
            if (ended && !now.IsNull()) {
                CHECK(remaps.moved == now);
            }
            // 짝 0개로 끝난 시도(옮기기 전 잃음 — must 1 경로)도 listener가 한 번 불렸다.
            if (ended && !outcome.incomplete && outcome.pairs.IsEmpty()) {
                ++unpaired;
            }
            if (!outcome.incomplete && ended) {
                CHECK(now.IsNull() ? OutcomeHasEnded(outcome.ended, scene.rig)
                                   : OutcomeHasPair(outcome.pairs, scene.rig, now));
            }

            REQUIRE(fixture.world->RemoveRegenerationHandleListener(&OutcomeCountRemap, &remaps));
            REQUIRE(fixture.Tick());
            if (result.error == ErrorCode::OutOfMemory) {
                ++refused;
                // 옛 Rig 그대로거나(종료 앞 거부) 옛 revision으로 다시 만든 Rig이다(종료 뒤 거부 —
                // 32.42절 c4b-D6). 어느 쪽이든 값이 그대로다.
                const ObjectHandle kept = fixture.world->FindActorByEntityId(scene.entity);
                REQUIRE(!kept.IsNull());
                CHECK(fixture.Int(kept, HitsId) == 4);
                CHECK(fixture.Int(fixture.Declared(kept, GearId), ValueId) == 42);
                REQUIRE(fixture.Request(revision));
                REQUIRE(fixture.Tick());
                const ScriptSessionReload& again = fixture.session->LastReload();
                REQUIRE(again.error == ErrorCode::None || FailWith("again", again.reason));
                CHECK(again.report.regenerated == 1);
                CHECK(again.report.regenerationLost == 0);
                CHECK(fixture.session->Runtime()->RegenerationMarkers() == 0);
                continue;
            }

            CHECK(result.report.regenerated + result.report.regenerationLost == 1);
            const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
            if (result.report.regenerationLost != 0) {
                CHECK(logs.Contains("was lost while it was regenerated"));
                continue;
            }

            REQUIRE(!rig.IsNull());
            CHECK(rig != scene.rig);
            CHECK(fixture.Int(rig, HitsId) == 4);
            if (revision == Revision::Grow) {
                const ObjectHandle gear = fixture.Declared(rig, GearId);
                REQUIRE(!gear.IsNull());
                // 옮기지 못한 Gear 값은 잃은 값으로 센다(32.74절 c5e6-D2 — 조용히 기본값이 되지
                // 않는다).
                if (fixture.Int(gear, ValueId) != 42) {
                    ++partValuesLost;
                    CHECK(fixture.Int(gear, ValueId) == 1);
                    CHECK(result.report.regenerationValues.lost >= 1);
                    CHECK(logs.Contains("of a regenerated Sparks object of class"));
                }
            }
        }

        CHECK(reached);
        CHECK(refused > 0);
        CHECK(incomplete > 0);
        CHECK(unpaired > 0);
        // Grow에는 부분 값만 잃는 시도가 있다(그 경로를 밟았다).
        CHECK(revision != Revision::Grow || partValuesLost > 0);
    }
}

// World 할당 실패 전수(32장 32.77절 c6a3-D3·D4): 장부 칸을 가진 Rig(실행 중 Counter 포함)의 Grow
// reload에서 n번째 World 할당이 실패해도 결과는 성공이거나 OutOfMemory 거부이고 재생성 표지가 남지
// 않으며 다음 Tick이 정상이다. 장부 칸은 한 곳에만 있다(release 수 + 살아 있는 Rig이 칸을 쥐면 1 =
// 1 — End 뒤 거부·Spawn 실패·버림 모두 Reset이 자리를 놓는다). 실행 중 Counter를 다시 만들지 못한
// 시도는 regenerationLostParts 1과 잃은 값으로 알린다 — 그런 시도가 있다.
TEST(ScriptWorld_RegenerationWorldAllocationFailures) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    bool reached = false;
    uint64 refused = 0;
    uint64 lostParts = 0;
    for (uint64 attempt = 1; !reached && attempt < MaxRegenerationAllocations; ++attempt) {
        Logs logs;
        REQUIRE(fixture.Restart(fixture.allocator));
        REQUIRE(fixture.Open(fixture.failing));
        RegenerationLedgerLog ledger;
        REQUIRE(fixture.world->BindActorLedger(&RecordRegenerationRelease, &ledger));
        Scene scene;
        REQUIRE(PopulateTracked(fixture, scene));
        REQUIRE(fixture.Request(Revision::Grow));
        fixture.failing.FailOnAttempt(attempt);
        (void)fixture.world->Tick(Frame);
        reached = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();

        const ScriptSessionReload& result = fixture.session->LastReload();
        REQUIRE((result.error == ErrorCode::None || result.error == ErrorCode::OutOfMemory) ||
                FailWith("reload", result.reason));
        CHECK(fixture.session->Runtime()->RegenerationMarkers() == 0);
        REQUIRE(fixture.Tick());
        const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
        const bool holds = !rig.IsNull() &&
                           fixture.world->GetActorLedgerEntry(rig) == TrackedLedgerEntry &&
                           fixture.world->GetActorLedgerInstance(rig) == TrackedLedgerInstance;
        CHECK(ledger.count + (holds ? 1u : 0u) == 1);
        CHECK(ledger.count == 0 ||
              (ledger.entry == TrackedLedgerEntry && ledger.instance == TrackedLedgerInstance));
        refused += result.error == ErrorCode::OutOfMemory ? 1 : 0;
        // 새 Rig에 실행 중 Counter가 없으면 잃은 부분 1과 잃은 값으로 알린다(버림으로 세지 않는다).
        if (result.error == ErrorCode::None && result.report.regenerated == 1) {
            const bool carried = !RuntimeCounterOf(fixture, rig).IsNull();
            CHECK(carried == (result.report.regenerationLostParts == 0));
            if (!carried) {
                ++lostParts;
                CHECK(result.report.regenerationLostParts == 1);
                CHECK(result.report.regenerationValues.lost >= 1);
                CHECK(logs.Contains("could not be made again"));
            }
        }

        // 처리기 Reset이 자리를 모두 놓았으면 종료에 열린 자리 Error가 없다.
        fixture.Stop();
        CHECK(!logs.Contains("regeneration slot"));
    }

    CHECK(reached);
    CHECK(refused > 0);
    CHECK(lostParts > 0);
}

// 소유 component를 지우면 Rig을 새로 만들고 옛 Gear는 짝이 없어 버린다. 기본 root는 짝이 있다.
TEST(ScriptWorld_RegenerationDropsRemovedComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Shrink));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    CHECK(result.report.regeneratedParts == 1);
    CHECK(result.report.regenerationDroppedParts == 1);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    CHECK(rig != scene.rig);
    CHECK(fixture.DeclaredCount(rig) == 1);
    CHECK(!fixture.Declared(rig, DefaultSceneRootId).IsNull());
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
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    // Gear와 기본 root다.
    CHECK(result.report.regeneratedParts == 2);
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
    REQUIRE(fixture.WriteInt(gear, ValueId, 77));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(rig, SeenId) == 77);
}

// 재생성은 엔진 필드도 옮긴다(31장 32.52절 c5b): Rig의 바꾼 label·Gear의 끈 활성이 새 Rig·새
// Gear로 옮고, 더한 Spare는 새 기본값(켜짐)이다.
TEST(ScriptWorld_RegenerationCarriesEngineFields) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));
    REQUIRE(fixture.world->With<Actor>(
        scene.rig, [](Actor& actor) noexcept { return actor.SetLabel("Gate"); }));
    REQUIRE(fixture.world->With<Component>(
        scene.gear, [](Component& component) noexcept { return component.SetEnabled(false); }));

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationFields == ActorEngineFields + ComponentEngineFields);
    CHECK(result.report.regenerationFieldsDropped == 0);
    CHECK(result.report.regenerationFieldsLost == 0);
    CHECK(!logs.Contains("were not carried"));

    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull() && rig != scene.rig);
    const ObjectHandle gear = fixture.Declared(rig, GearId);
    const ObjectHandle spare = fixture.Declared(rig, SpareId);
    REQUIRE(!gear.IsNull() && !spare.IsNull());
    auto label = fixture.world->With<Actor>(
        rig, [](Actor& actor) noexcept { return actor.Label() == StringView("Gate"); });
    CHECK(label && label.Value());
    auto gearEnabled = fixture.world->With<Component>(
        gear, [](Component& component) noexcept { return component.IsEnabled(); });
    auto spareEnabled = fixture.world->With<Component>(
        spare, [](Component& component) noexcept { return component.IsEnabled(); });
    CHECK(gearEnabled && !gearEnabled.Value());
    CHECK(spareEnabled && spareEnabled.Value());
}

// 짝이 없는 부분(지운 Gear)의 엔진 필드는 버린 수로 센다(Rig의 것은 옮긴다).
TEST(ScriptWorld_RegenerationDropsEngineFieldsOfRemovedComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));
    REQUIRE(fixture.world->With<Component>(
        scene.gear, [](Component& component) noexcept { return component.SetEnabled(false); }));

    REQUIRE(fixture.Request(Revision::Shrink));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationDroppedParts == 1);
    CHECK(result.report.regenerationFieldsDropped == ComponentEngineFields);
    CHECK(result.report.regenerationFieldsLost == 0);
    CHECK(!logs.Contains("were not carried"));
}

// 재생성 쌍 보고(32장 32.80절 c6c-D1·D3): Grow reload의 관찰자가 (옛 Rig→새 Rig), (옛 Gear→새
// Gear)를 이 순서로 받고 ended는 Lamp에 자리를 내준 옛 기본 root다. LastReload·runtime
// LastRegeneration도 같다. 같은
// 프로그램을 다시 요청하면(할 일 없음) 빈 결과다.
TEST(ScriptWorld_RegenerationReportsPairs) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));
    const ObjectHandle defaultRoot = fixture.Declared(scene.rig, DefaultSceneRootId);
    REQUIRE(!defaultRoot.IsNull());
    OutcomeSeen seen(fixture.allocator);
    fixture.session->SetReloadObserver(&OutcomeObserve, &seen);

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    REQUIRE(result.report.regenerated == 1);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    const ObjectHandle gear = fixture.Declared(rig, GearId);
    REQUIRE(!rig.IsNull() && !gear.IsNull());
    CHECK(seen.calls == 1);
    CHECK(!seen.incomplete);
    REQUIRE(seen.pairs.Size() == 2);
    CHECK(seen.pairs[0].old == scene.rig);
    CHECK(seen.pairs[0].fresh == rig);
    CHECK(seen.pairs[1].old == scene.gear);
    CHECK(seen.pairs[1].fresh == gear);
    REQUIRE(seen.ended.Size() == 1);
    CHECK(seen.ended[0] == defaultRoot);
    CHECK(OutcomeSamePairs(result.regeneration.pairs, seen.pairs.View()));
    REQUIRE(result.regeneration.ended.Size() == 1);
    CHECK(result.regeneration.ended[0] == defaultRoot);
    const ScriptRegenerationOutcome kept = fixture.session->Runtime()->LastRegeneration();
    CHECK(OutcomeSamePairs(kept.pairs, seen.pairs.View()));
    REQUIRE(kept.ended.Size() == 1);
    CHECK(kept.ended[0] == defaultRoot);
    CHECK(!kept.incomplete);
    // R3 재생성 클래스도 revision을 바꾼 목록에 든다(35-EI6f.ko.md 32.102절 f3-D6).
    CHECK(RevisedHas(result.revisedTypes, RigType));

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& again = fixture.session->LastReload();
    REQUIRE(again.error == ErrorCode::None || FailWith("again", again.reason));
    CHECK(again.report.modules == 0);
    CHECK(seen.calls == 2);
    CHECK(seen.pairs.IsEmpty());
    CHECK(seen.ended.IsEmpty());
    CHECK(again.regeneration.pairs.IsEmpty());
    CHECK(again.revisedTypes.IsEmpty());
    CHECK(fixture.session->Runtime()->LastRegeneration().pairs.IsEmpty());
    fixture.session->SetReloadObserver(nullptr, nullptr);
}

// session 사본(32장 32.81절 c6c2-D5 should 1): session reload 뒤 같은 runtime을 직접 다시
// reload해 runtime 결과가 바뀌어도 session LastReload의 재생성 결과는 그대로다.
TEST(ScriptWorld_RegenerationSessionKeepsOutcome) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Grow));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    REQUIRE(result.regeneration.pairs.Size() == 2);
    const ScriptRegenerationPair rigPair = result.regeneration.pairs[0];
    const ScriptRegenerationPair gearPair = result.regeneration.pairs[1];
    REQUIRE(result.regeneration.ended.Size() == 1);
    const ObjectHandle ended = result.regeneration.ended[0];

    const sparks::BytecodeModule* const program[] = {
        fixture.revisions[static_cast<uint32>(Revision::Shrink)]};
    fixture.reason.Clear();
    auto direct = fixture.session->Runtime()->ReloadModules(
        program, sparks::VmReloadExecutions::Cancel, fixture.reason);
    REQUIRE(direct || FailWith("direct", fixture.reason.View()));
    REQUIRE(direct.Value().regenerated == 1);
    CHECK(fixture.session->Runtime()->LastRegeneration().pairs.Size() == 1);

    const ScriptSessionReload& kept = fixture.session->LastReload();
    REQUIRE(kept.regeneration.pairs.Size() == 2);
    CHECK(kept.regeneration.pairs[0].old == rigPair.old);
    CHECK(kept.regeneration.pairs[0].fresh == rigPair.fresh);
    CHECK(kept.regeneration.pairs[1].old == gearPair.old);
    CHECK(kept.regeneration.pairs[1].fresh == gearPair.fresh);
    REQUIRE(kept.regeneration.ended.Size() == 1);
    CHECK(kept.regeneration.ended[0] == ended);
    // revision 목록도 session 사본이다(f3-D6).
    CHECK(RevisedHas(kept.revisedTypes, RigType));
}

// 짝 없이 끝난 부분(c6c-D1): Shrink reload는 (옛 Rig→새 Rig), (옛 기본 root→새 기본 root)와 ended
// {옛 Gear}다.
TEST(ScriptWorld_RegenerationReportsEndedPart) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Scene scene;
    REQUIRE(Populate(fixture, scene));

    REQUIRE(fixture.Request(Revision::Shrink));
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    REQUIRE(result.report.regenerationDroppedParts == 1);
    const ObjectHandle rig = fixture.world->FindActorByEntityId(scene.entity);
    REQUIRE(!rig.IsNull());
    REQUIRE(result.regeneration.pairs.Size() == 2);
    CHECK(result.regeneration.pairs[0].old == scene.rig);
    CHECK(result.regeneration.pairs[0].fresh == rig);
    CHECK(result.regeneration.pairs[1].fresh == fixture.Declared(rig, DefaultSceneRootId));
    REQUIRE(result.regeneration.ended.Size() == 1);
    CHECK(result.regeneration.ended[0] == scene.gear);
    CHECK(!result.regeneration.incomplete);
}

} // namespace script_world_component_regeneration_tests_file
