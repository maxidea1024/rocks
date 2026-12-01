#include <AssetRuntime/Tests/LoaderTestSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>

// 컴포넌트 에셋 로드 시험이다(Docs/Design/EngineRuntime 33.7절 — PH6c1). 쿠킹 StaticMesh 패키지를
// 손으로 돌리는 로더 IO·worker 위의 AssetManager로 읽고, World의 ComponentAssetLoader가 메시
// 컴포넌트에 로드 사본을 넣는다. 순서는 모두 시험이 정한다(Settle·Tick — 시간에 기대지 않는다).
namespace static_mesh_load_tests_file {

using namespace rocks;
using namespace rocks::asset_test;

constexpr double FrameSeconds = 1.0 / 60.0;
// 시험 메시 id다(FixedId 하위 값 — 매니페스트는 id 오름차순).
constexpr uint64 MeshA = 21;
constexpr uint64 MeshB = 22;
constexpr uint64 MeshC = 23;
// convex 정육면체 하나와 옆의 테이퍼드 캡슐을 가진 메시다(PhysicsModule 7.1.27절 — 원소
// transform이 convex를 위로 올린다).
constexpr uint64 MeshD = 24;
// convex bulk 참조(점·index)를 바꿔 넣은 손상 메시다(로드 실패).
constexpr uint64 MeshE = 25;
// 메시 기본 충돌 값 메시다(7.1.28절 — 시험 World 표는 비어 있다): F는 "Custom"·QueryOnly·
// WorldDynamic, G는 표에 없는 이름, H는 "Custom"·Pawn. 모두 ±HalfF 상자 충돌이다.
constexpr uint64 MeshF = 26;
constexpr uint64 MeshG = 27;
constexpr uint64 MeshH = 28;
// 매니페스트에 없는 id다.
constexpr uint64 MissingMesh = 99;
// 메시마다 다른 슬롯 수·반 크기로 어느 사본인지 가린다.
constexpr usize SlotsA = 2;
constexpr usize SlotsB = 3;
constexpr usize SlotsC = 1;
constexpr double HalfA = 10.0;
constexpr double HalfB = 20.0;
constexpr double HalfC = 30.0;
constexpr usize SlotsD = 1;
constexpr double HalfD = 15.0;
// MeshD convex 원소 transform의 위 이동(cm)이다. 굽힌 점의 윗면은 HalfD + ConvexLiftD다.
constexpr double ConvexLiftD = 5.0;
// MeshD 테이퍼드 캡슐 중심 x(원점 trace에 닿지 않는 옆)와 크기다.
constexpr double TaperedSideX = 200.0;
constexpr float TaperedRadiusD = 5.0f;
constexpr float TaperedLengthD = 10.0f;
constexpr usize SlotsE = 1;
constexpr usize SlotsF = 1;
constexpr double HalfF = 10.0;
// MeshG 기본 충돌 profile 이름이다(시험 World 표에 없다).
constexpr const char* MeshGProfile = "MeshProfile";
// 충돌 시험의 line trace 끝점 높이(메시보다 높고 낮게)와 hit 위치 허용치(Jolt float)다.
constexpr double TraceHeight = 100.0;
constexpr double HitTolerance = 1.0e-3;
// 변환 시험의 회전 반각(라디안 — yaw 45도, pitch 90도)과 쿼터니언 비교 허용치다.
constexpr double YawHalfRadians = math::DegreesToRadians(22.5);
constexpr double PitchHalfRadians = math::DegreesToRadians(45.0);
constexpr double QuatTolerance = 1.0e-12;

bool Near(const Quatd& value, const Quatd& expected) noexcept {
    return fabs(value.x - expected.x) <= QuatTolerance &&
           fabs(value.y - expected.y) <= QuatTolerance &&
           fabs(value.z - expected.z) <= QuatTolerance &&
           fabs(value.w - expected.w) <= QuatTolerance;
}
// 정육면체 꼭짓점 수다.
constexpr uint32 CubeCorners = 8;
// 재진입 시험이 통지 안에서 더 요청하는 slot 수다(표 rehash를 일으킬 만큼).
constexpr uint32 ReentrantSlots = 16;

class EmptyActor final : public Actor {
    ROCKS_NATIVE_TYPE(EmptyActor, Actor, 0x7a1c5e93d04b2f68ull, 0x91e2d4b7a36c5f08ull)

public:
    explicit EmptyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// loader를 직접 쓰는 시험 컴포넌트다(재진입 시험 — 33.3절 2).
class SlotProbe final : public Component {
    ROCKS_NATIVE_TYPE(SlotProbe, Component, 0x3be8a1f2c7d94056ull, 0xa4f17c29e05b6d83ull)

public:
    explicit SlotProbe(Allocator& allocator) noexcept : Component(allocator) {
    }
};

// Render 상태를 원하는 메시 컴포넌트다(사본이 들어가고 빠질 때 Render 다시 만들기를 센다 —
// 33.4절).
class RenderProbeMesh final : public StaticMeshComponent {
    ROCKS_NATIVE_TYPE(RenderProbeMesh, StaticMeshComponent, 0x5d02e9b7f1a46c38ull,
                      0xc8b3a5e10f7d2946ull)

public:
    explicit RenderProbeMesh(Allocator& allocator) noexcept : StaticMeshComponent(allocator) {
    }

    uint32 renderCreates = 0;

    // 물리가 받을 형상 원소 수다(BuildBodyGeometry 그대로). 원소가 있으면 첫 원소를 first에 쓴다.
    usize GeometryElements(BodyShapeElement& first, BodyShapeElement* last) const noexcept {
        SystemAllocator allocator;
        BodyGeometry geometry(allocator);
        if (!BuildBodyGeometry(geometry)) {
            return 0;
        }

        if (!geometry.IsEmpty()) {
            first = geometry.View()[0];
            if (last != nullptr) {
                *last = geometry.View()[geometry.Size() - 1];
            }
        }

        return geometry.Size();
    }

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override {
        return kind == SystemStateKind::Render || StaticMeshComponent::WantsSystemState(kind);
    }

    Result<void> CreateSystemState(SystemStateKind kind) noexcept override {
        if (kind == SystemStateKind::Render) {
            ++renderCreates;
            return Result<void>::Success();
        }

        return StaticMeshComponent::CreateSystemState(kind);
    }

    void DestroySystemState(SystemStateKind kind) noexcept override {
        if (kind != SystemStateKind::Render) {
            StaticMeshComponent::DestroySystemState(kind);
        }
    }
};

// 재진입 시험 통지 기록이다.
struct ProbeLog {
    uint32 notices = 0;
    uint32 leases = 0;
    // 참이면 slot 0 통지 안에서 slot 1..ReentrantSlots를 secondAsset으로 요청한다.
    bool requestMore = false;
    // 참이면 slot 0 통지 안에서 slot 0을 놓는다.
    bool releaseOwn = false;
    AssetId secondAsset;
    ErrorCode moreError = ErrorCode::None;
};

ProbeLog probeLog;

void OnProbeReady(const ComponentAssetReady& ready) noexcept {
    ++probeLog.notices;
    probeLog.leases += ready.lease != nullptr && ready.lease->IsValid() ? 1u : 0u;
    auto* loader = ready.world->GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || ready.slot != 0) {
        return;
    }

    if (probeLog.requestMore) {
        for (uint32 slot = 1; slot <= ReentrantSlots; ++slot) {
            auto requested = loader->Request(ready.component, slot, probeLog.secondAsset, TypeId{},
                                             &OnProbeReady);
            if (!requested) {
                probeLog.moreError = requested.Error();
            }
        }
    }

    if (probeLog.releaseOwn) {
        loader->Release(ready.component, 0);
    }
}

// 메시 컴포넌트의 로드 상태다.
struct MeshView {
    bool loaded = false;
    bool pending = false;
    usize slots = 0;
    Vec3d extent;
    // 컴포넌트 월드 bounds의 extent다(사본이 bounds를 갱신하는지 — 33.4절).
    Vec3d boundsExtent;
};

// 메시 로드 로그 범주의 Warning 수를 센다(33.4절 — 실패가 조용하지 않은지).
class MeshLoadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.category == "WorldIntegration.StaticMeshLoad") {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// Manual 모드 LogSystem에 MeshLoadWarnings를 붙인다(설치는 시험이 LogInstallScope로 한다). 앞
// 시험이 설치 밖에서 버린 기록의 알림은 버리는 설치 하나로 먼저 소비한다.
struct MeshLoadLogs {
    MeshLoadLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(warnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 쌓인 기록을 sink로 보낸 뒤 Warning 수다.
    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    MeshLoadWarnings warnings;
    LogSystem logs;
};

// 쿠킹 StaticMesh 장면·로더·AssetManager·World다. 파괴 순서: World(loader가 항목을 놓는다) →
// AssetManager Shutdown(늦은 callback은 닫힌 inbox에 온다) → AssetManager → source Registry.
struct LoadRig {
    LoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = RegisterWorldIntegrationTypes(modules).IsOk() && names.Initialize().IsOk();
        ready = ready && RegisterToken<EmptyActor>() && RegisterToken<SlotProbe>() &&
                RegisterToken<RenderProbeMesh>();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x534d4c4f41445352ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        ready = ready && source.Get() != nullptr;
        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PhysicsWorldSubsystem::Type();
    }

    ~LoadRig() noexcept {
        Close();
        source.Reset();
        for (usize index = 0; index < tokenCount; ++index) {
            CHECK(types.Unregister(tokens[index]).IsOk());
        }

        CHECK(modules.Unregister());
    }

    template <class T>
    bool RegisterToken() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // 메시 패키지 하나를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다(렌더 bounds 상자 ±half, 슬롯
    // slots개). id 오름차순으로 부른다.
    bool AddMesh(uint64 id, usize slots, double half) noexcept {
        ObjectRegistry& registry = *source;
        MemoryBulkSource bulk(allocator);
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = Make<StaticMesh>(registry, GeneratedType<StaticMesh>::Id(),
                                                   package.Value().Handle(), "");
        const bool filled =
            !mesh.IsNull() && WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) {
                value.renderData.box.min = Vec3d(-half, -half, -half);
                value.renderData.box.max = Vec3d(half, half, half);
                value.renderData.sphereRadius = half;
                if (id == MeshF || id == MeshG || id == MeshH) {
                    BodyCollisionDefaults& defaults = value.defaultCollision;
                    const StringView name =
                        id == MeshG ? StringView(MeshGProfile) : CustomCollisionProfileName;
                    if (!defaults.profileName.TryAssign(name)) {
                        return false;
                    }

                    defaults.collisionEnabled = id == MeshF ? CollisionEnabled::QueryOnly
                                                            : CollisionEnabled::QueryAndPhysics;
                    defaults.objectType =
                        id == MeshH ? CollisionChannel::Pawn : CollisionChannel::WorldDynamic;
                }

                if (!AddCollision(id, half, value.simpleCollision, bulk)) {
                    return false;
                }

                for (usize index = 0; index < slots; ++index) {
                    if (!registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots)) {
                        return false;
                    }
                }

                return true;
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8> file = Write(allocator, registry, package.Value().Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, root, id, added.Value()->packageSha256) &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    // 메시 단순 충돌이다(PhysicsModule 7.1.26·7.1.27절 시험): A는 ±half 상자, B는 반경 half 구, C는
    // 실린더 하나(아직 원소로 만들지 않는다 — body 없음·Warning), D는 ±half 정육면체 convex(bulk —
    // 원소 transform이 ConvexLiftD 올린다).
    bool AddCollision(uint64 id, double half, SimpleCollision& collision,
                      MemoryBulkSource& bulk) noexcept {
        if (id == MeshD || id == MeshE) {
            ConvexGeometry cube(allocator);
            for (uint32 corner = 0; corner < CubeCorners; ++corner) {
                const Vec3d point((corner & 1) != 0 ? half : -half,
                                  (corner & 2) != 0 ? half : -half,
                                  (corner & 4) != 0 ? half : -half);
                if (!cube.vertices.TryPushBack(point)) {
                    return false;
                }
            }

            CollisionConvex convex;
            convex.transform =
                Transform(Quatd::Identity(), Vec3d(0.0, 0.0, ConvexLiftD), Vec3d(1.0, 1.0, 1.0));
            if (!StoreConvexGeometry(cube, bulk, convex)) {
                return false;
            }

            if (id == MeshE) {
                // 점 참조와 index 참조를 바꿔 bulk 배치·검증이 실패하게 한다.
                const BulkDataRef vertices = convex.vertices;
                convex.vertices = convex.indices;
                convex.indices = vertices;
                return collision.convexes.TryPushBack(convex).IsOk();
            }

            CollisionTaperedCapsule tapered;
            tapered.center = Vec3d(TaperedSideX, 0.0, 0.0);
            tapered.radius0 = TaperedRadiusD;
            tapered.radius1 = TaperedRadiusD;
            tapered.length = TaperedLengthD;
            return collision.convexes.TryPushBack(convex).IsOk() &&
                   collision.taperedCapsules.TryPushBack(tapered).IsOk();
        }

        if (id == MeshA || id == MeshF || id == MeshG || id == MeshH) {
            CollisionBox box;
            box.size = Vec3d(half, half, half) * 2.0;
            return collision.boxes.TryPushBack(box).IsOk();
        }

        if (id == MeshB) {
            CollisionSphere sphere;
            sphere.radius = static_cast<float>(half);
            return collision.spheres.TryPushBack(sphere).IsOk();
        }

        return collision.cylinders.TryPushBack(CollisionCylinder{}).IsOk();
    }

    // 세 메시를 쓰고 AssetManager를 시작한다.
    bool StartAssets() noexcept {
        if (!ready || !AddMesh(MeshA, SlotsA, HalfA) || !AddMesh(MeshB, SlotsB, HalfB) ||
            !AddMesh(MeshC, SlotsC, HalfC) || !AddMesh(MeshD, SlotsD, HalfD) ||
            !AddMesh(MeshE, SlotsE, HalfD) || !AddMesh(MeshF, SlotsF, HalfF) ||
            !AddMesh(MeshG, SlotsF, HalfF) || !AddMesh(MeshH, SlotsF, HalfF)) {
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

        constexpr uint64 ManagerContextHigh = 0x534d4c4d47520000ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        managerConfig = config;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // Game World를 만들고 시작한다. withLoader면 ComponentAssetLoader를 넣고, bind면 manager에
    // 묶는다. withPhysics면 물리 장면(PhysicsWorldSubsystem)도 넣는다(loader와 함께만).
    bool StartWorld(bool withLoader = true, bool bind = true, bool withPhysics = false) noexcept {
        WorldDesc desc;
        desc.name = "MeshLoads";
        desc.context = {0x4d4c4f4144ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        if (withLoader) {
            desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, withPhysics ? 2 : 1);
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        if (!world->Initialize()) {
            return false;
        }

        if (withLoader && bind && !Loader()->BindManager(*manager)) {
            return false;
        }

        return world->BeginPlay().IsOk();
    }

    ComponentAssetLoader* Loader() const noexcept {
        return world->GetSubsystem<ComponentAssetLoader>();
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

    // 상주 단위 수다(lease를 놓고 Settle하면 0이 된다).
    usize ResidentUnits() noexcept {
        AssetManagerSnapshot snapshot(allocator);
        return manager->Describe(snapshot) ? snapshot.units.Size() : 0;
    }

    SoftObjectRef<StaticMesh> Soft(uint64 id) noexcept {
        SoftObjectRef<StaticMesh> value(allocator);
        if (id != 0) {
            CHECK(value.TryAssign(FixedId(id), {}));
        }

        return value;
    }

    // 지연 Spawn한 actor에 T를 붙여 메시(0이면 없음)를 정하고 FinishSpawning한다(등록이 요청한다).
    template <class T = StaticMeshComponent>
    bool Spawn(uint64 mesh, ObjectHandle& actor, ObjectHandle& component) noexcept {
        auto spawned = world->SpawnActorDeferred<EmptyActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<T>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        if (mesh != 0 && !SetMesh(component, mesh)) {
            return false;
        }

        return world->FinishSpawning(actor).IsOk();
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        const SoftObjectRef<StaticMesh> value = Soft(mesh);
        return world
            ->With<StaticMeshComponent>(
                component,
                [&](StaticMeshComponent& target) noexcept { return target.SetStaticMesh(value); })
            .IsOk();
    }

    MeshView View(ObjectHandle component) noexcept {
        auto viewed =
            world->With<StaticMeshComponent>(component, [](StaticMeshComponent& target) noexcept {
                MeshView view;
                view.loaded = target.HasLoadedMeshInfo();
                view.pending = target.IsMeshLoadPending();
                view.slots = target.NumMaterials();
                view.extent = target.LoadedMeshInfo().bounds.boxExtent;
                view.boundsExtent = target.Bounds().boxExtent;
                return view;
            });
        return viewed ? viewed.Value() : MeshView{};
    }

    // 컴포넌트가 물리에 줄 형상 원소 수다(RenderProbeMesh만 — 첫 원소를 first에).
    usize Elements(ObjectHandle component, BodyShapeElement& first,
                   BodyShapeElement* last = nullptr) noexcept {
        auto counted =
            world->With<RenderProbeMesh>(component, [&](RenderProbeMesh& target) noexcept {
                return target.GeometryElements(first, last);
            });
        return counted ? counted.Value() : 0;
    }

    // 컴포넌트에 물리 body가 있는지다.
    bool HasBody(ObjectHandle component) noexcept {
        auto body =
            world->With<StaticMeshComponent>(component, [](StaticMeshComponent& target) noexcept {
                return !target.PhysicsBody().IsNull();
            });
        return body && body.Value();
    }

    // 원점 위에서 아래로 line trace해 가장 가까운 hit를 쓴다(정적·동적 object type).
    bool TraceDown(HitResult& hit) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                       CollisionObjectTypeBit(CollisionChannel::WorldDynamic));
        return LineTraceFirst(*world, Vec3d(0.0, 0.0, TraceHeight), Vec3d(0.0, 0.0, -TraceHeight),
                              filter, QueryParams{}, hit);
    }

    bool Playing(ObjectHandle actor) noexcept {
        auto state = world->GetActorState(actor);
        return state && state.Value() == ActorState::Playing;
    }

    // World를 먼저 끝낸다(loader 항목 해제). 두 번째 호출은 World 부분 무동작이다.
    void CloseWorld() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }
    }

    void Close() noexcept {
        CloseWorld();
        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[3]{};
    usize tokenCount = 0;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    StringView root = "cooked";
    TestPackageIo io;
    TestLoaderWorker worker;
    AssetManagerConfig managerConfig;
    UniquePtr<AssetManager> manager;
    // [0] loader, [1] 물리 장면(StartWorld의 withPhysics).
    WorldSubsystemType subsystemTypes[2];
    UniquePtr<World> world;
    bool ready = false;
};

// 33.7절 1: 등록 요청 → 대기 동안 Actor 시작 안 함 → Pump 뒤 사본(슬롯 수·확장 bounds)·FindLease →
// 다음 프레임에 시작.
TEST(MeshLoad_RequestAppliesCopyAndDelaysStart) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    CHECK(rig.View(mesh).pending && !rig.View(mesh).loaded);
    CHECK(rig.View(mesh).boundsExtent.x == 0.0);
    CHECK(rig.Loader()->IsPending(mesh, StaticMeshComponent::StaticMeshAssetSlot));
    CHECK(rig.Loader()->Stats().requests == 1 && rig.Loader()->Stats().pending == 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(!rig.Playing(actor) && rig.world->Stats().waitingToStart == 1);

    REQUIRE(rig.Settle());
    const MeshView view = rig.View(mesh);
    CHECK(view.loaded && !view.pending && view.slots == SlotsA);
    CHECK(view.extent.x == HalfA && view.extent.y == HalfA && view.extent.z == HalfA);
    CHECK(view.boundsExtent.x == HalfA && view.boundsExtent.z == HalfA);
    const AssetLease* lease =
        rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot);
    REQUIRE(lease != nullptr);
    CHECK(lease->Asset() == FixedId(MeshA));
    CHECK(rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor) && rig.world->Stats().waitingToStart == 0);
    CHECK(rig.ResidentUnits() > 0);
}

// 33.7절 2: A 대기 중 B로 바꾸면 A 통지를 버리고 B만, B 준비 뒤 C로 바꾸면 사본을 지우고 C 통지에서
// 다시, null이면 사본·대기·lease 없음.
TEST(MeshLoad_ReplaceDiscardsStaleNotice) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(rig.View(mesh).pending && rig.Loader()->Stats().pending == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsB);
    CHECK(rig.Loader()->Stats().staleNotices >= 1);

    REQUIRE(rig.SetMesh(mesh, MeshC));
    CHECK(!rig.View(mesh).loaded && rig.View(mesh).pending);
    CHECK(rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsC);
    CHECK(rig.View(mesh).extent.x == HalfC);

    REQUIRE(rig.SetMesh(mesh, 0));
    CHECK(!rig.View(mesh).loaded && !rig.View(mesh).pending);
    CHECK(rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// 33.7절 3: 컴포넌트 파괴는 lease를 놓는다(Settle 뒤 상주 0). 대기 중 파괴는 늦은 통지가
// 무동작이다.
TEST(MeshLoad_ReleaseOnDestroy) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle loadedActor;
    ObjectHandle loadedMesh;
    REQUIRE(rig.Spawn(MeshA, loadedActor, loadedMesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(loadedMesh).loaded);
    ObjectHandle pendingActor;
    ObjectHandle pendingMesh;
    REQUIRE(rig.Spawn(MeshB, pendingActor, pendingMesh));
    REQUIRE(rig.world->DestroyComponent(loadedMesh));
    REQUIRE(rig.world->DestroyActor(pendingActor));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
    const uint64 staleBefore = rig.Loader()->Stats().staleNotices;
    REQUIRE(rig.Settle());
    // 대기 중 놓은 B 티켓의 Cancelled가 늦은 통지로 버려진다.
    CHECK(rig.Loader()->Stats().staleNotices > staleBefore);
    CHECK(rig.ResidentUnits() == 0);
}

// 33.7절 4: 매니페스트에 없는 id는 요청 오류(대기 없음, 바로 시작), IO 오류는 실패 통지(대기 해제,
// 사본 없음, 시작).
TEST(MeshLoad_FailuresDoNotBlockStart) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle missingActor;
    ObjectHandle missingMesh;
    REQUIRE(rig.Spawn(MissingMesh, missingActor, missingMesh));
    CHECK(!rig.View(missingMesh).pending && !rig.View(missingMesh).loaded);
    CHECK(rig.Loader()->Stats().requests == 0);
    CHECK(logs.Warnings() == 1);

    TestPackageIo::File* file = rig.io.FindFile(rig.paths[1].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::CorruptData;
    ObjectHandle brokenActor;
    ObjectHandle brokenMesh;
    REQUIRE(rig.Spawn(MeshB, brokenActor, brokenMesh));
    CHECK(rig.View(brokenMesh).pending);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(missingActor) && !rig.Playing(brokenActor));
    REQUIRE(rig.Settle());
    CHECK(!rig.View(brokenMesh).pending && !rig.View(brokenMesh).loaded);
    CHECK(rig.Loader()->Stats().failed == 1 && rig.Loader()->Stats().held == 0);
    CHECK(logs.Warnings() == 2);
    CHECK(rig.Loader()->FindLease(brokenMesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(brokenActor));
}

// 33.7절 5: loader 없는 World·묶이지 않은 loader는 요청하지 않고 대기도 없다. 다른 manager 묶기는
// AlreadyExists, 같은 manager는 성공.
TEST(MeshLoad_NoLoaderOrUnboundLoader) {
    {
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(false));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn(MeshA, actor, mesh));
        CHECK(!rig.View(mesh).pending);
        REQUIRE(rig.world->Tick(FrameSeconds));
        CHECK(rig.Playing(actor));
    }

    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, false));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    CHECK(!rig.View(mesh).pending && rig.Loader()->Manager() == nullptr);
    CHECK(rig.Loader()->Stats().requests == 0);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor));

    REQUIRE(rig.Loader()->BindManager(*rig.manager));
    CHECK(rig.Loader()->BindManager(*rig.manager));
    AssetManager other(rig.managerConfig);
    auto rebound = rig.Loader()->BindManager(other);
    CHECK(!rebound && rebound.Error() == ErrorCode::AlreadyExists);
    // 묶은 뒤 바꾼 메시는 요청한다.
    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(rig.View(mesh).pending);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsB);
}

// 33.7절 9: 하위 객체 경로 참조는 요청하지 않는다(Warning, 대기 없음, Actor 바로 시작 — 33.6절).
TEST(MeshLoad_SubObjectPathIsNotRequested) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.world
                ->With<StaticMeshComponent>(
                    mesh,
                    [&](StaticMeshComponent& target) noexcept {
                        SoftObjectRef<StaticMesh> value(rig.allocator);
                        if (auto set = value.TryAssign(FixedId(MeshA), "Sub"); !set) {
                            return set;
                        }

                        return target.SetStaticMesh(value);
                    })
                .IsOk());
    CHECK(!rig.View(mesh).pending && !rig.View(mesh).loaded);
    CHECK(rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == 0);
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor));
    REQUIRE(rig.Settle());
    CHECK(!rig.View(mesh).loaded);
}

// 33.7절 6: 준비된 항목과 대기 항목이 있는 채 World를 끝내고 Pump하면 늦은 callback이 무동작이고
// 상주 단위 0이다.
TEST(MeshLoad_WorldEndWithPendingRequest) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    ObjectHandle loadedActor;
    ObjectHandle loadedMesh;
    REQUIRE(rig.Spawn(MeshC, loadedActor, loadedMesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(loadedMesh).loaded);
    REQUIRE(rig.SetMesh(mesh, MeshB));
    REQUIRE(rig.View(mesh).pending && rig.Loader()->Stats().held >= 1);
    rig.CloseWorld();
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// 33.7절 7: 통지 함수 안에서 다른 slot을 여럿 요청해도(표 rehash) lease가 항목으로 돌아가고, 통지
// 안에서 자기 slot을 놓으면 lease가 놓인다.
TEST(MeshLoad_ReentrantRequestsInsideNotice) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    probeLog = ProbeLog{};
    probeLog.requestMore = true;
    probeLog.secondAsset = FixedId(MeshB);
    ObjectHandle actor;
    ObjectHandle probe;
    REQUIRE(rig.Spawn<SlotProbe>(0, actor, probe));
    ComponentAssetLoader& loader = *rig.Loader();
    REQUIRE(
        loader.Request(probe, 0, FixedId(MeshA), GeneratedType<StaticMesh>::Id(), &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.moreError == ErrorCode::None);
    CHECK(probeLog.notices == 1 + ReentrantSlots && probeLog.leases == 1 + ReentrantSlots);
    const AssetLease* first = loader.FindLease(probe, 0);
    REQUIRE(first != nullptr);
    CHECK(first->Asset() == FixedId(MeshA));
    for (uint32 slot = 1; slot <= ReentrantSlots; ++slot) {
        const AssetLease* more = loader.FindLease(probe, slot);
        CHECK(more != nullptr && more->Asset() == FixedId(MeshB));
    }

    CHECK(loader.Stats().held == 1 + ReentrantSlots);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().held == 0);

    probeLog = ProbeLog{};
    probeLog.releaseOwn = true;
    REQUIRE(loader.Request(probe, 0, FixedId(MeshC), TypeId{}, &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.notices == 1 && probeLog.leases == 1);
    CHECK(loader.FindLease(probe, 0) == nullptr && loader.Stats().held == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
    // 기대 타입이 다르면 실패 통지다(메시를 Package 타입으로 요청 — TypeMismatch).
    probeLog = ProbeLog{};
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), GeneratedType<Package>::Id(), &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.notices == 1 && probeLog.leases == 0 && loader.Stats().failed == 1);
    auto invalid = loader.Request(probe, 0, AssetId{}, TypeId{}, &OnProbeReady);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

// 33.7절 8: 사본을 넣고 지울 때 Render 다시 만들기 표시가 선다(다음 Tick의 갱신 지점에 다시
// 만든다).
TEST(MeshLoad_CopyMarksRenderState) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshA, actor, mesh));
    auto creates = [&]() noexcept {
        auto counted = rig.world->With<RenderProbeMesh>(
            mesh, [](RenderProbeMesh& probe) noexcept { return probe.renderCreates; });
        return counted ? counted.Value() : 0u;
    };
    REQUIRE(rig.world->Tick(FrameSeconds));
    const uint32 registered = creates();
    CHECK(registered == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(creates() == registered + 1);
    REQUIRE(rig.SetMesh(mesh, 0));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(creates() == registered + 2);
}

// PhysicsModule 7.1.26절: 메시 단순 충돌이 UE 생성 순서(구·상자·캡슐·테이퍼드 캡슐)와 값으로
// 원소가 된다. convex·실린더는 미룬 수로 센다. 다시 읽으면 앞 값을 비운다.
TEST(MeshCollision_ReadConvertsSimpleShapes) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    mesh.complexity = CollisionComplexity::SimpleAsComplex;
    // 넣는 순서를 원소 순서와 다르게 해 종류별 순서임을 본다.
    CollisionTaperedCapsule tapered;
    tapered.center = Vec3d(0.0, 0.0, 5.0);
    tapered.radius0 = 2.0f;
    tapered.radius1 = 3.0f;
    tapered.length = 10.0f;
    tapered.collisionEnabled = CollisionEnabled::QueryOnly;
    REQUIRE(mesh.simpleCollision.taperedCapsules.TryPushBack(tapered));
    CollisionCapsule capsule;
    capsule.radius = 4.0f;
    capsule.length = 6.0f;
    capsule.rotation = Rotator<double>(90.0, 0.0, 0.0);
    capsule.contributeToMass = false;
    REQUIRE(mesh.simpleCollision.capsules.TryPushBack(capsule));
    CollisionBox box;
    box.center = Vec3d(1.0, 2.0, 3.0);
    box.rotation = Rotator<double>(0.0, 45.0, 0.0);
    box.size = Vec3d(2.0, 4.0, 6.0);
    REQUIRE(mesh.simpleCollision.boxes.TryPushBack(box));
    CollisionSphere sphere;
    sphere.center = Vec3d(7.0, 0.0, 0.0);
    sphere.radius = 5.0f;
    REQUIRE(mesh.simpleCollision.spheres.TryPushBack(sphere));
    REQUIRE(mesh.simpleCollision.cylinders.TryPushBack(CollisionCylinder{}));

    StaticMeshLoadInfo info(allocator);
    REQUIRE(ReadStaticMeshLoadInfo(mesh, nullptr, info));
    REQUIRE(info.collisionElements.Size() == 4);
    const BodyShapeElement& first = info.collisionElements[0];
    CHECK(first.kind == BodyGeometryKind::Sphere && first.radius == 5.0 &&
          first.center == Vec3d(7.0, 0.0, 0.0));
    const BodyShapeElement& second = info.collisionElements[1];
    CHECK(second.kind == BodyGeometryKind::Box && second.halfExtent == Vec3d(1.0, 2.0, 3.0) &&
          second.center == Vec3d(1.0, 2.0, 3.0));
    // yaw 45도 = Z축 회전(UE FRotator::Quaternion — Z = sin(22.5도), W = cos(22.5도)).
    CHECK(Near(second.rotation, Quatd(0.0, 0.0, sin(YawHalfRadians), cos(YawHalfRadians))));
    // 캡슐 반높이는 반구 포함(6/2 + 4)이다.
    const BodyShapeElement& third = info.collisionElements[2];
    CHECK(third.kind == BodyGeometryKind::Capsule && third.radius == 4.0 &&
          third.halfHeight == 7.0 && !third.contributeToMass);
    // pitch 90도 = Y축 회전(UE FRotator::Quaternion — Y = −sin(45도), W = cos(45도)).
    CHECK(Near(third.rotation, Quatd(0.0, -sin(PitchHalfRadians), 0.0, cos(PitchHalfRadians))));
    // 테이퍼드 캡슐 반높이는 (10 + 2 + 3)/2다.
    const BodyShapeElement& fourth = info.collisionElements[3];
    CHECK(fourth.kind == BodyGeometryKind::TaperedCapsule && fourth.radius == 2.0 &&
          fourth.radius1 == 3.0 && fourth.halfHeight == 7.5 &&
          fourth.center == Vec3d(0.0, 0.0, 5.0));
    CHECK(fourth.collisionEnabled == CollisionEnabled::QueryOnly && fourth.contributeToMass);
    CHECK(info.deferredConvexes == 0 && info.deferredCylinders == 1);
    CHECK(info.complexity == CollisionComplexity::SimpleAsComplex);

    // convex가 있는데 package가 없으면 거부한다(Release는 convex를 읽지 않아 미룬 형상이다).
    StaticMesh convexMesh(allocator);
    REQUIRE(convexMesh.simpleCollision.convexes.TryPushBack(CollisionConvex{}));
    auto withoutPackage = ReadStaticMeshLoadInfo(convexMesh, nullptr, info);
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(withoutPackage && info.deferredConvexes == 1);
    } else {
        CHECK(!withoutPackage && withoutPackage.Error() == ErrorCode::InvalidArgument);
    }

    StaticMesh empty(allocator);
    REQUIRE(ReadStaticMeshLoadInfo(empty, nullptr, info));
    CHECK(info.collisionElements.IsEmpty() && info.deferredCylinders == 0);
    CHECK(info.complexity == CollisionComplexity::Default);
}

// PhysicsModule 7.1.26절: 물리 장면 World에서 로드 대기 동안 형상 원소·body가 없고, 통지 뒤 사본
// 원소(BuildBodyGeometry)로 body가 생겨 line trace가 맞는다. 다른 메시로 바꾸면 통지 전 body가
// 없어지고 뒤에 새 형상이 된다. 지원 원소가 없는 메시는 body가 없고 미룬 형상 Warning이 하나다.
// 메시를 비우면 원소·body가 없다.
TEST(MeshCollision_LoadCreatesAndReplacesBody) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshA, actor, mesh));
    HitResult hit;
    BodyShapeElement first;
    CHECK(rig.Elements(mesh, first) == 0);
    CHECK(!rig.HasBody(mesh) && !rig.TraceDown(hit));

    REQUIRE(rig.Settle());
    REQUIRE(rig.Elements(mesh, first) == 1);
    CHECK(first.kind == BodyGeometryKind::Box && first.halfExtent == Vec3d(HalfA, HalfA, HalfA));
    CHECK(rig.HasBody(mesh));
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfA) <= HitTolerance && hit.component == mesh);

    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(!rig.HasBody(mesh) && !rig.TraceDown(hit));
    REQUIRE(rig.Settle());
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfB) <= HitTolerance);

    const uint32 before = logs.Warnings();
    REQUIRE(rig.SetMesh(mesh, MeshC));
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && !rig.HasBody(mesh) && !rig.TraceDown(hit));
    CHECK(rig.Elements(mesh, first) == 0);
    CHECK(logs.Warnings() == before + 1);

    REQUIRE(rig.SetMesh(mesh, MeshB));
    REQUIRE(rig.Settle());
    REQUIRE(rig.HasBody(mesh));
    REQUIRE(rig.SetMesh(mesh, 0));
    CHECK(rig.Elements(mesh, first) == 0 && !rig.HasBody(mesh) && !rig.TraceDown(hit));
}

// PhysicsModule 7.1.27절: convex 메시는 패키지 bulk에서 점을 읽어 원소 transform을 구운 hull
// body가 된다(윗면 = HalfD + ConvexLiftD). convex는 테이퍼드 캡슐 뒤 원소다(UE CreateGeometry
// 순서). Release 구성은 실행 중 hull을 만들지 않아 테이퍼드 캡슐만 남고 미룬 형상 Warning이다.
TEST(MeshCollision_ConvexFromPackageBulk) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshD, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(mesh).loaded);
    HitResult hit;
    BodyShapeElement first;
    BodyShapeElement last;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(rig.Elements(mesh, first) == 1 && first.kind == BodyGeometryKind::TaperedCapsule);
        CHECK(logs.Warnings() == before + 1);
        return;
    }

    REQUIRE(rig.Elements(mesh, first, &last) == 2);
    CHECK(first.kind == BodyGeometryKind::TaperedCapsule);
    REQUIRE(last.kind == BodyGeometryKind::Convex && last.convex);
    CHECK(last.convex->points.Size() == CubeCorners);
    CHECK(last.convex->points[CubeCorners - 1] == Vec3d(HalfD, HalfD, HalfD + ConvexLiftD));
    CHECK(rig.HasBody(mesh) && logs.Warnings() == before);
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - (HalfD + ConvexLiftD)) <= HitTolerance);
}

// PhysicsModule 7.1.27절: convex bulk가 손상된 메시는 로드 실패다(원소·body 없음). 손상 원인
// Warning과 로드 실패 Warning이 하나씩이다. Release 구성은 convex를 읽지 않아 미룬 형상 Warning
// 하나다.
TEST(MeshCollision_ConvexCorruptBulkFails) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshE, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    BodyShapeElement first;
    CHECK(rig.Elements(mesh, first) == 0 && !rig.HasBody(mesh));
    constexpr uint32 ExpectedWarnings = ROCKS_BUILD_RELEASE != 0 ? 1 : 2;
    CHECK(logs.Warnings() == before + ExpectedWarnings);
}

// PhysicsModule 7.1.28절(UE UpdateCollisionFromStaticMesh): useDefaultCollision 컴포넌트는 사본이
// 들어오면 메시 기본 충돌 값을 자기 값으로 들인다(body object type이 바뀌어 질의 필터가 가른다).
// 끈 컴포넌트는 자기 값이다. 들인 값은 자기 값이라 사용자 지정 setter가 그 값에서 출발한다(표지는
// 그대로). 표에 없는 메시 이름은 그 이름과 자기 값이다. 로드 뒤 켠 표지는 다음 사본
// 때 적용한다. profile 이름 setter는 표지를 끈다.
TEST(MeshCollision_UseDefaultCollisionCopiesMeshValues) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[3];
    ObjectHandle meshes[3];
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(rig.Spawn<RenderProbeMesh>(MeshF, actors[index], meshes[index]));
        const bool use = index != 1;
        REQUIRE(rig.world->With<StaticMeshComponent>(
            meshes[index],
            [&](StaticMeshComponent& target) noexcept { target.SetUseDefaultCollision(use); }));
    }

    REQUIRE(rig.Settle());
    const auto resolve = [&](ObjectHandle component, ResolvedCollision& out,
                             String& name) noexcept {
        auto done = rig.world->With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& target) noexcept {
                auto resolved = target.TryResolveCollision();
                if (!resolved || !name.TryAssign(target.CollisionProfileName())) {
                    return false;
                }

                out = resolved.Value();
                return true;
            });
        return done && done.Value();
    };
    const auto traceOnly = [&](CollisionChannel channel, HitResult& hit) noexcept {
        return LineTraceFirst(*rig.world, Vec3d(0.0, 0.0, TraceHeight),
                              Vec3d(0.0, 0.0, -TraceHeight),
                              QueryFilter::ByObjectTypes(CollisionObjectTypeBit(channel)), {}, hit);
    };

    ResolvedCollision resolved;
    String name(rig.allocator);
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(name.View() == StringView(CustomCollisionProfileName));
    CHECK(resolved.objectType == CollisionChannel::WorldDynamic);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::WorldStatic);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryAndPhysics);
    HitResult hit;
    REQUIRE(traceOnly(CollisionChannel::WorldDynamic, hit));
    CHECK(hit.component == meshes[0] || hit.component == meshes[2]);
    REQUIRE(traceOnly(CollisionChannel::WorldStatic, hit));
    CHECK(hit.component == meshes[1]);

    // 들인 값에서 출발하는 사용자 지정 setter(UE: 인스턴스 값을 바꾼다).
    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[0], [](StaticMeshComponent& target) noexcept {
            return target.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
                   target.UsesDefaultCollision();
        }));
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::PhysicsBody);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);

    // 표에 없는 메시 이름: 그 이름, 자기 값(PhysicsBody·QueryOnly) 그대로.
    REQUIRE(rig.SetMesh(meshes[0], MeshG) && rig.Settle());
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(name.View() == StringView(MeshGProfile));
    CHECK(resolved.objectType == CollisionChannel::PhysicsBody);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);

    // 로드 뒤 켠 표지는 다음 사본 때 적용한다.
    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[1], [](StaticMeshComponent& target) noexcept {
            target.SetUseDefaultCollision(true);
        }));
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::WorldStatic);
    REQUIRE(rig.SetMesh(meshes[1], MeshH) && rig.Settle());
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::Pawn);

    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[2], [](StaticMeshComponent& target) noexcept {
            return target.SetCollisionProfileName("Pawn").IsOk() && !target.UsesDefaultCollision();
        }));
    REQUIRE(resolve(meshes[2], resolved, name));
    CHECK(name.View() == StringView("Pawn"));
}

} // namespace static_mesh_load_tests_file
