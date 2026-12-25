#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/SoftObjectRef.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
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
// 놓는다. 순서는 모두 시험이 정한다(Settle·Tick).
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

// 쿠킹 시스템 매니페스트·로더·AssetManager·World다. 파괴 순서: World(loader가 항목을 놓는다) →
// AssetManager Shutdown → AssetManager.
struct CookLoadRig {
    CookLoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterEnginePlumeTypes(modules).IsOk() &&
                names.Initialize().IsOk();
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

    // 정상 시스템과 손상 시스템을 쓰고 AssetManager를 시작한다.
    bool StartAssets() noexcept {
        if (!ready ||
            !AddFile(SystemCookSystemLow,
                     LoadCookedSystem(allocator, SystemCookSystemLow, false)) ||
            !AddFile(LoadCorruptLow, LoadCookedSystem(allocator, LoadCorruptLow, true)) ||
            !AddFile(LoadObjectLow, LoadCookedSystem(allocator, LoadObjectLow, false, true))) {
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

} // namespace rocks::plume_system_cook_load_test

#endif
