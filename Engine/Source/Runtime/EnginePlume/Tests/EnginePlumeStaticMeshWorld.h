#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Base/Types.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

#include "../Private/EnginePlumeVariables.h"
#include "../Private/StaticMeshPortInstanceData.h"
#include "../Private/StaticMeshPortRuntime.h"
#include "../Private/StaticMeshPortSettings.h"
#include "EnginePlumeTestSupport.h"

#include <string.h>

// StaticMesh 포트 World 시험 틀이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "World(찾기·tick)"). 쿠킹한 메시 패키지를 손으로 돌리는
// 로더(매니페스트·IO·worker)에 넣고 AssetManager와
// World(ComponentAssetLoader·PlumeWorldSubsystem)를 만든다. 효과는 PlumeWorldSubsystem::AddEffect로
// 더하고 소유 컴포넌트는 시험이 고른 장면 컴포넌트다(붙은 부모 찾기의 시작). 포트 실행 객체는 그
// 인스턴스에 직접 붙인다(MeshPortInstance).
namespace rocks::engine_plume_static_mesh_world_test {

using namespace rocks::asset_test;
using namespace rocks::engine_plume_test;
using namespace static_mesh_lod_test_support;

inline constexpr double WorldFrameSeconds = 1.0 / 60.0;
inline constexpr float WorldFrameSecondsFloat = 1.0f / 60.0f;
inline constexpr StringView WorldCookedRoot = "cooked";
inline constexpr StringView WorldProfile = "Windows";
inline constexpr uint64 WorldManagerContextHigh = 0x504c534d4d475200ull;
inline constexpr uint64 WorldSourceContextHigh = 0x504c534d53524300ull;

// 메시 패키지 id(아래 값 — 오름차순)다. ThreeLods: 사각형 3·2·1개 LOD 셋(정점 12·8·4). MinLod1:
// 같은 LOD 셋에 최소 LOD 1. OneQuad: 사각형 하나 LOD(정점 4). NoVertices: 정점 수는 있고 정점
// byte가 없는 LOD(정점 없이 쿠킹). PolyteOnly: Polyte 데이터만 있고 렌더 LOD가 없다. Missing은
// 매니페스트에 없다.
inline constexpr uint64 MeshThreeLods = 41;
inline constexpr uint64 MeshMinLod1 = 42;
inline constexpr uint64 MeshOneQuad = 43;
inline constexpr uint64 MeshNoVertices = 44;
inline constexpr uint64 MeshPolyteOnly = 45;
inline constexpr uint64 MeshMissing = 46;
inline constexpr uint32 QuadCorners = 4;
inline constexpr uint32 QuadIndices = 6;
inline constexpr uint32 MaxQuads = 3;
inline constexpr float QuadSize = 10.0f;
inline constexpr int32 ThreeLodCount = 3;

// LOD lod(사각형 MaxQuads − lod개)의 정점 수다.
inline constexpr int32 ThreeLodVertices(int32 lod) noexcept {
    return static_cast<int32>((MaxQuads - static_cast<uint32>(lod)) * QuadCorners);
}

inline AssetId MeshId(uint64 low) noexcept {
    return FixedId(low);
}

// 사각형 quads개(x = 2·크기·i에서 시작, 슬롯 0)인 LOD를 쓴다.
inline bool AddQuadLod(StaticMesh& mesh, MemoryBulkSource& bulk, Allocator& allocator,
                       uint32 quads) noexcept {
    constexpr uint32 Triangles[QuadIndices] = {0, 2, 1, 0, 3, 2};
    LodVertex vertices[MaxQuads * QuadCorners];
    uint32 indices[MaxQuads * QuadIndices];
    for (uint32 quad = 0; quad < quads; ++quad) {
        const float left = static_cast<float>(quad) * 2.0f * QuadSize;
        const Vec3 corners[QuadCorners] = {
            Vec3(left, 0.0f, 0.0f), Vec3(left + QuadSize, 0.0f, 0.0f),
            Vec3(left + QuadSize, QuadSize, 0.0f), Vec3(left, QuadSize, 0.0f)};
        for (uint32 corner = 0; corner < QuadCorners; ++corner) {
            LodVertex& vertex = vertices[quad * QuadCorners + corner];
            vertex.position = corners[corner];
            vertex.normal = Vec3(0.0f, 0.0f, 1.0f);
            vertex.tangent = Vec3(1.0f, 0.0f, 0.0f);
            vertex.binormalSign = 1.0f;
        }

        for (uint32 index = 0; index < QuadIndices; ++index) {
            indices[quad * QuadIndices + index] = quad * QuadCorners + Triangles[index];
        }
    }

    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(allocator);
    if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices, quads * QuadCorners),
                          Span<const uint32>(indices, quads * QuadIndices), LodLayout{})) {
        return false;
    }

    MeshRenderSection section;
    section.firstIndex = 0;
    section.triangleCount = quads * 2;
    section.minVertex = 0;
    section.maxVertex = quads * QuadCorners - 1;
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    return true;
}

// 쿠킹 메시 패키지·로더·AssetManager·World다. 파괴 순서: World → AssetManager Shutdown →
// AssetManager → 메시 원본 Registry → 형식 등록.
struct StaticMeshWorldRig {
    // withLoader가 거짓이면 World에 ComponentAssetLoader가 없다(자산 관리자 없음 — PUD357).
    explicit StaticMeshWorldRig(WorldKind kind = WorldKind::Game, bool withLoader = true) noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = names.Initialize().IsOk() && RegisterWorldIntegrationTypes(modules).IsOk() &&
                RegisterEnginePlumeTypes(modules).IsOk() && MakeSource() &&
                AddMesh(MeshThreeLods) && AddMesh(MeshMinLod1) && AddMesh(MeshOneQuad) &&
                AddMesh(MeshNoVertices) && AddMesh(MeshPolyteOnly) && StartManager() &&
                StartWorld(kind, withLoader);
        if (ready) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            data = source.Make();
            ready = plume != nullptr && data;
        }
    }

    ~StaticMeshWorldRig() noexcept {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
            manager.Reset();
        }

        meshSource.Reset();
        CHECK(modules.Unregister());
    }

    StaticMeshWorldRig(const StaticMeshWorldRig&) = delete;
    StaticMeshWorldRig& operator=(const StaticMeshWorldRig&) = delete;

    bool MakeSource() noexcept {
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(
            allocator, allocator, types, ContextId{WorldSourceContextHigh, 1}, options);
        if (made) {
            meshSource = Move(made.Value());
        }

        return made.IsOk();
    }

    bool Fill(uint64 low, StaticMesh& mesh, MemoryBulkSource& bulk) noexcept {
        mesh.renderData.box =
            Box<double>(Vec3d(-100.0, -100.0, -100.0), Vec3d(100.0, 100.0, 100.0));
        mesh.renderData.sphereRadius = 200.0;
        switch (low) {
        case MeshThreeLods:
        case MeshMinLod1:
            mesh.minLod.defaultValue = low == MeshMinLod1 ? 1 : 0;
            return AddQuadLod(mesh, bulk, allocator, 3) && AddQuadLod(mesh, bulk, allocator, 2) &&
                   AddQuadLod(mesh, bulk, allocator, 1);
        case MeshOneQuad:
            return AddQuadLod(mesh, bulk, allocator, 1);
        case MeshNoVertices: {
            // 전용 서버 쿠킹처럼 정점 byte가 빠진 LOD다(섹션·정점 수는 남는다).
            auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
            if (!lod) {
                return false;
            }

            lod.Value()->vertexCount = QuadCorners;
            MeshRenderSection section;
            section.triangleCount = 2;
            section.maxVertex = QuadCorners - 1;
            return lod.Value()->sections.TryPushBack(section).IsOk();
        }
        case MeshPolyteOnly: {
            constexpr uint8 Page[] = {1, 2, 3, 4};
            Array<uint8> bytes(allocator);
            if (!bytes.TryAppend(Span<const uint8>(Page))) {
                return false;
            }

            auto stored = bulk.Add(Move(bytes));
            return stored && mesh.polyte.pages.TryPushBack(stored.Value()).IsOk();
        }
        default:
            return false;
        }
    }

    // id 오름차순으로 부른다(매니페스트의 차례).
    bool AddMesh(uint64 low) noexcept {
        ObjectRegistry& registry = *meshSource;
        MemoryBulkSource bulk(allocator);
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(low), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = Make<StaticMesh>(registry, GeneratedType<StaticMesh>::Id(),
                                                   package.Value().Handle(), "");
        const bool filled =
            !mesh.IsNull() && WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) {
                return registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots) &&
                       Fill(low, value, bulk);
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        return AddFile(low, Write(allocator, registry, package.Value().Handle(), options));
    }

    bool AddFile(uint64 low, Array<uint8> file) noexcept {
        if (file.IsEmpty()) {
            return false;
        }

        auto entry = manifest.entries.TryEmplaceBack(allocator);
        StringBuilder<128> path(allocator);
        String copy(allocator);
        return entry && FillLoaderEntry(allocator, *entry.Value(), file, low) &&
               LoaderPackagePath(path, WorldCookedRoot, low, entry.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file));
    }

    bool StartManager() noexcept {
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
        config.loader.cookedRoot = WorldCookedRoot;
        config.loader.runtimeProfile = WorldProfile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{WorldManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld(WorldKind kind, bool withLoader) noexcept {
        usize count = 0;
        if (withLoader) {
            subsystemTypes[count++] = ComponentAssetLoader::Type();
        }

        subsystemTypes[count++] = PlumeWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "PlumeStaticMeshWorld";
        desc.context = {0x504c534d57ull, 1};
        desc.timeStep = {WorldFrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, count);
        desc.objects.names = &names;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        if (!world->Initialize()) {
            return false;
        }

        if (withLoader &&
            !world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager).IsOk()) {
            return false;
        }

        return kind != WorldKind::Game || world->BeginPlay().IsOk();
    }

    // 읽기와 준비를 내보내며 남은 단위가 없을 때까지 돌린다.
    bool Settle() noexcept {
        constexpr uint32 RoundLimit = 1000;
        for (uint32 round = 0; round < RoundLimit; ++round) {
            io.Complete();
            worker.RunAll();
            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Pump() || !manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    bool Tick() noexcept {
        return world->Tick(WorldFrameSeconds).IsOk();
    }

    // 로드를 마치고 World를 한 번 돌린다(컴포넌트 메시 준비 통지가 들어간다).
    bool SettleAndTick() noexcept {
        return Settle() && Tick() && Settle();
    }

    ObjectHandle SpawnActor() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    // actor에 정적 메시 컴포넌트를 더한다(mesh가 0이면 메시 없음). parent가 있으면 그 아래에
    // 붙인다.
    ObjectHandle AddMeshComponent(ObjectHandle actor, uint64 mesh,
                                  ObjectHandle parent = {}) noexcept {
        auto added = world->AddComponent<StaticMeshComponent>(actor);
        if (!added || !SetMesh(added.Value(), mesh) || !Attach(added.Value(), parent)) {
            return {};
        }

        return added.Value();
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        SoftObjectRef<StaticMesh> value(allocator);
        if (mesh != 0 && !value.TryAssign(FixedId(mesh), {})) {
            return false;
        }

        auto set =
            world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& target) noexcept {
                return target.SetStaticMesh(value).IsOk();
            });
        return set && set.Value();
    }

    // 정적 메시가 아닌 장면 컴포넌트다(붙은 사슬의 중간·효과 자리).
    ObjectHandle AddSceneComponent(ObjectHandle actor, ObjectHandle parent = {}) noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added || !Attach(added.Value(), parent)) {
            return {};
        }

        return added.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        if (parent.IsNull()) {
            return true;
        }

        auto attached = world->With<SceneComponent>(
            child, [&](SceneComponent& scene) noexcept { return scene.AttachTo(parent).IsOk(); });
        return attached && attached.Value();
    }

    bool Place(ObjectHandle component, const Transform& transform) noexcept {
        auto placed = world->With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(transform).IsOk();
        });
        return placed && placed.Value();
    }

    // owner(장면 컴포넌트 — 없으면 빈 handle)가 가진 효과를 at에 더하고 인스턴스를 돌려준다.
    PlumeSystemInstance* AddEffect(ObjectHandle owner,
                                   const Transform& at = Transform::Identity()) noexcept {
        PlumeEffectOwner effectOwner;
        effectOwner.component = owner;
        PlumeInstanceSimSettings settings;
        settings.transform = at;
        auto added = plume->AddEffect(data, PlumeLateUpdatePhase, effectOwner, settings);
        return added ? plume->FindInstance(added.Value()) : nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> meshSource;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[2];
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
    bool ready = false;
};

// 효과 인스턴스에 붙인 StaticMesh 포트 실행 객체 하나다(묶음처럼 0으로 채운 16 byte 정렬 블록).
// Rebuild는 묶음의 다시 만들기(지우고 다시 초기화)와 같다.
struct MeshPortInstance {
    MeshPortInstance(Allocator& allocator, StaticMeshPortSettings settings,
                     const PlumeSystemInstance* instance,
                     const PlumeCompiledSystemData* compiled = nullptr) noexcept
        : runtime(allocator, Move(settings)) {
        plume_hand_test::Need(instance != nullptr, "static mesh port test needs an instance");
        context.instance = instance;
        context.compiled = compiled;
        Init();
    }

    ~MeshPortInstance() noexcept {
        Destroy();
    }

    MeshPortInstance(const MeshPortInstance&) = delete;
    MeshPortInstance& operator=(const MeshPortInstance&) = delete;

    void Init() noexcept {
        memset(storage, 0, sizeof(storage));
        auto initialized = runtime.InitInstance(storage, context);
        initError = initialized ? ErrorCode::None : initialized.Error();
        live = initialized.IsOk();
    }

    void Destroy() noexcept {
        if (live) {
            runtime.DestroyInstance(storage, context);
            live = false;
        }
    }

    void Rebuild() noexcept {
        Destroy();
        Init();
    }

    StaticMeshPortInstanceData& State() noexcept {
        return *reinterpret_cast<StaticMeshPortInstanceData*>(storage);
    }

    // 앞 tick이다(참이면 다시 만들기 요청).
    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, WorldFrameSecondsFloat);
    }

    bool MeshValid() noexcept {
        return live && State().meshValid;
    }

    int32 VertexCount() noexcept {
        return live && State().lod.HasValue() ? static_cast<int32>(State().lod->VertexCount()) : 0;
    }

    StaticMeshPortRuntime runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(StaticMeshPortInstanceData)];
    ErrorCode initError = ErrorCode::None;
    bool live = false;
};

// 시험 설정이다(allocator는 rig 것).
inline StaticMeshPortSettings MeshSettings(StaticMeshWorldRig& rig, PlumeStaticMeshSourceMode mode,
                                           uint64 defaultMesh = 0) noexcept {
    StaticMeshPortSettings settings(rig.allocator);
    settings.sourceMode = mode;
    if (defaultMesh != 0) {
        plume_hand_test::Need(settings.defaultMesh.TryAssign(FixedId(defaultMesh), {}).IsOk(),
                              "default mesh was not set");
    }

    return settings;
}

// EnginePlume CVar를 콘솔로 바꾸는 설정이다(DebugDraw 시험과 같은 틀). 소멸 때 시험이 바꾼 값을
// 기본값으로 되돌린다.
struct StaticMeshVariables {
    StaticMeshVariables() noexcept : fixture(rocks::test::config::DevelopmentRules()) {
        plume_hand_test::Need(engine_plume_variables::Register(fixture.Context()).IsOk() &&
                                  fixture.Context().Sync().IsOk() &&
                                  fixture.Context().CompleteStartup().IsOk(),
                              "Plume test settings could not be made");
    }

    ~StaticMeshVariables() noexcept {
        CHECK(Run("plume.static_mesh.use_inline_lods_only 2"));
        CHECK(Run("plume.static_mesh.fail_data_interface false"));
    }

    bool Run(StringView line) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(line, nullptr);
        return queued && queued.Value() == config::ConsoleLineResult::Queued &&
               fixture.Context().Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
};

} // namespace rocks::engine_plume_static_mesh_world_test
