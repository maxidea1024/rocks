#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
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
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40.5절 PF1f2)의 Sparks 시험이다:
// 교체한 C++ 소유자(SubobjectSwapActor)를 상속한 Sparks 클래스 Rig은 교체 형 subobject를 가지고,
// 구성이 바뀌어 재생성되면(`let` 하나 더함) 옛 subobject와 새 subobject가 SubobjectGuid·같은 교체
// 형으로 짝 지어져 교체 형의 바꾼 엔진 필드(part.shine)가 새 객체로 옮는다(WorldActorRegeneration
// 엔진 필드 경로). 기본값(파생 hook)은 그대로다.
namespace rocks::test::script_world::subobject_class_file {

using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSwapActor;

namespace {

constexpr double Frame = 1.0 / 60.0;
// 재생성 전에 part에 준 값이다(기본값 DefaultShine과 다르다 — 엔진 필드로 옮는다).
constexpr int32 CarriedShine = 5;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "SubobjectActor", "id": @{SubobjectActor}, "kind": "object", "base": "Actor" },
{ "name": "SubobjectSwapActor", "id": @{SubobjectSwapActor}, "kind": "object", "base": "SubobjectActor", "scriptExtensible": true }
] })";

// 첫 revision: Rig은 교체한 C++ 소유자를 상속하고 자기 필드 하나만 둔다.
constexpr StringView ProgramV1 = R"(class Rig : SubobjectSwapActor {
    var Hits: int = 0;
}
)";

// 소유 component를 더한다(배치 변경 — 재생성).
constexpr StringView ProgramGrow = R"(class Rig : SubobjectSwapActor {
    let Lamp = SceneComponent();
    var Hits: int = 0;
}
)";

// clang-format off
#define ROCKS_SWAP_ENTRY(kind, name, id)                                                           \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
#define ROCKS_SWAP_COMMON                                                                          \
    ROCKS_SWAP_ENTRY("type", "Rig", "00000000000000000000000000000e01") ","                        \
    ROCKS_SWAP_ENTRY("field", "Rig.Hits", "00000000000000000000000000000e12")

constexpr StringView ManifestV1 = "{ \"schema\": 1, \"entries\": [" ROCKS_SWAP_COMMON "] }";
constexpr StringView ManifestGrow =
    "{ \"schema\": 1, \"entries\": [" ROCKS_SWAP_COMMON ","
    ROCKS_SWAP_ENTRY("subobject", "Rig.Lamp", "00000000000000000000000000000e16") "] }";
// clang-format on

#undef ROCKS_SWAP_COMMON
#undef ROCKS_SWAP_ENTRY

constexpr TypeId RigType{0, 0xe01};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(두 revision)·session·World 하나다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          grow(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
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

        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules)) {
            return script_runtime::FailWith("register", "types");
        }

        if (!script_runtime::ExpandSchema(types, Span<const script_runtime::NamedTypeId>(),
                                          SchemaText, schema)) {
            return script_runtime::FailWith("schema", schema.View());
        }

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", ManifestV1);
        if (v1 == nullptr) {
            return script_runtime::FailWith("compile", first.FirstDiagnostic());
        }

        grown = grow.Build(schema.View(), ProgramGrow, "Main.spark", ManifestGrow);
        if (grown == nullptr) {
            return script_runtime::FailWith("compile", grow.FirstDiagnostic());
        }

        auto made = UniquePtr<ScriptSession>::TryMake(allocator, allocator);
        if (!made) {
            return script_runtime::FailWith("session", ErrorCodeName(made.Error()));
        }

        session = Move(made.Value());
        return session->AddModule(*v1, reason) || script_runtime::FailWith("module", reason.View());
    }

    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "SubobjectClassRegeneration";
        desc.context = {0x53574152ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, session.Get()};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return script_runtime::FailWith("world", "create");
        }

        world = Move(created.Value());
        return (world->Initialize() && world->BeginPlay()) ||
               script_runtime::FailWith("world", "start");
    }

    bool Tick() noexcept {
        return static_cast<bool>(world->Tick(Frame)) || script_runtime::FailWith("world", "tick");
    }

    bool RequestGrow() noexcept {
        const sparks::BytecodeModule* const program[] = {grown};
        return static_cast<bool>(
                   session->RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
               script_runtime::FailWith("reload", "request");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    script_runtime::Compiled first;
    script_runtime::Compiled grow;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* grown = nullptr;
    UniquePtr<ScriptSession> session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

struct DeclaredHandles {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredHandles HandlesOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredHandles{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredHandles{};
}

// actor의 C++ 선언 subobject가 교체 형이고 값이 shine(part)·기본값(root·setting)인지다.
bool HasReplacedParts(World& world, ObjectHandle actor, int32 shine) noexcept {
    const DeclaredHandles parts = HandlesOf(world, actor);
    auto part = world.With<SubobjectFancySceneComponent>(
        parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == shine &&
                   value.setting ==
                       SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                   value.Parent() == parts.root;
        });
    auto root = world.With<SubobjectFancySceneComponent>(
        parts.root, [](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == SubobjectSwapActor::DefaultShine;
        });
    return part && part.Value() && root && root.Value() &&
           world.Resolve<SubobjectQuietLogicComponent>(parts.logic);
}

} // namespace

TEST(SubobjectClass_SparksRegenerationKeepsReplacementTypes) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto spawned = world.SpawnActor(RigType);
    REQUIRE(spawned);
    const ObjectHandle rig = spawned.Value();
    const Guid entity = world.GetEntityId(rig);
    CHECK(HasReplacedParts(world, rig, SubobjectSwapActor::DefaultShine));
    REQUIRE(world.With<SubobjectFancySceneComponent>(
        HandlesOf(world, rig).part,
        [](SubobjectFancySceneComponent& value) noexcept { value.shine = CarriedShine; }));
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestGrow());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session->LastReload();
    REQUIRE(result.error == ErrorCode::None || script_runtime::FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationDroppedParts == 0);
    CHECK(result.report.regenerationLostParts == 0);
    CHECK(result.report.regenerationFieldsDropped == 0);
    CHECK(result.report.regenerationFieldsLost == 0);

    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull() && fresh != rig);
    CHECK(HasReplacedParts(world, fresh, CarriedShine));
}

} // namespace rocks::test::script_world::subobject_class_file
