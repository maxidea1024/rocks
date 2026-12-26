#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// PU5h3b2 쿠킹 → 로드 왕복 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2): 처리기가 쓴 시스템 패키지를 손으로 돌리는
// 로더 IO·worker 위의 AssetManager로 읽고, World의 ComponentAssetLoader가 효과 컴포넌트에 공유
// 실행 자료를 넣어 활성한다. 실패 통지(IO 실패·손상된 compiled)와 동기 실패(매니페스트에 없는 id)는
// 활성이 대기에 머물지 않는다. 객체 User 매개변수 override(PU7d3b — 10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4절)는 등록이 열고, 선언 타입으로 좁혀 다시 열며, 시스템을 바꾸면
// 놓는다. DataPort User override(PU8d2 — 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 개정
// 150)는 시스템 기본 User 포트 객체를 컴포넌트 하위 객체로 복사해 User 포트 실행 객체를 바꾸고,
// 포트 tick 그룹 요구(9.10.8절)는 효과 phase를 정한다. 순서는 모두 시험이 정한다(Settle·Tick).
namespace rocks::plume_system_cook_load_test {

using namespace rocks::asset_test;
using namespace rocks::plume_system_cook_test;

namespace {

constexpr double LoadFrameSeconds = 1.0 / 60.0;
// 두 번째 시스템(손상 compiled) 패키지와 매니페스트에 없는 id의 아래 값이다.
constexpr uint64 LoadCorruptLow = 4;
constexpr uint64 LoadMissingLow = 98;
// 객체 User 선언 둘을 가진 세 번째 시스템 패키지의 아래 값이다.
constexpr uint64 LoadObjectLow = 5;
constexpr uint64 LoadManagerContextHigh = 0x504c4c4d47520000ull;
constexpr StringView LoadCookedRoot = "cooked";
constexpr StringView LoadProfile = "Windows";
// 손상 compiled byte다(형식 머리가 아니다).
constexpr uint8 LoadJunk[] = {0xDE, 0xAD, 0xBE, 0xEF};
constexpr StringView LoadFailedWarning = "Plume system {Asset} failed to load: {Error}";
constexpr StringView LoadNotActivatedWarning =
    "Effect component was not activated: Plume system {Asset} failed to load";
constexpr StringView LoadRequestWarning = "Plume system {Asset} could not be requested: {Error}";
// 실행 자료 읽기 실패 Error다(손상 compiled만 — IO 실패는 로더 오류라 읽지 않는다).
constexpr StringView LoadReadError =
    "Plume system {Asset} runtime data was not read: {Step} ({Error})";
// 손상 compiled 틀 Error다(4 byte라 compiled 판독기가 머리에서 멈춘다 — 단계 Error는 따로 내지
// 않는다).
constexpr StringView LoadCorruptError = "Compiled Plume system is corrupt: {Cause}";
constexpr StringView LoadSubObjectWarning =
    "Plume system {Asset} is not loaded: sub-object paths are not supported";
// 하위 객체 경로다(지원하지 않는 참조).
constexpr StringView LoadSubObjectPath = "Inner";
constexpr StringView LoadObjectFailedWarning =
    "Effect parameter {Name} object {Asset} failed to load ({Error})";
// 객체 override 차례(Thing·Mesh)와 그 로더 slot이다.
constexpr uint32 LoadThingOrder = 0;
constexpr uint32 LoadMeshOrder = 1;
constexpr uint32 LoadThingSlot = ComponentPlumeUserObjectSlotFirst + LoadThingOrder;
constexpr uint32 LoadMeshSlot = ComponentPlumeUserObjectSlotFirst + LoadMeshOrder;
// 포트 User 선언(User.Px)을 가진 시스템 패키지의 아래 값이다(9.10.7절 시험).
constexpr uint64 LoadPortLow = 6;
// 포트 시스템의 기본 User 객체 scale과 override 사본에 쓰는 scale이다(서로 다르다).
constexpr float LoadPortDefaultScale = 3.0f;
constexpr float LoadPortEditedScale = 7.0f;
constexpr StringView LoadPortUserObjectName = "UserPort";
// User 포트 이름(User. 앞부분 없이)·대소문자가 다른 같은 이름·시스템에 없는 이름이다.
constexpr StringView LoadPortShortName = "Px";
constexpr StringView LoadPortOtherCaseName = "user.px";
constexpr StringView LoadPortMissingName = "Missing";
// 첫 override 사본의 객체 이름(UserPort_<번호> — 가장 작은 빈 번호)과 시험 Warning이다.
constexpr StringView LoadPortFirstCopyName = "UserPort_0";
constexpr StringView LoadPortMismatchWarning =
    "Effect user port override {Name} does not match the system ({Error}); the default user port "
    "is used";
constexpr StringView LoadPortCountWarning =
    "Effect has {Names} user port override names for {Objects} objects";
constexpr StringView LoadPortNotOverriddenWarning =
    "Effect user port {Name} could not be overridden ({Error})";
// 리플렉션으로 지우는 override 이름 원소 경로다(객체 표와 길이가 어긋난다).
constexpr const char* LoadPortFirstNamePath = "userPortOverrideNames[0]";

// 포트 tick 그룹 시험(9.10.8절)의 패키지 id·tick 그룹 값이다. 기본 User 포트는 LateUpdate부터
// 요구하고, override 사본은 PostPhysics부터 요구하도록 고친다. 범위 밖 요구는 PreRender로
// clamp된다.
constexpr uint64 LoadTickPortLow = 9;
constexpr uint64 LoadTickFramelessLow = 11;
constexpr uint32 LoadTickOutOfRangeFirst = 7;
constexpr int32 LoadTickNoLast = -1;
constexpr StringView LoadTickConflictWarning =
    "Effect ports require conflicting phases {First} and {Last}; using {Phase}";

class CookLoadActor final : public Actor {
    ROCKS_NATIVE_TYPE(CookLoadActor, Actor, 0x6c1e4a92d7b35f08ull, 0xb2f07d18e94a6c35ull)

public:
    explicit CookLoadActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 처리기로 쿠킹한 시스템 패키지(id systemLow) byte다. corrupt면 compiled를 손상 byte로 두고 기본
// 처리기로 쓴다(로드 때 ReadPlumeSystemRuntimeData가 실패한다).
Array<uint8> LoadCookedSystem(Allocator& allocator, uint64 systemLow, bool corrupt,
                              bool objectUsers = false) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = systemLow;
    shape.callScript = false;
    shape.objectUsers = objectUsers;
    scene.Build(shape);
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    if (corrupt) {
        auto junk = scene.bulk.AddCopy(Span<const uint8>(LoadJunk));
        Need(static_cast<bool>(junk), "junk bulk failed");
        scene.At<PlumeSystem>(scene.system).compiled = junk.Value();
        DefaultCookProcessor fallback;
        Need(static_cast<bool>(scene.CookWith(fallback, out)), "corrupt cook failed");
    } else {
        SystemCookOpener opener;
        Need(static_cast<bool>(scene.Cook(out, &opener)), "system cook failed");
    }

    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// 포트 User 선언(User.Px)을 가진 시스템 패키지(id low) byte다. 기본 User 객체는 시스템 하위 Port
// 객체이고 fill(객체)이 속성을 정한다. tick이면 User.Px가 Tick 시험 포트 타입이고(입자 갱신이
// InitCount를 부른다), 아니면 시험 포트 타입이다(입자 갱신이 Scale을 부른다). currentFrame은 시스템
// requireCurrentFrameData다.
template <class Port, class Fill>
Array<uint8> LoadCookedUserPortSystem(Allocator& allocator, uint64 low, bool tick,
                                      bool currentFrame, Fill&& fill) noexcept {
    PortCookScene scene;
    Need(scene.ready, "port cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.userPort = true;
    shape.userTickPort = tick;
    scene.Build(shape);
    scene.At<PlumeSystem>(scene.system).requireCurrentFrameData = currentFrame;
    const ObjectHandle user = scene.NewInner<Port>(scene.system, LoadPortUserObjectName);
    fill(scene.At<Port>(user));
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        const ObjectHandle targets[1] = {user};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    Need(static_cast<bool>(scene.Cook(out, &opener)), "port system cook failed");
    Array<uint8> bytes(allocator);
    Need(bytes.TryAppend(out.sink.Bytes()).IsOk(), "copy failed");
    return bytes;
}

// 쿠킹 시스템 매니페스트·로더·AssetManager·World다. 파괴 순서: World(loader가 항목을 놓는다) →
// AssetManager Shutdown → AssetManager.
struct CookLoadRig {
    CookLoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterEnginePlumeTypes(modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(modules).IsOk() && names.Initialize().IsOk();
        auto token = RegisterNativeClass<CookLoadActor>(types);
        ready = ready && token.IsOk();
        if (token) {
            actorToken = token.Value();
            registeredToken = true;
        }

        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PlumeWorldSubsystem::Type();
    }

    ~CookLoadRig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        if (registeredToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister());
    }

    // 쿠킹 패키지 file을 매니페스트·IO 목록에 더한다(id 오름차순으로 부른다).
    bool AddFile(uint64 low, Array<uint8> file) noexcept {
        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (file.IsEmpty() || !added || !FillLoaderEntry(allocator, *added.Value(), file, low)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        // 경로는 실제 에셋 id로 만든다(LoaderPackagePath는 FixedId를 쓴다).
        return path.TryAppend(LoadCookedRoot).IsOk() && path.TryAppendAscii('/').IsOk() &&
               AppendCookedPackagePath(path, added.Value()->asset, added.Value()->packageHash)
                   .IsOk() &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    // 정상 시스템과 손상 시스템을 쓰고 AssetManager를 시작한다. ports면 포트 시스템도 쓰고
    // (9.10.7절 시험), tickPorts면 Tick 포트 시스템 둘을 쓴다(9.10.8절 시험).
    bool StartAssets(bool ports = false, bool tickPorts = false) noexcept {
        if (!ready ||
            !AddFile(SystemCookSystemLow,
                     LoadCookedSystem(allocator, SystemCookSystemLow, false)) ||
            !AddFile(LoadCorruptLow, LoadCookedSystem(allocator, LoadCorruptLow, true)) ||
            !AddFile(LoadObjectLow, LoadCookedSystem(allocator, LoadObjectLow, false, true))) {
            return false;
        }

        auto scale = [](float value) noexcept {
            return [value](PlumeFixturePort& port) noexcept { port.scale = value; };
        };
        auto tickFirst = [](uint32 first) noexcept {
            return [first](PlumeFixtureTickPort& port) noexcept {
                port.tickFirst = static_cast<int32>(first);
                port.tickLast = LoadTickNoLast;
            };
        };
        if (ports && !AddFile(LoadPortLow, LoadCookedUserPortSystem<PlumeFixturePort>(
                                               allocator, LoadPortLow, false, true,
                                               scale(LoadPortDefaultScale)))) {
            return false;
        }

        if (tickPorts &&
            (!AddFile(LoadTickPortLow, LoadCookedUserPortSystem<PlumeFixtureTickPort>(
                                           allocator, LoadTickPortLow, true, true,
                                           tickFirst(PlumeLateUpdatePhase))) ||
             !AddFile(LoadTickFramelessLow, LoadCookedUserPortSystem<PlumeFixtureTickPort>(
                                                allocator, LoadTickFramelessLow, true, false,
                                                tickFirst(PlumeLateUpdatePhase))))) {
            return false;
        }

        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = LoadCookedRoot;
        config.loader.runtimeProfile = LoadProfile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{LoadManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld() noexcept {
        WorldDesc desc;
        desc.name = "PlumeCookLoads";
        desc.context = {0x504c4c4f4144ull, 1};
        desc.timeStep = {LoadFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        // override 이름은 World name pool 이름이다(객체 override 시험).
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager).IsOk() &&
               world->BeginPlay().IsOk();
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 지연 Spawn한 actor에 효과 컴포넌트를 붙여 시스템(id와 하위 객체 경로)을 정하고
    // FinishSpawning한다(등록이 요청한다).
    ObjectHandle Spawn(AssetId system, StringView objectPath = StringView()) noexcept {
        return SpawnWith(system, objectPath, [](EffectComponent&) noexcept {});
    }

    // Spawn과 같고 등록 전(FinishSpawning 앞)에 before(효과)를 부른다.
    template <class Before>
    ObjectHandle SpawnWith(AssetId system, StringView objectPath, Before&& before) noexcept {
        auto spawned = world->SpawnActorDeferred<CookLoadActor>();
        Need(static_cast<bool>(spawned), "actor was not spawned");
        auto added = world->AddComponent<EffectComponent>(spawned.Value());
        Need(static_cast<bool>(added), "effect component was not added");
        bool set = false;
        Need(world->With<EffectComponent>(added.Value(),
                                          [&](EffectComponent& effect) noexcept {
                                              SoftObjectRef<PlumeSystem> reference(allocator);
                                              set =
                                                  reference.TryAssign(system, objectPath).IsOk() &&
                                                  effect.SetSystem(reference).IsOk();
                                              before(effect);
                                              return Result<void>::Success();
                                          })
                     .IsOk() &&
                 set,
             "system was not set");
        Need(world->FinishSpawning(spawned.Value()).IsOk(), "actor did not finish spawning");
        return added.Value();
    }

    template <class Function>
    void On(ObjectHandle component, Function&& function) noexcept {
        Need(world
                 ->With<EffectComponent>(component,
                                         [&](EffectComponent& effect) noexcept {
                                             function(effect);
                                             return Result<void>::Success();
                                         })
                 .IsOk(),
             "effect component was not reached");
    }

    // 효과 컴포넌트의 리플렉션 배열 원소를 지운다(Details·undo와 같은 길 — Apply가 다시 맞춘다).
    Result<void> RemovePath(ObjectHandle component, const char* text) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<EffectComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        return PathRemoveElement(world->Objects(), world->Access(), component, path.View());
    }

    // World Registry 포트 객체(override 사본)를 Port&로 고친다.
    template <class Port, class Function>
    void EditPort(ObjectHandle port, Function&& function) noexcept {
        Need(world
                 ->With<Port>(port,
                              [&](Port& value) noexcept {
                                  function(value);
                                  return Result<void>::Success();
                              })
                 .IsOk(),
             "port object was not reached");
    }

    bool IsActive(ObjectHandle component) noexcept {
        bool active = false;
        On(component, [&](EffectComponent& effect) noexcept {
            active = effect.IsActive() && !effect.Effect().IsNull();
        });
        return active;
    }

    const PlumeSystemRuntimeData* DataOf(ObjectHandle component) noexcept {
        const PlumeSystemRuntimeData* data = nullptr;
        On(component, [&](EffectComponent& effect) noexcept { data = effect.SystemData().Get(); });
        return data;
    }

    bool Tick() noexcept {
        return world->Tick(LoadFrameSeconds).IsOk();
    }

    ComponentAssetLoader& Loader() noexcept {
        return *world->GetSubsystem<ComponentAssetLoader>();
    }

    // id 패키지 파일의 IO 완료 오류를 둔다.
    bool FailIo(uint64 low, ErrorCode error) noexcept {
        for (usize index = 0; index < manifest.entries.Size(); ++index) {
            if (manifest.entries[index].asset == SystemCookId(low)) {
                TestPackageIo::File* file = io.FindFile(paths[index].View());
                if (file == nullptr) {
                    return false;
                }

                file->completeError = error;
                return true;
            }
        }

        return false;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registeredToken = false;
    NamePool names;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[2];
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 같은 쿠킹 시스템의 컴포넌트 둘은 준비 뒤 같은 공유 실행 자료를 받고, 자동 활성해 tick하면
// 인스턴스가 돈다.
TEST(PlumeSystemCookLoad_RoundTripSharesData) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    const ObjectHandle first = rig.Spawn(SystemCookId(SystemCookSystemLow));
    const ObjectHandle second = rig.Spawn(SystemCookId(SystemCookSystemLow));
    CHECK(rig.DataOf(first) == nullptr);
    REQUIRE(rig.Settle());
    const PlumeSystemRuntimeData* data = rig.DataOf(first);
    REQUIRE(data != nullptr);
    CHECK(rig.DataOf(second) == data);
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(first));
    CHECK(rig.IsActive(second));
}

// 시스템 패키지 IO 실패는 실패 통지와 로드 실패 표지다 — 자동 활성은 경고로 끝나고 대기에 머물지
// 않는다.
TEST(PlumeSystemCookLoad_IoFailureNotifies) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    REQUIRE(rig.FailIo(SystemCookSystemLow, ErrorCode::IoError));
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(SystemCookSystemLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadFailedWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
    CHECK(logs.Count(LogLevel::Error, LoadReadError) == 0);
}

// 손상된 compiled bulk는 형식 Error를 남기고 IO 실패와 같은 실패 경로다.
TEST(PlumeSystemCookLoad_CorruptCompiledNotifies) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadCorruptLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadFailedWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
    CHECK(logs.Count(LogLevel::Error, LoadCorruptError) == 1);
}

// 매니페스트에 없는 id는 요청이 바로 실패한다 — 경고와 실패 표지라 자동 활성이 대기에 머물지
// 않는다(PUD182).
TEST(PlumeSystemCookLoad_UnknownIdFailsSynchronously) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadMissingLow));
    CHECK(logs.Count(LogLevel::Warning, LoadRequestWarning) == 1);
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
}

// 하위 객체 경로 참조는 요청하지 않고 경고와 실패 표지다 — 자동 활성이 대기에 머물지 않는다
// (PUD182).
TEST(PlumeSystemCookLoad_SubObjectPathFails) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(SystemCookSystemLow), LoadSubObjectPath);
    CHECK(logs.Count(LogLevel::Warning, LoadSubObjectWarning) == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
}

// 객체 override 로드 왕복: 등록 전 Set은 등록이 연다. object 선언(Thing)은 아무 에셋이나 받아
// 준비되면 인스턴스 저장소 값이다. 준비 전 SetObject로 연 staticMesh 선언(Mesh)은 선언을 알게 되면
// StaticMesh 기대 타입으로 다시 열려 로더 실패 통지(Warning 한 번)와 기본 객체다. 시스템을
// resetOverrides로 바꾸면 lease와 실패 항목을 모두 놓는다.
TEST(PlumeSystemCookLoad_EffectObjectLoads) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const AssetId other = SystemCookId(SystemCookSystemLow);
    const ObjectHandle component =
        rig.SpawnWith(SystemCookId(LoadObjectLow), StringView(), [&](EffectComponent& effect) {
            SoftObjectRef<Object> reference(rig.allocator);
            REQUIRE(reference.TryAssign(other, StringView()));
            CHECK(effect.SetObject(SystemCookObjectThingName, reference));
            CHECK(effect.SetObject(SystemCookObjectMeshName, reference));
            CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Idle);
        });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Pending);
        CHECK(effect.ObjectLoadState(LoadMeshOrder) == EffectObjectLoad::Pending);
    });
    CHECK(rig.Loader().IsPending(component, LoadThingSlot));
    CHECK(rig.Loader().IsPending(component, LoadMeshSlot));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Ready);
        CHECK(effect.ObjectLoadState(LoadMeshOrder) == EffectObjectLoad::Failed);
        auto thing = effect.GetObject(SystemCookObjectThingName);
        REQUIRE(thing);
        CHECK(!thing.Value().IsNull());
        auto mesh = effect.GetObject(SystemCookObjectMeshName);
        REQUIRE(mesh);
        CHECK(mesh.Value().IsNull());
    });
    CHECK(rig.Loader().FindLease(component, LoadThingSlot) != nullptr);
    CHECK(logs.Count(LogLevel::Warning, LoadObjectFailedWarning) == 1);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        SoftObjectRef<PlumeSystem> next(rig.allocator);
        REQUIRE(next.TryAssign(other, StringView()));
        REQUIRE(effect.SetSystem(next, true));
        CHECK(effect.ParameterOverrideObjects().IsEmpty());
    });
    CHECK(rig.Loader().FindLease(component, LoadThingSlot) == nullptr);
    CHECK(!rig.Loader().IsPending(component, LoadThingSlot));
    CHECK(!rig.Loader().IsPending(component, LoadMeshSlot));
}

// DataPort User override(9.10.7절 개정 150 — UE OverrideParameters의 DI 사본): UserPortOverride는
// 시스템 기본 User 포트 객체를 컴포넌트 하위 객체(UserPort_0)로 복사해 돌려주고 그 실행 객체가 User
// 포트가 된다. 값을 고친 뒤 RefreshUserPort가 실행 객체를 바꾸고, ClearUserPortOverride가 기본
// User 포트로 돌린다. SetObject·GetObject는 DataPort 선언을 거절한다. 같은 이름의 다른 포트 class
// 시스템으로 바꾸면 Warning과 기본 User 포트이고(그동안 UserPortOverride는 TypeMismatch) 원래
// 시스템으로 돌아오면 override를 다시 쓴다.
// resetOverrides는 override를 지운다. 끈 컴포넌트는 바꾸기만 하고, 다시 만든 인스턴스는 override로
// 시작한다. 리플렉션으로 두 표의 길이가 어긋나면 Warning 한 번이다.
TEST(EnginePlume_PortUserOverride) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(true, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto settle = [&]() noexcept {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    };
    auto userScale = [&](ObjectHandle component) noexcept {
        float scale = PortCookNoScale;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            if (effect.UserPorts().Size() == 1 && effect.UserPorts()[0] != nullptr) {
                scale = PortCookRuntimeScale(*effect.UserPorts()[0]);
            }
        });
        return scale;
    };
    // User 포트 테이블이 시스템 기본 실행 객체인가다.
    auto usesDefault = [&](ObjectHandle component) noexcept {
        bool same = false;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            const PlumeSystemRuntimeData* data = effect.SystemData().Get();
            same = data != nullptr && data->userPorts.Size() == 1 &&
                   effect.UserPorts().Size() == 1 && effect.UserPorts()[0] == data->userPorts[0];
        });
        return same;
    };
    auto overridePort = [&](ObjectHandle component) noexcept {
        ObjectHandle port;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            auto made = effect.UserPortOverride(LoadPortShortName);
            REQUIRE(made);
            port = made.Value();
        });
        return port;
    };
    auto setSystem = [&](ObjectHandle component, uint64 low, bool resetOverrides) noexcept {
        rig.On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> reference(rig.allocator);
            REQUIRE(reference.TryAssign(SystemCookId(low), StringView()));
            CHECK(effect.SetSystem(reference, resetOverrides));
        });
    };

    // 준비 전에는 선언을 모른다(InvalidArgument).
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadPortLow));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::InvalidArgument);
        CHECK(effect.RefreshUserPort(LoadPortShortName).Error() == ErrorCode::InvalidArgument);
    });
    settle();
    REQUIRE(rig.IsActive(component));
    CHECK(usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);

    // 오류: 없는 이름 NotFound, 없는 override의 Refresh·Clear NotFound, SetObject·GetObject는
    // DataPort 선언을 거절한다(TypeMismatch — User 포트는 UserPortOverride).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortMissingName).Error() == ErrorCode::NotFound);
        CHECK(effect.RefreshUserPort(LoadPortShortName).Error() == ErrorCode::NotFound);
        CHECK(effect.ClearUserPortOverride(LoadPortShortName).Error() == ErrorCode::NotFound);
        CHECK(effect.SetObject(SystemCookUserPortName, SoftObjectRef<Object>(rig.allocator))
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetObject(SystemCookUserPortName).Error() == ErrorCode::TypeMismatch);
    });

    // 사본은 기본 값을 갖는 하위 객체 UserPort_0이고 그 실행 객체가 User 포트다. 두 번째 부름(User.
    // 앞부분·대소문자 무시)은 같은 객체다.
    const ObjectHandle first = overridePort(component);
    REQUIRE(!first.IsNull());
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto child = rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(),
                                                    LoadPortFirstCopyName);
        REQUIRE(child);
        CHECK(child.Value() == first);
        auto again = effect.UserPortOverride(LoadPortOtherCaseName);
        REQUIRE(again);
        CHECK(again.Value() == first);
    });
    CHECK(!usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.EditPort<PlumeFixturePort>(
        first, [](PlumeFixturePort& port) noexcept { CHECK(port.scale == LoadPortDefaultScale); });

    // 값을 고쳐도 실행 객체는 사본이라 그대로이고, RefreshUserPort가 바꾼다(도는 인스턴스는 다시
    // 초기화하고 계속 돈다).
    rig.EditPort<PlumeFixturePort>(
        first, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // Clear: 기본 User 포트로 돌아가고 사본은 Discard다. 다시 override하면 새 사본(기본 값)이다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ClearUserPortOverride(LoadPortShortName));
    });
    CHECK(usesDefault(component));
    CHECK(!rig.world->With<PlumeFixturePort>(first, [](PlumeFixturePort&) noexcept {}));
    const ObjectHandle second = overridePort(component);
    CHECK(second != first);
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.EditPort<PlumeFixturePort>(
        second, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    CHECK(userScale(component) == LoadPortEditedScale);

    // 같은 이름(User.Px)이 Tick 포트 class인 시스템: override가 맞지 않아 Warning 한 번과 기본 User
    // 포트다(override 객체는 남는다). 원래 시스템으로 돌아오면 override를 다시 쓴다.
    const uint32 mismatchBefore = logs.Count(LogLevel::Warning, LoadPortMismatchWarning);
    setSystem(component, LoadTickPortLow, false);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadPortMismatchWarning) == mismatchBefore + 1);
    CHECK(usesDefault(component));
    CHECK(rig.world->With<PlumeFixturePort>(second, [](PlumeFixturePort&) noexcept {}));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::TypeMismatch);
    });
    setSystem(component, LoadPortLow, false);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // resetOverrides는 override를 지운다(사본 Discard — 돌아와도 기본 값이다).
    setSystem(component, LoadTickPortLow, true);
    settle();
    CHECK(!rig.world->With<PlumeFixturePort>(second, [](PlumeFixturePort&) noexcept {}));
    setSystem(component, LoadPortLow, false);
    settle();
    CHECK(usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);

    // 끈 컴포넌트는 바꾸기만 하고 활성하지 않는다. 다시 만든 인스턴스는 override로 시작한다.
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.DeactivateImmediate(); });
    CHECK(!rig.IsActive(component));
    const ObjectHandle third = overridePort(component);
    rig.EditPort<PlumeFixturePort>(
        third, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    REQUIRE(rig.Tick());
    CHECK(!rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // Object 선언(User.Thing)은 User 포트가 아니다(TypeMismatch).
    const ObjectHandle objects = rig.Spawn(SystemCookId(LoadObjectLow));
    settle();
    rig.On(objects, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(SystemCookObjectThingName).Error() ==
              ErrorCode::TypeMismatch);
    });

    // 리플렉션으로 이름 원소를 지우면 객체 표와 길이가 어긋난다: Warning 한 번(다시 맞추기는 다시
    // 경고하지 않는다)과 기본 User 포트이고, 그동안 UserPortOverride는 CorruptData다.
    const uint32 countBefore = logs.Count(LogLevel::Warning, LoadPortCountWarning);
    REQUIRE(rig.RemovePath(component, LoadPortFirstNamePath));
    CHECK(logs.Count(LogLevel::Warning, LoadPortCountWarning) == countBefore + 1);
    CHECK(usesDefault(component));
    const uint32 notOverriddenBefore = logs.Count(LogLevel::Warning, LoadPortNotOverriddenWarning);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::CorruptData);
        effect.ReinitializeSystem();
    });
    CHECK(logs.Count(LogLevel::Warning, LoadPortNotOverriddenWarning) == notOverriddenBefore + 1);
    CHECK(logs.Count(LogLevel::Warning, LoadPortCountWarning) == countBefore + 1);
}

// 포트 tick 그룹(9.10.8절): UsePrerequisites phase는 포트 first까지 오르고(활성 때 인스턴스를 만든
// 뒤 다시 정한다), 포트가 바뀌면 프레임 경계에서 따라가며, 범위 밖 요구는 PreRender로 clamp한다.
// first > last면 활성 때 경고를 한 번 낸다(프레임마다 다시 보는 계산은 경고하지 않는다). 다른 tick
// 방식과 이번 프레임 데이터가 필요 없는 시스템은 포트 요구를 보지 않는다. 포트는 override 사본의
// tickFirst·tickLast를 고치고 RefreshUserPort로 바꾼다.
TEST(EnginePlume_PortTickGroups) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto settle = [&]() noexcept {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    };
    auto phaseOf = [&](ObjectHandle component) noexcept {
        uint32 phase = PlumePhaseCount;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            auto got = rig.world->GetSubsystem<PlumeWorldSubsystem>()->EffectPhase(effect.Effect());
            if (got) {
                phase = got.Value();
            }
        });
        return phase;
    };
    ObjectHandle port;
    auto refresh = [&](ObjectHandle component, int32 first, int32 last) noexcept {
        rig.EditPort<PlumeFixtureTickPort>(port, [&](PlumeFixtureTickPort& value) noexcept {
            value.tickFirst = first;
            value.tickLast = last;
        });
        rig.On(component, [&](EffectComponent& effect) noexcept {
            CHECK(effect.RefreshUserPort(LoadPortShortName));
        });
    };
    auto conflicts = [&]() noexcept {
        return logs.Count(LogLevel::Warning, LoadTickConflictWarning);
    };

    // 기본 User 포트가 LateUpdate부터 요구한다(부모가 없어 선행은 PrePhysics).
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadTickPortLow));
    settle();
    REQUIRE(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumeLateUpdatePhase);

    // override 사본(처음엔 기본과 같은 LateUpdate)을 PostPhysics부터로 고치면 프레임 경계에서
    // phase를 내린다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(SystemCookUserPortName);
        REQUIRE(made);
        port = made.Value();
    });
    REQUIRE(!port.IsNull());
    REQUIRE(rig.Tick());
    CHECK(phaseOf(component) == PlumeLateUpdatePhase);
    refresh(component, static_cast<int32>(PlumePostPhysicsPhase), LoadTickNoLast);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePostPhysicsPhase);

    // first > last: 프레임 계산은 경고하지 않고, 다시 만든 인스턴스의 활성이 한 번 경고한다.
    refresh(component, static_cast<int32>(PlumePreRenderPhase),
            static_cast<int32>(PlumePostPhysicsPhase));
    REQUIRE(rig.Tick());
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 0);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 1);

    // 범위 밖 first는 PreRender로 clamp한다(last 제한 없음 — 경고 없음).
    refresh(component, static_cast<int32>(LoadTickOutOfRangeFirst), LoadTickNoLast);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 1);

    // 다른 tick 방식은 포트 요구를 보지 않는다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetTickBehavior(EffectTickBehavior::ForceFirst));
    });
    CHECK(phaseOf(component) == PlumePrePhysicsPhase);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetTickBehavior(EffectTickBehavior::UsePrerequisites));
    });
    CHECK(phaseOf(component) == PlumePreRenderPhase);

    // 이번 프레임 데이터가 필요 없는 시스템은 포트가 LateUpdate를 요구해도 PrePhysics다.
    const ObjectHandle frameless = rig.Spawn(SystemCookId(LoadTickFramelessLow));
    settle();
    REQUIRE(rig.IsActive(frameless));
    CHECK(phaseOf(frameless) == PlumePrePhysicsPhase);
    CHECK(conflicts() == 1);
}

} // namespace rocks::plume_system_cook_load_test

#endif
