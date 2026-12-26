// 정적 메시 컴포넌트를 절차 메시 컴포넌트로 복사하는 시험이다(Docs/Design/DynamicMesh 4.5절).
// 쿠킹한 패키지를 손으로 돌리는 로더로 읽는다. 순서는 모두 시험이 정한다.
#include <AssetRuntime/Tests/LoaderTestSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <ProceduralMesh/StaticMeshSections.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

using namespace static_mesh_lod_test_support;
using namespace rocks::asset_test;

namespace static_mesh_copy_tests_file {
namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double TraceReach = 1000.0;
constexpr double HitTolerance = 0.05;
// 복사한 메시를 원본 위로 올려, 위에서 쏜 광선이 먼저 맞게 한다.
constexpr double Raised = 300.0;
constexpr uint64 MeshCrate = 21;
constexpr uint64 MeshServer = 22;
constexpr uint64 MaterialPaint = 90;
constexpr uint64 MaterialGlass = 91;
constexpr usize CrateSlots = 2;
constexpr float QuadSize = 100.0f;
constexpr float QuadHeight = 10.0f;
constexpr double BoxSize = 40.0;
constexpr double ConvexHalf = 15.0;
constexpr double ConvexLift = 5.0;
constexpr double ConvexX = -200.0;

// 이 모듈의 Warning 가운데 text가 든 것의 수를 센다.
class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(StringView text) noexcept : text_(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == "ProceduralMesh" &&
            StringView(event.message).Contains(text_, StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    StringView text_;
};

struct CopyLogs {
    CopyLogs() noexcept
        : skippedShapes("were not copied"), missingVertices("not in memory"),
          logs(allocator, Config()), installed(logs) {
        ready = logs.Start() && logs.AddSink(skippedShapes) && logs.AddSink(missingVertices);
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 SkippedShapes() noexcept {
        (void)logs.Pump();
        return skippedShapes.count;
    }

    uint32 MissingVertices() noexcept {
        (void)logs.Pump();
        return missingVertices.count;
    }

    WarningCounter skippedShapes;
    WarningCounter missingVertices;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool ready = false;
};

// 수평 사각형 하나씩인 구간 count개의 LOD를 쓴다. 구간 i는 x = 200·i에서 시작한다. 구간 0은 슬롯
// 1이고 충돌한다. 구간 1은 슬롯 1이고 충돌하지 않는다. 구간 2는 슬롯 0이고 그리지 않는다.
bool AddQuadLod(StaticMesh& mesh, MemoryBulkSource& bulk, Allocator& allocator,
                uint32 count) noexcept {
    constexpr uint32 MaxQuads = 3;
    constexpr uint32 Corners = 4;
    constexpr uint32 Triangles[] = {0, 2, 1, 0, 3, 2};
    LodVertex vertices[MaxQuads * Corners];
    uint32 indices[MaxQuads * 6];
    for (uint32 quad = 0; quad < count; ++quad) {
        const float left = static_cast<float>(quad) * 2.0f * QuadSize;
        const Vec3 corners[] = {
            Vec3(left, 0.0f, QuadHeight), Vec3(left + QuadSize, 0.0f, QuadHeight),
            Vec3(left + QuadSize, QuadSize, QuadHeight), Vec3(left, QuadSize, QuadHeight)};
        for (uint32 corner = 0; corner < Corners; ++corner) {
            vertices[quad * Corners + corner].position = corners[corner];
        }
        for (uint32 index = 0; index < 6; ++index) {
            indices[quad * 6 + index] = quad * Corners + Triangles[index];
        }
    }

    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(allocator);
    if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices, count * Corners),
                          Span<const uint32>(indices, count * 6), LodLayout{})) {
        return false;
    }

    for (uint32 quad = 0; quad < count; ++quad) {
        MeshRenderSection section;
        section.firstIndex = quad * 6;
        section.triangleCount = 2;
        section.minVertex = quad * Corners;
        section.maxVertex = quad * Corners + Corners - 1;
        section.materialIndex = quad == 2 ? 0 : 1;
        section.enableCollision = quad != 1;
        section.disabled = quad == 2;
        if (!lod.Value()->sections.TryPushBack(section)) {
            return false;
        }
    }

    auto stored = bulk.Add(Move(bytes));
    if (!stored) {
        return false;
    }

    lod.Value()->data = stored.Value();
    return true;
}

// 상자, 충돌을 끈 상자, 위로 옮긴 볼록 정육면체, 구다.
bool AddShapes(StaticMesh& mesh, MemoryBulkSource& bulk, Allocator& allocator) noexcept {
    CollisionBox box;
    box.center = Vec3d(0.0, -200.0, 0.0);
    box.size = Vec3d(BoxSize, BoxSize, BoxSize);
    CollisionBox disabled = box;
    disabled.collisionEnabled = CollisionEnabled::NoCollision;
    ConvexGeometry cube(allocator);
    for (uint32 corner = 0; corner < 8; ++corner) {
        if (!cube.vertices.TryPushBack(Vec3d((corner & 1u) != 0 ? ConvexHalf : -ConvexHalf,
                                             (corner & 2u) != 0 ? ConvexHalf : -ConvexHalf,
                                             (corner & 4u) != 0 ? ConvexHalf : -ConvexHalf))) {
            return false;
        }
    }

    CollisionConvex convex;
    convex.transform =
        Transform(Quatd::Identity(), Vec3d(ConvexX, 0.0, ConvexLift), Vec3d(1.0, 1.0, 1.0));
    CollisionSphere sphere;
    sphere.center = Vec3d(0.0, 0.0, -500.0);
    sphere.radius = 10.0;
    SimpleCollision& shapes = mesh.simpleCollision;
    return shapes.boxes.TryPushBack(box) && shapes.boxes.TryPushBack(disabled) &&
           StoreConvexGeometry(cube, bulk, convex) && shapes.convexes.TryPushBack(convex) &&
           shapes.spheres.TryPushBack(sphere);
}

// 쿠킹한 메시 둘, 손으로 돌리는 로더, 물리가 있는 World다.
struct CopyRig {
    CopyRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = RegisterProceduralMeshTypes(modules) && names.Initialize() && MakeSource() &&
                AddMesh(MeshCrate) && AddMesh(MeshServer) && StartManager() && StartWorld();
    }

    ~CopyRig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }
        if (manager) {
            CHECK(manager->Shutdown());
            manager.Reset();
        }
        source.Reset();
    }

    bool MakeSource() noexcept {
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(
            allocator, allocator, types, ContextId{0x50524f43434f5059ull, 1}, options);
        if (made) {
            source = Move(made.Value());
        }
        return made.IsOk();
    }

    bool Fill(uint64 id, StaticMesh& mesh, MemoryBulkSource& bulk) noexcept {
        mesh.renderData.box =
            Box<double>(Vec3d(-600.0, -600.0, -600.0), Vec3d(600.0, 600.0, 600.0));
        mesh.renderData.sphereRadius = 1200.0;
        if (id == MeshCrate) {
            return AddQuadLod(mesh, bulk, allocator, 3) && AddQuadLod(mesh, bulk, allocator, 1) &&
                   AddShapes(mesh, bulk, allocator);
        }

        // 전용 서버용으로 쿠킹해 정점이 없는 LOD다.
        auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
        CollisionBox box;
        box.size = Vec3d(BoxSize, BoxSize, BoxSize);
        return lod && mesh.simpleCollision.boxes.TryPushBack(box);
    }

    // id 오름차순으로 부른다(매니페스트의 차례).
    bool AddMesh(uint64 id) noexcept {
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
                for (usize slot = 0; slot < CrateSlots; ++slot) {
                    if (!registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots)) {
                        return false;
                    }
                }

                return Fill(id, value, bulk);
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        return AddFile(id, Write(allocator, registry, package.Value().Handle(), options));
    }

    bool AddFile(uint64 id, Array<uint8> file) noexcept {
        if (file.IsEmpty()) {
            return false;
        }

        auto entry = manifest.entries.TryEmplaceBack(allocator);
        StringBuilder<128> path(allocator);
        String copy(allocator);
        return entry && FillLoaderEntry(allocator, *entry.Value(), file, id) &&
               LoaderPackagePath(path, Root, id, entry.Value()->packageHash) &&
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
        config.loader.cookedRoot = Root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{0x50524f434d475200ull, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld() noexcept {
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type(),
                                                 PhysicsWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "StaticMeshCopy";
        desc.context = {0x50524f43, 3};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        return world->Initialize() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager) &&
               world->BeginPlay();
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

    // 메시 컴포넌트를 새 Actor에 만든다. mesh가 0이면 메시가 없다.
    ObjectHandle AddSource(uint64 mesh) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<StaticMeshComponent>(actor.Value());
        SoftObjectRef<StaticMesh> value(allocator);
        if (!added || (mesh != 0 && !value.TryAssign(FixedId(mesh), {}))) {
            return {};
        }

        const auto set = world->With<StaticMeshComponent>(
            added.Value(),
            [&](StaticMeshComponent& target) noexcept { return target.SetStaticMesh(value); });
        return set ? added.Value() : ObjectHandle{};
    }

    ObjectHandle AddTarget() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<ProceduralMeshComponent>(actor.Value());
        const bool placed =
            added && world->With<ProceduralMeshComponent>(
                         added.Value(), [](ProceduralMeshComponent& mesh) noexcept {
                             return mesh.SetRelativeLocation(Vec3d(0.0, 0.0, Raised));
                         });
        return placed ? added.Value() : ObjectHandle{};
    }

    bool Paint(ObjectHandle component, int32 slot, uint64 material) noexcept {
        SoftObjectRef<MaterialBase> value(allocator);
        return value.TryAssign(FixedId(material), {}) &&
               world->With<MeshComponent>(component, [&](MeshComponent& mesh) noexcept {
                   return mesh.SetMaterial(slot, value);
               });
    }

    // target의 슬롯 머티리얼이다. 비었으면 빈 id다.
    AssetId PaintOf(ObjectHandle component, int32 slot) noexcept {
        AssetId material;
        CHECK(world->With<MeshComponent>(component, [&](MeshComponent& mesh) noexcept {
            const SoftObjectRef<MaterialBase>* value = mesh.OverrideMaterial(slot);
            material = value != nullptr ? value->asset : AssetId{};
        }));
        return material;
    }

    template <class Read>
    void Look(ObjectHandle target, Read&& read) noexcept {
        CHECK(world->With<ProceduralMeshComponent>(target, read));
    }

    // (x, y)에서 아래로 쏜 광선이 target을 z에서 맞히면 true다.
    bool Hits(ObjectHandle target, double x, double y, double z) noexcept {
        HitResult hit;
        return LineTraceFirst(*world, Vec3d(x, y, TraceReach), Vec3d(x, y, -TraceReach),
                              QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit) &&
               hit.component == target && math::Abs(hit.impactPoint.z - z) <= HitTolerance;
    }

    bool Misses(ObjectHandle target, double x, double y) noexcept {
        HitResult hit;
        return !LineTraceFirst(*world, Vec3d(x, y, TraceReach), Vec3d(x, y, -TraceReach),
                               QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit) ||
               hit.component != target;
    }

    static constexpr StringView Root = "cooked";

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(StaticMeshCopy_CopiesSectionsShapesAndMaterials) {
    CopyLogs logs;
    CopyRig rig;
    REQUIRE(logs.ready && rig.ready);
    const ObjectHandle source = rig.AddSource(MeshCrate);
    const ObjectHandle target = rig.AddTarget();
    REQUIRE(!source.IsNull() && !target.IsNull());
    CHECK(CopyFromStaticMeshComponent(*rig.world, source, 0, target, true).Error() ==
          ErrorCode::NotReady);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Paint(source, 1, MaterialPaint));
    REQUIRE(CopyFromStaticMeshComponent(*rig.world, source, 0, target, true));
    // 구 하나는 볼록체로 옮길 수 없다. 충돌을 끈 상자는 세지 않는다.
    CHECK(logs.SkippedShapes() == 1);
    rig.Look(target, [](ProceduralMeshComponent& mesh) noexcept {
        REQUIRE(mesh.NumSections() == 3);
        CHECK(mesh.MeshSection(0)->vertices.Size() == 4);
        CHECK(mesh.MeshSection(0)->indices.Size() == 6);
        CHECK(mesh.MeshSection(0)->collisionEnabled && mesh.MeshSection(0)->visible);
        CHECK(!mesh.MeshSection(1)->collisionEnabled && mesh.MeshSection(1)->visible);
        CHECK(mesh.MeshSection(2)->collisionEnabled && !mesh.MeshSection(2)->visible);
        CHECK(mesh.CollisionConvexMeshes().Size() == 2);
    });
    // 두 구간이 슬롯 하나를 나눠 쓴다.
    CHECK(rig.PaintOf(target, 0) == FixedId(MaterialPaint));
    CHECK(rig.PaintOf(target, 1) == FixedId(MaterialPaint));
    CHECK(rig.PaintOf(target, 2).IsNull());

    CHECK(rig.Hits(target, 50.0, 40.0, Raised + QuadHeight));
    CHECK(rig.Misses(target, 250.0, 40.0));
    CHECK(rig.Hits(target, 450.0, 40.0, Raised + QuadHeight));
    // 볼록체는 삼각형을 단순 충돌로 쓰지 않을 때 맞는다.
    rig.Look(target, [](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(false);
    });
    CHECK(rig.Hits(target, 0.0, -200.0, Raised + BoxSize * 0.5));
    CHECK(rig.Hits(target, ConvexX, 0.0, Raised + ConvexLift + ConvexHalf));
}

// 앞 내용의 남는 구간·볼록체·머티리얼이 남지 않는다. collision이 거짓이면 부딪치지 않는다.
TEST(StaticMeshCopy_ReplacesTheOldContents) {
    CopyRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle source = rig.AddSource(MeshCrate);
    const ObjectHandle target = rig.AddTarget();
    REQUIRE(!source.IsNull() && !target.IsNull() && rig.Settle());
    REQUIRE(CopyFromStaticMeshComponent(*rig.world, source, 0, target, true));
    REQUIRE(rig.Paint(target, 0, MaterialGlass) && rig.Paint(target, 2, MaterialGlass));
    REQUIRE(CopyFromStaticMeshComponent(*rig.world, source, 1, target, false));
    rig.Look(target, [](ProceduralMeshComponent& mesh) noexcept {
        CHECK(mesh.NumSections() == 1 && mesh.CollisionConvexMeshes().IsEmpty());
        CHECK(!mesh.MeshSection(0)->collisionEnabled);
        CHECK(mesh.BodyHandle().IsNull());
    });
    CHECK(rig.PaintOf(target, 0).IsNull());
    CHECK(rig.PaintOf(target, 2).IsNull());
}

TEST(StaticMeshCopy_ErrorsKeepTheTarget) {
    CopyLogs logs;
    CopyRig rig;
    REQUIRE(logs.ready && rig.ready);
    const ObjectHandle crate = rig.AddSource(MeshCrate);
    const ObjectHandle server = rig.AddSource(MeshServer);
    const ObjectHandle empty = rig.AddSource(0);
    const ObjectHandle target = rig.AddTarget();
    REQUIRE(!crate.IsNull() && !server.IsNull() && !empty.IsNull() && !target.IsNull());
    REQUIRE(rig.Settle());
    REQUIRE(CopyFromStaticMeshComponent(*rig.world, crate, 1, target, true));

    const auto copy = [&](ObjectHandle source, uint32 lod, ObjectHandle to) noexcept {
        const Result<void> copied = CopyFromStaticMeshComponent(*rig.world, source, lod, to, true);
        return copied ? ErrorCode::None : copied.Error();
    };
    CHECK(copy(empty, 0, target) == ErrorCode::NotFound);
    CHECK(copy(crate, 2, target) == ErrorCode::NotFound);
    CHECK(logs.MissingVertices() == 0);
    CHECK(copy(server, 0, target) == ErrorCode::Unsupported);
    CHECK(logs.MissingVertices() == 1);
    // 다른 형식이거나 없는 컴포넌트다.
    CHECK(copy(target, 0, target) != ErrorCode::None);
    CHECK(copy(crate, 0, crate) != ErrorCode::None);
    CHECK(copy(crate, 0, ObjectHandle{}) != ErrorCode::None);
    rig.Look(target, [](ProceduralMeshComponent& mesh) noexcept {
        CHECK(mesh.NumSections() == 1 && mesh.MeshSection(0)->vertices.Size() == 4);
        CHECK(mesh.CollisionConvexMeshes().Size() == 2);
    });
}

} // namespace static_mesh_copy_tests_file
