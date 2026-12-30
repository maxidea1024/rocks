#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/TypeSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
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
#include <World/Editor/EditorSpriteIds.h>
#include <World/World.h>

// 소유 component가 있는 Sparks 클래스의 기본값 레코드 시험이다(Docs/Design/ScriptRuntime/
// 28-EI6-Plan.ko.md 32.57절 EI6c5b3): 엔진 필드 인자만 가진 클래스는 클래스·선언 component 기본값
// 레코드가 있어 새 객체는 기준과 같고(차이 저장), 재생성은 기준과 다른 필드만 옮긴다 — 인자
// 기본값을 바꾼 reload가 기존 instance에 새 기본값을 주고 바꾼 값은 남긴다. Sparks 필드 인자를 가진
// 클래스는 선언 component 레코드가 없다(SubobjectHookUnsupported — 원인 Info).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_component_defaults_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component", "fields": [
  { "name": "HiddenInGame", "id": @{SceneComponent.hiddenInGame_}, "type": "bool", "access": "read" } ] },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// 첫 revision: Rig의 Lamp는 엔진 필드 인자, Tagged의 Gear는 Sparks 필드 인자를 받는다.
constexpr StringView ProgramV1 = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Lamp = SceneComponent(HiddenInGame: true);
    let Gear = Counter();
    var Hits: int = 0;
}

class Tagged : Actor {
    let Gear = Counter(Value: 4);
}

class Labelled : Actor {
    let Gear = Counter(Value: 7);
}

open class Post : Actor {
}

class LampPost : Post {
    let Bulb = SceneComponent();
}
)";

// Lamp 인자 기본값을 바꾸고 Spare와 Tagged의 Sign을 더한다(배치 변경 — 재생성).
constexpr StringView ProgramRetune = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
}

class Rig : Actor {
    let Lamp = SceneComponent(HiddenInGame: false);
    let Gear = Counter();
    let Spare = SceneComponent();
    var Hits: int = 0;
}

class Tagged : Actor {
    let Gear = Counter(Value: 4);
    let Sign = SceneComponent();
}

class Labelled : Actor {
    let Gear = Counter(Value: 7);
}

open class Post : Actor {
}

class LampPost : Post {
    let Bulb = SceneComponent();
}
)";

// clang-format off
#define ROCKS_DEFAULTS_ENTRY(kind, name, id)                                                       \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
#define ROCKS_DEFAULTS_COMMON                                                                      \
    ROCKS_DEFAULTS_ENTRY("type", "Rig", "00000000000000000000000000000e01") ","                    \
    ROCKS_DEFAULTS_ENTRY("type", "Counter", "00000000000000000000000000000e02") ","                \
    ROCKS_DEFAULTS_ENTRY("type", "Tagged", "00000000000000000000000000000e03") ","                 \
    ROCKS_DEFAULTS_ENTRY("type", "Post", "00000000000000000000000000000e04") ","                   \
    ROCKS_DEFAULTS_ENTRY("type", "LampPost", "00000000000000000000000000000e05") ","               \
    ROCKS_DEFAULTS_ENTRY("type", "Labelled", "00000000000000000000000000000e06") ","               \
    ROCKS_DEFAULTS_ENTRY("subobject", "Labelled.Gear", "00000000000000000000000000000e1a") ","     \
    ROCKS_DEFAULTS_ENTRY("subobject", "LampPost.Bulb", "00000000000000000000000000000e18") ","     \
    ROCKS_DEFAULTS_ENTRY("field", "Rig.Hits", "00000000000000000000000000000e12") ","              \
    ROCKS_DEFAULTS_ENTRY("field", "Counter.Value", "00000000000000000000000000000e13") ","         \
    ROCKS_DEFAULTS_ENTRY("subobject", "Rig.Lamp", "00000000000000000000000000000e14") ","          \
    ROCKS_DEFAULTS_ENTRY("subobject", "Rig.Gear", "00000000000000000000000000000e15") ","          \
    ROCKS_DEFAULTS_ENTRY("subobject", "Tagged.Gear", "00000000000000000000000000000e16")

constexpr StringView ManifestV1 = "{ \"schema\": 1, \"entries\": [" ROCKS_DEFAULTS_COMMON "] }";
constexpr StringView ManifestRetune =
    "{ \"schema\": 1, \"entries\": [" ROCKS_DEFAULTS_COMMON ","
    ROCKS_DEFAULTS_ENTRY("subobject", "Rig.Spare", "00000000000000000000000000000e17") ","
    ROCKS_DEFAULTS_ENTRY("subobject", "Tagged.Sign", "00000000000000000000000000000e19") "] }";
// clang-format on

#undef ROCKS_DEFAULTS_COMMON
#undef ROCKS_DEFAULTS_ENTRY

constexpr TypeId RigType{0, 0xe01};
constexpr TypeId TaggedType{0, 0xe03};
constexpr TypeId PostType{0, 0xe04};
constexpr TypeId LampPostType{0, 0xe05};
constexpr TypeId LabelledType{0, 0xe06};
constexpr Guid LampId{0, 0xe14};
constexpr Guid RigGearId{0, 0xe15};
constexpr Guid TaggedGearId{0, 0xe16};
constexpr Guid SpareId{0, 0xe17};
constexpr Guid BulbId{0, 0xe18};
constexpr Guid SignId{0, 0xe19};
constexpr Guid LabelledGearId{0, 0xe1a};
constexpr Guid CounterValueId{0, 0xe13};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(첫 revision과 Retune)·session·World 하나다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          retune(allocator), session(allocator), reason(allocator) {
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
        if (v1 == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        v2 = retune.Build(schema.View(), ProgramRetune, "Main.spark", ManifestRetune);
        if (v2 == nullptr) {
            return FailWith("compile", retune.FirstDiagnostic());
        }

        return session.AddModule(*v1, reason) || FailWith("module", reason.View());
    }

    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "ComponentDefaults";
        desc.context = {0x43444546ull, 1};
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

    // owner의 선언 component id(Counter)의 Value다(읽지 못하면 -1).
    int64 CounterValue(ObjectHandle owner, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{CounterValueId};
        auto read = PathRead(world->Objects(), world->Access(), Declared(owner, id),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool Retune() noexcept {
        return Load(v2);
    }

    bool Load(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const program[] = {module};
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

    // object의 기준이 있는지다(없으면 거짓, 조회 실패도 거짓).
    bool HasBaseline(ObjectHandle object) noexcept {
        auto baseline = AcquireObjectBaseline(world->Objects(), world->Access(), object,
                                              ClassDefaultsConfiguration::Editor, allocator);
        return baseline && baseline.Value().baseline.present;
    }

    // object가 기준과 다른 최상위 필드 수가 expected인지다(아니면 다른 필드 이름을 실패로 남긴다).
    bool Changed(ObjectHandle object, usize expected) noexcept {
        // 선언 component는 그 선언 기본값 레코드가 기준이다(AcquireObjectBaseline).
        auto baseline = AcquireObjectBaseline(world->Objects(), world->Access(), object,
                                              ClassDefaultsConfiguration::Editor, allocator);
        if (!baseline) {
            return FailWith("baseline", ErrorCodeName(baseline.Error()));
        }

        Array<PropertyPathBuffer> changed(allocator);
        auto found = FindChangedFields(world->Objects(), world->Access(), object,
                                       baseline.Value().baseline, allocator, changed);
        if (!found) {
            return FailWith("changed", ErrorCodeName(found.Error()));
        }

        if (changed.Size() == expected) {
            return true;
        }

        auto lease = world->Objects().AcquireType(world->Access(), object);
        StringBuilder<512> names(allocator);
        for (const PropertyPathBuffer& path : changed) {
            const usize index =
                lease ? lease.Value().FieldIndex(path.steps[0].fieldId) : TypeLease::NoField;
            if (index == TypeLease::NoField) {
                static_cast<void>(names.TryAppend("? "));
                continue;
            }

            const FieldSchema& field = lease.Value().Schema().fields[index];
            static_cast<void>(names.TryAppend(StringView(field.name.Data(), field.name.Size())));
            static_cast<void>(names.TryAppend(" "));
        }

        return FailWith("changed", names.View());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled retune;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* v2 = nullptr;
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

bool LampVisible(World& world, ObjectHandle lamp) noexcept {
    auto read = world.With<SceneComponent>(
        lamp, [](SceneComponent& component) noexcept { return component.IsVisible(); });
    return read && read.Value();
}

bool HideLamp(World& world, ObjectHandle lamp) noexcept {
    return static_cast<bool>(
        world.With<SceneComponent>(lamp, [](SceneComponent& component) noexcept {
            component.SetVisibility(false);
            return Result<void>::Success();
        }));
}

bool LampHidden(World& world, ObjectHandle lamp) noexcept {
    auto read = world.With<SceneComponent>(
        lamp, [](SceneComponent& component) noexcept { return component.IsHiddenInGame(); });
    return read && read.Value();
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](const SceneComponent& value) noexcept { return value.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

bool IsActorAt(World& world, ObjectHandle actor, const Vec3d& place) noexcept {
    auto read = world.With<Actor>(
        actor, [&](const Actor& value) noexcept { return value.ActorLocation() == place; });
    return read && read.Value();
}

} // namespace

// 기반에 root가 없으면 처음 선언한 SceneComponent가 root이고 나머지는 거기에 붙는다(08장 f9-D2 — UE
// SCS와 같다). 만들 때 준 자리와 위치 쓰기가 그 root에 닿는다.
TEST(ScriptWorld_FirstSceneComponentIsRoot) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Retune());
    REQUIRE(fixture.Tick());
    World& world = *fixture.world;
    const Vec3d place(100.0, 20.0, 3.0);
    Transform at;
    at.translation = place;
    auto rig = world.SpawnActor(RigType, SpawnParams::At(at));
    REQUIRE(rig);
    const ObjectHandle lamp = fixture.Declared(rig.Value(), LampId);
    const ObjectHandle spare = fixture.Declared(rig.Value(), SpareId);
    REQUIRE(!lamp.IsNull() && !spare.IsNull());
    CHECK(RootOf(world, rig.Value()) == lamp);
    CHECK(fixture.Declared(rig.Value(), DefaultSceneRootId).IsNull());
    CHECK(ParentOf(world, spare) == lamp);

    const Vec3d moved(0.0, 0.0, 50.0);
    auto placed = world.With<Actor>(rig.Value(), [&](Actor& actor) noexcept {
        const bool spawned = actor.ActorLocation() == place;
        return spawned && actor.SetActorLocation(moved).IsOk() && actor.ActorLocation() == moved;
    });
    CHECK(placed && placed.Value());
    auto followed = world.With<SceneComponent>(
        spare, [](const SceneComponent& value) noexcept { return value.WorldLocation(); });
    CHECK(followed && followed.Value() == moved);
}

// SceneComponent를 선언하지 않은 클래스는 기본 root(DefaultSceneRoot — SceneComponent)를 받는다
// (08장 f9-D2 — UE와 같다): 만들 때 준 자리와 위치 쓰기가 닿고, 파생이 선언한 SceneComponent는
// 물려받은 기본 root에 붙는다. 기준과 같아 저장할 차이가 없다.
TEST(ScriptWorld_DefaultRootWithoutSceneComponent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    const Vec3d place(100.0, 20.0, 3.0);
    const Vec3d moved(0.0, 0.0, 50.0);
    Transform at;
    at.translation = place;
    const TypeId rootless[] = {TaggedType, PostType, LampPostType};
    for (const TypeId type : rootless) {
        auto made = world.SpawnActor(type, SpawnParams::At(at));
        REQUIRE(made);
        const ObjectHandle root = fixture.Declared(made.Value(), DefaultSceneRootId);
        REQUIRE(!root.IsNull());
        CHECK(RootOf(world, made.Value()) == root);
        auto exact = world.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
            const auto lease = scene.TryGetType();
            return lease && lease.Value().Id() == ObjectTypeIdOf<SceneComponent>();
        });
        CHECK(exact && exact.Value());
        CHECK(IsActorAt(world, made.Value(), place));
        // Tagged는 Sparks 필드 인자가 있어 선언 component 기본값 레코드가 없는 클래스다
        // (ScriptWorld_OwnedComponentDefaultsRecords).
        CHECK(fixture.HasBaseline(root) == (type != TaggedType));
#if ROCKS_WITH_EDITOR_DATA
        // 편집 화면에서는 빈 Actor처럼 보인다.
        auto sprite = world.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
            return scene.DisplayedEditorSprite() == editor_sprites::Actor;
        });
        CHECK(sprite && sprite.Value());
#endif
        if (type == LampPostType) {
            CHECK(ParentOf(world, fixture.Declared(made.Value(), BulbId)) == root);
        }

        auto wrote = world.With<Actor>(made.Value(), [&](Actor& actor) noexcept {
            return actor.SetActorLocation(moved).IsOk();
        });
        CHECK(wrote && wrote.Value());
        CHECK(IsActorAt(world, made.Value(), moved));
    }

    CHECK(logs.Warnings() == 0);
}

// SceneComponent가 없는 클래스가 기본 root의 이름을 다른 필드에 쓰면 등록이 거부되고 사유가 그
// 이름을 말한다. 등록부처럼 대소문자를 무시한다(SparksBinding 13절 B46).
TEST(ScriptWorld_DefaultRootNameRefusesField) {
    constexpr StringView Programs[] = {
        "class Clash : Actor {\n    var DefaultSceneRoot: int32 = 0;\n}\n",
        "class Clash : Actor {\n    var Defaultsceneroot: int32 = 0;\n}\n",
    };
    constexpr StringView Manifests[] = {
        R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Clash.Clash", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clash.Clash.DefaultSceneRoot", "id": "00000000000000000000000000000e22", "aliases": [], "retired": false }
] })json",
        R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Clash.Clash", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clash.Clash.Defaultsceneroot", "id": "00000000000000000000000000000e22", "aliases": [], "retired": false }
] })json",
    };
    for (usize index = 0; index < 2; ++index) {
        Logs logs;
        SystemAllocator allocator;
        Compiled compiled(allocator);
        Fixture fixture;
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Open());
        const sparks::BytecodeModule* module =
            compiled.Build(fixture.schema.View(), Programs[index], "Clash.spark", Manifests[index]);
        REQUIRE(module != nullptr || FailWith("compile", compiled.FirstDiagnostic()));
        StringBuilder<256> reason(allocator);
        CHECK(!fixture.session.AddModule(*module, reason));
        CHECK(reason.View().Contains("a field named 'DefaultSceneRoot' hides the default root "
                                     "component",
                                     StringComparison::CaseSensitive) ||
              FailWith("reason", reason.View()));
    }
}

// 기본 root를 가진 클래스에 SceneComponent 선언을 더한 reload는 그 component를 root로 바꾸고 기본
// root를 없앤다. Actor의 자리는 그대로다.
TEST(ScriptWorld_ReloadReplacesDefaultRoot) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    const Vec3d place(100.0, 20.0, 3.0);
    Transform at;
    at.translation = place;
    auto tagged = world.SpawnActor(TaggedType, SpawnParams::At(at));
    REQUIRE(tagged);
    const Guid entity = world.GetEntityId(tagged.Value());
    REQUIRE(!fixture.Declared(tagged.Value(), DefaultSceneRootId).IsNull());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.Retune());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    const ObjectHandle made = world.FindActorByEntityId(entity);
    REQUIRE(!made.IsNull() && made != tagged.Value());
    const ObjectHandle sign = fixture.Declared(made, SignId);
    REQUIRE(!sign.IsNull());
    CHECK(RootOf(world, made) == sign);
    CHECK(fixture.Declared(made, DefaultSceneRootId).IsNull());
    CHECK(IsActorAt(world, made, place));
}

// 같은 모듈의 다른 클래스가 바뀐 reload 뒤에도, 바뀌지 않은 Labelled의 새 instance는 Sparks 필드
// 생성 인자(Value: 7)를 받는다. 바뀐 Tagged의 인자(Value: 4)도 같다. 두 번째 reload(처음 판으로
// 되돌림)도 같다.
TEST(ScriptWorld_ReloadKeepsConstructionArguments) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    const sparks::BytecodeModule* const versions[] = {nullptr, fixture.v2, fixture.v1};
    for (const sparks::BytecodeModule* version : versions) {
        if (version != nullptr) {
            REQUIRE(fixture.Load(version));
            REQUIRE(fixture.Tick());
            const ScriptSessionReload& result = fixture.session.LastReload();
            REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
        }

        auto labelled = world.SpawnActor(LabelledType);
        auto tagged = world.SpawnActor(TaggedType);
        REQUIRE(labelled && tagged);
        CHECK(fixture.CounterValue(labelled.Value(), LabelledGearId) == 7);
        CHECK(fixture.CounterValue(tagged.Value(), TaggedGearId) == 4);
    }

    CHECK(logs.Warnings() == 0);
}

// 엔진 필드 인자만 가진 클래스는 클래스·선언 component 기본값 레코드가 있다: 새 Lamp·Gear는
// 기준과 같고(인자 값 포함 — 차이 저장은 쓸 것이 없다), 바꾼 필드 하나만 기준과 다르다. Sparks 필드
// 인자를 가진 Tagged는 선언 component 레코드가 없다(SubobjectHookUnsupported — 원인은 Info, Gear는
// 기준 없음 — 전부 저장).
TEST(ScriptWorld_OwnedComponentDefaultsRecords) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto rig = world.SpawnActor(RigType);
    auto tagged = world.SpawnActor(TaggedType);
    REQUIRE(rig && tagged);
    const ObjectHandle lamp = fixture.Declared(rig.Value(), LampId);
    const ObjectHandle gear = fixture.Declared(rig.Value(), RigGearId);
    const ObjectHandle taggedGear = fixture.Declared(tagged.Value(), TaggedGearId);
    REQUIRE(!lamp.IsNull() && !gear.IsNull() && !taggedGear.IsNull());
    CHECK(LampHidden(world, lamp));

    CHECK(fixture.HasBaseline(rig.Value()));
    CHECK(fixture.HasBaseline(lamp));
    CHECK(fixture.HasBaseline(gear));
    CHECK(fixture.Changed(lamp, 0));
    CHECK(fixture.Changed(gear, 0));
    // 실행(Tick)은 엔진 필드를 기준에서 벗어나게 하지 않는다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.Changed(lamp, 0));
    CHECK(fixture.Changed(gear, 0));
    REQUIRE(HideLamp(world, lamp));
    CHECK(fixture.Changed(lamp, 1));

    CHECK(fixture.HasBaseline(tagged.Value()));
    CHECK(!fixture.HasBaseline(taggedGear));
    auto lease = fixture.types.Acquire(TaggedType);
    REQUIRE(lease);
    ClassDefaultsDiagnostic why;
    auto entries = AcquireSubobjectDefaults(lease.Value(), fixture.allocator, &why);
    CHECK(!entries && entries.Error() == ErrorCode::Unsupported);
    CHECK(why.reason == ClassDefaultsReason::SubobjectHookUnsupported);
    CHECK(why.type == TaggedType);
}

// 인자 기본값을 바꾼 reload(배치 변경 — 재생성)는 기존 instance에 새 기본값을 준다: 기준과 같던
// Lamp의 hiddenInGame은 새 인자 값(false)이고, 바꾼 visible만 옮긴다(옮긴 수 1).
TEST(ScriptWorld_RegenerationAppliesNewComponentArgumentDefault) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto rig = world.SpawnActor(RigType);
    REQUIRE(rig);
    const Guid entity = world.GetEntityId(rig.Value());
    const ObjectHandle lamp = fixture.Declared(rig.Value(), LampId);
    REQUIRE(!lamp.IsNull());
    REQUIRE(HideLamp(world, lamp));
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.Retune());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationFields == 1);
    CHECK(result.report.regenerationFieldsDropped == 0);
    CHECK(result.report.regenerationFieldsLost == 0);

    const ObjectHandle made = world.FindActorByEntityId(entity);
    REQUIRE(!made.IsNull() && made != rig.Value());
    const ObjectHandle newLamp = fixture.Declared(made, LampId);
    const ObjectHandle spare = fixture.Declared(made, SpareId);
    REQUIRE(!newLamp.IsNull() && newLamp != lamp && !spare.IsNull());
    CHECK(!LampHidden(world, newLamp));
    CHECK(!LampVisible(world, newLamp));
    CHECK(LampVisible(world, spare));
}

} // namespace script_world_component_defaults_tests_file
