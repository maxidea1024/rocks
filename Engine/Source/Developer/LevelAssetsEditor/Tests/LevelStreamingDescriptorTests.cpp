#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <math.h>
#include <string.h>

// 레벨 저장이 적는 스트리밍 기술자 시험이다(Docs/Design/WorldStreaming 2.5절·5.5절 WS1): 저장
// Actor마다의 bounds·격자·층·참조, 위치를 모르는 Actor, 다른 변환으로 편입한 레벨, 배치 행, 층
// 에셋 타입 검사, 사본 저장의 되돌리기, 복제의 다시 매기기. 펼친 prefab 배치는
// PrefabEditor/Tests/PrefabStreamingDescriptorTests.cpp가 본다.
namespace rocks::level_streaming_descriptor_tests_file {

using namespace editor_set_test;
using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerScene;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SavePlacement;

namespace {

constexpr uint64 MainId = 5480;
constexpr uint64 CopyId = 5481;
constexpr uint64 NightId = 5482;
constexpr uint64 RainId = 5483;
constexpr uint64 NightCopyId = 5484;
constexpr uint64 GroupCopyId = 5485;
constexpr uint64 MissingLayerId = 5499;
constexpr double BoundsTolerance = 1.0e-6;
constexpr Guid MovedInstance{0x4d4f5645ull, 1};
constexpr Guid PlacedInstance{0x504c4344ull, 9};

// 메시지에 needle이 든 Warning을 센다.
class DescriptorLogCounter final : public RuntimeLogSink {
public:
    explicit DescriptorLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                warnings += event.level == LogLevel::Warning ? 1 : 0;
                infos += event.level == LogLevel::Info ? 1 : 0;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 warnings = 0;
    uint32 infos = 0;
};

struct DescriptorLogs {
    explicit DescriptorLogs(const char* text) noexcept
        : counter(text), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    DescriptorLogCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// SavePlacement의 인스턴스 Guid hook이다(memberOf 없이도 배치 행을 만든다).
Result<Guid> PlacementInstance(const InstancedStruct<>& element) noexcept {
    return Result<Guid>::Success(element.Get<SavePlacement>()->instance);
}

Result<void> PlacementDerive(const EntityRemapAssets*, const InstancedStruct<>&, Guid,
                             Array<EntityRemap>&) noexcept {
    return Result<void>::Success();
}

Result<void> PlacementApply(Allocator&, const EntityRemapAssets*, InstancedStruct<>& element,
                            Guid fresh, Span<const EntityRemap>) noexcept {
    element.Get<SavePlacement>()->instance = fresh;
    return Result<void>::Success();
}

constexpr EntityRemapPlacementHook PlacementRemap{&PlacementInstance, &PlacementDerive,
                                                  &PlacementApply};

Result<uint32> SpawnNone(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
    return Result<uint32>::Success(0);
}

// With가 부른 함수의 성공 여부다(빌리지 못했으면 거짓).
bool Done(const Result<bool>& result) noexcept {
    return result && result.Value();
}

// 빈 레벨 Main과 층 에셋 Night·Rain이 있는 프로젝트, 이름 pool을 함께 쓰는 편집 World다.
struct DescriptorScene {
    explicit DescriptorScene(const char* name) noexcept
        : sources(env.allocator), root(name), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), set(env.allocator, SaveConfig(env, project, hooks)) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                MakeSources(env, sources) && root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) && project.Rebuild();
        if (!ready) {
            return;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        auto remap =
            RegisterLevelPlacementRemap(hooks, GeneratedType<SavePlacement>::Id(), PlacementRemap);
        auto main = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
        ready =
            registered.IsOk() && remap.IsOk() && main.IsOk() && set.Initialize().IsOk() &&
            lock.Acquire(project.layout, 0).IsOk() &&
            NewLevelAsset(env.allocator, set, env.types, main.Value(), FixedId(MainId)).IsOk() &&
            NewLayer(NightId, "/Game/Layers/Night") && NewLayer(RainId, "/Game/Layers/Rain");
        if (!ready) {
            return;
        }

        levelRegistration = Move(registered.Value());
        remapRegistration = Move(remap.Value());
        ready = StartWorld(1);
    }

    ~DescriptorScene() {
        StopWorld();
    }

    bool NewLayer(uint64 id, const char* path) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical &&
               set.Create(logical.Value(), GeneratedType<WorldLayerAsset>::Id(), FixedId(id)) &&
               set.Save(FixedId(id), lock, EditorSaveOptions{});
    }

    bool StartWorld(uint64 salt) noexcept {
        WorldDesc desc;
        desc.name = "LevelStreamingDescriptors";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c534445ull, salt};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &env.names;
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        LevelPlacementHooks table;
        table.spawn = &SpawnNone;
        if (!world->BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), table)) {
            return false;
        }

        auto opened = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        if (!opened) {
            return false;
        }

        level = opened.Value().level;
        return true;
    }

    void StopWorld() noexcept {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    // level의 WorldSettings 스트리밍 설정을 쓴다.
    template <class Write>
    bool Settings(Write&& write) noexcept {
        return world
            ->With<WorldSettings>(
                world->LevelWorldSettings(level),
                [&](WorldSettings& settings) noexcept { write(settings.streaming); })
            .IsOk();
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // actor에 T를 더해 location에 둔다. root면 root Component로 한다.
    template <class T>
    ObjectHandle AddScene(ObjectHandle actor, const Vec3d& location, bool root) noexcept {
        auto made = world->AddComponent<T>(actor);
        if (!made) {
            return {};
        }

        const bool placed =
            Done(world->With<SceneComponent>(made.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location).IsOk();
            }));
        const bool rooted = !root || Done(world->With<Actor>(actor, [&](Actor& owner) noexcept {
            return owner.SetRootComponent(made.Value()).IsOk();
        }));
        return placed && rooted ? made.Value() : ObjectHandle{};
    }

    ObjectHandle AddBox(ObjectHandle actor, const Vec3d& location, const Vec3d& extent,
                        bool root) noexcept {
        const ObjectHandle box = AddScene<BoxComponent>(actor, location, root);
        const bool sized =
            !box.IsNull() && Done(world->With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
                return value.SetBoxExtent(extent).IsOk();
            }));
        return sized ? box : ObjectHandle{};
    }

    Result<LevelSaveResult> Save(AssetDiagnostic* failure = nullptr) noexcept {
        return SaveLevel(env.allocator, set, lock, *world, level, FixedId(MainId), failure);
    }

    const LevelAsset* Asset(uint64 id = MainId) noexcept {
        if (!set.Open(FixedId(id))) {
            return nullptr;
        }

        return Pointer<LevelAsset>(set.Registry(), RepresentativeOf(set, id));
    }

    // id 레벨의 entity 행이다(없으면 null).
    const StreamingActorDescriptor* Row(const Guid& entity, uint64 id = MainId) noexcept {
        const LevelAsset* asset = Asset(id);
        if (asset == nullptr) {
            return nullptr;
        }

        for (const StreamingActorDescriptor& row : asset->streamingDescriptors) {
            if (row.entity == entity) {
                return &row;
            }
        }

        return nullptr;
    }

    const StreamingActorDescriptor* RowOf(ObjectHandle actor) noexcept {
        return Row(world->GetEntityId(actor));
    }

    AssetEnv env;
    Sources sources;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration levelRegistration;
    AssetTypeHookRegistration remapRegistration;
    AssetDatabaseLock lock;
    EditorPackageSet set;
    UniquePtr<World> world;
    ObjectHandle level;
    bool ready = false;
};

bool NearPoint(const Vec3d& value, double x, double y, double z) noexcept {
    return fabs(value.x - x) <= BoundsTolerance && fabs(value.y - y) <= BoundsTolerance &&
           fabs(value.z - z) <= BoundsTolerance;
}

bool HasReference(const StreamingActorDescriptor& row, const Guid& entity) noexcept {
    for (const Guid& each : row.references) {
        if (each == entity) {
            return true;
        }
    }

    return false;
}

// rows가 StreamingDescriptorLess 순·중복 없음이고 행 안 목록도 정렬인지다.
bool SortedRows(Span<const StreamingActorDescriptor> rows) noexcept {
    for (usize index = 1; index < rows.Size(); ++index) {
        if (!StreamingDescriptorLess(rows[index - 1], rows[index])) {
            return false;
        }
    }

    for (const StreamingActorDescriptor& row : rows) {
        for (usize index = 1; index < row.references.Size(); ++index) {
            if (!GuidLess(row.references[index - 1], row.references[index])) {
                return false;
            }
        }

        for (usize index = 1; index < row.worldLayers.Size(); ++index) {
            if (!GuidLess(row.worldLayers[index - 1].value, row.worldLayers[index].value)) {
                return false;
            }
        }
    }

    return true;
}

// actor의 층을 ids로 바꾼다.
bool SetLayers(DescriptorScene& scene, ObjectHandle actor, Span<const uint64> ids) noexcept {
    Array<SoftObjectRef<Object>> layers(scene.env.allocator);
    for (const uint64 id : ids) {
        SoftObjectRef<Object> layer(scene.env.allocator);
        if (!layer.TryAssign(FixedId(id), "") || !layers.TryPushBack(Move(layer))) {
            return false;
        }
    }

    return Done(scene.world->With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetWorldLayers(layers.View()).IsOk(); }));
}

PackageDependencyKind DependencyOf(Project& project, uint64 id, uint64 target) noexcept {
    auto entry = project.index.FindById(FixedId(id));
    if (!entry) {
        return static_cast<PackageDependencyKind>(0);
    }

    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        if (dependency.asset == FixedId(target)) {
            return dependency.kind;
        }
    }

    return static_cast<PackageDependencyKind>(0);
}

// 묶음 원본 찾기·bulk 읽기다(열린 패키지).
Result<ObjectHandle> FindDescriptorSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

Result<Span<const uint8>> ReadDescriptorBulk(void* user, AssetId original,
                                             const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

} // namespace

// bounds: 크기 있는 Component의 합(위치만 있는 Component와 EditorOnly Component는 넓히지 않는다),
// 크기 있는 것이 없으면 root 위치의 점, root가 없으면 공간 로드를 끈 행이다. EditorOnly Actor는
// 행이 없다. 스트리밍을 끈 레벨도 적고, 끈 레벨의 위치 없음은 Info 한 줄이다.
TEST(LevelStreaming_DescriptorBounds) {
    DescriptorScene scene("level-streaming-bounds");
    REQUIRE(scene.ready);
    const ObjectHandle boxes = scene.Spawn<Actor>();
    REQUIRE(!scene.AddBox(boxes, Vec3d(100.0, 0.0, 0.0), Vec3d(10.0, 20.0, 30.0), true).IsNull());
    REQUIRE(!scene.AddBox(boxes, Vec3d(-500.0, 0.0, 0.0), Vec3d(5.0, 5.0, 5.0), false).IsNull());
    REQUIRE(!scene.AddScene<SaveComponent>(boxes, Vec3d(9000.0, 0.0, 0.0), false).IsNull());
    REQUIRE(!scene.AddScene<EditorMarkerScene>(boxes, Vec3d(0.0, 9000.0, 0.0), false).IsNull());
    const ObjectHandle point = scene.Spawn<Actor>();
    REQUIRE(!scene.AddScene<SaveComponent>(point, Vec3d(1.0, 2.0, 3.0), true).IsNull());
    const ObjectHandle rootless = scene.Spawn<Actor>();
    const ObjectHandle marker = scene.Spawn<EditorMarkerActor>();
    auto script =
        scene.world->SetLevelScript(scene.level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);

    {
        DescriptorLogs logs("no usable location");
        REQUIRE(logs.started);
        REQUIRE(scene.Save());
        logs.Pump();
        CHECK(logs.counter.warnings == 0 && logs.counter.infos == 1);
    }

    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(!asset->streaming);
    // WorldSettings·boxes·point·rootless·script다.
    CHECK(asset->streamingDescriptors.Size() == 5);
    CHECK(SortedRows(asset->streamingDescriptors.View()));
    const StreamingActorDescriptor* boxRow = scene.RowOf(boxes);
    const StreamingActorDescriptor* pointRow = scene.RowOf(point);
    const StreamingActorDescriptor* emptyRow = scene.RowOf(rootless);
    const StreamingActorDescriptor* scriptRow = scene.RowOf(script.Value());
    const StreamingActorDescriptor* settingsRow =
        scene.RowOf(scene.world->LevelWorldSettings(scene.level));
    REQUIRE(boxRow != nullptr && pointRow != nullptr && emptyRow != nullptr &&
            scriptRow != nullptr && settingsRow != nullptr);
    CHECK(scene.RowOf(marker) == nullptr);
    CHECK(boxRow->kind == StreamingDescriptorKind::Actor &&
          boxRow->type == ObjectTypeIdOf<Actor>());
    CHECK(boxRow->spatiallyLoaded);
    // 둘째 box는 첫 box(root)의 자식이 아니면 자기 위치 그대로, 자식이면 root 기준이다 — 실제
    // Component bounds의 합과 맞춘다.
    Vec3d low(1.0e30, 1.0e30, 1.0e30);
    Vec3d high(-1.0e30, -1.0e30, -1.0e30);
    REQUIRE(scene.world->With<Actor>(boxes, [&](Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            (void)scene.world->With<BoxComponent>(component, [&](BoxComponent& box) noexcept {
                const ComponentBounds bounds = box.Bounds();
                low = ComponentMin(low, bounds.origin - bounds.boxExtent);
                high = ComponentMax(high, bounds.origin + bounds.boxExtent);
            });
        }
    }));
    CHECK(high.x - low.x > 100.0 && high.x < 9000.0);
    CHECK(NearPoint(boxRow->boundsMin, low.x, low.y, low.z));
    CHECK(NearPoint(boxRow->boundsMax, high.x, high.y, high.z));
    CHECK(pointRow->spatiallyLoaded);
    CHECK(NearPoint(pointRow->boundsMin, 1.0, 2.0, 3.0) &&
          NearPoint(pointRow->boundsMax, 1.0, 2.0, 3.0));
    CHECK(!emptyRow->spatiallyLoaded);
    CHECK(!scriptRow->spatiallyLoaded && !settingsRow->spatiallyLoaded);

    // 켜면 위치 없음이 Warning이고 LevelAsset 표시가 따라 바뀐다. 다시 끄면 되돌아온다.
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = true; }));
    {
        DescriptorLogs logs("no usable location");
        REQUIRE(logs.started);
        REQUIRE(scene.Save());
        logs.Pump();
        CHECK(logs.counter.warnings == 1 && logs.counter.infos == 0);
    }

    asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->streaming && asset->streamingDescriptors.Size() == 5);
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = false; }));
    REQUIRE(scene.Save());
    asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(!asset->streaming);
}

// 격자·층·공간 로드 값과 맵 설정이 저장 왕복한다. 층은 정렬·중복 없음이고, Actor 층은 EditorOnly,
// 맵 설정 층은 Hard 의존이다.
TEST(LevelStreaming_DescriptorFieldsRoundTrip) {
    DescriptorScene scene("level-streaming-fields");
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Spawn<Actor>();
    REQUIRE(!scene.AddScene<SaveComponent>(actor, Vec3d(0.0, 0.0, 0.0), true).IsNull());
    auto foliage = scene.env.names.TryIntern("Foliage");
    REQUIRE(foliage);
    const uint64 layers[] = {RainId, NightId, RainId};
    REQUIRE(SetLayers(scene, actor, layers));
    REQUIRE(scene.world->With<Actor>(actor, [&](Actor& value) noexcept {
        CHECK(value.SetRuntimeGrid(foliage.Value()));
        CHECK(value.SetSpatiallyLoaded(false));
    }));
    REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = 6400;
        StreamingGrid grid;
        grid.name = foliage.Value();
        grid.loadingRange = 777;
        CHECK(value.additionalGrids.TryPushBack(grid));
        WorldLayerEntry entry(scene.env.allocator);
        CHECK(entry.layer.TryAssign(FixedId(NightId), ""));
        entry.initialState = WorldLayerState::Activated;
        CHECK(value.layers.TryPushBack(Move(entry)));
        value.layerOperator = WorldLayerOperator::And;
    }));
    const Guid entity = scene.world->GetEntityId(actor);
    REQUIRE(scene.Save());
    CHECK(DependencyOf(scene.project, MainId, NightId) == PackageDependencyKind::Hard);
    CHECK(DependencyOf(scene.project, MainId, RainId) == PackageDependencyKind::EditorOnly);

    for (uint32 pass = 0; pass < 2; ++pass) {
        const StreamingActorDescriptor* row = scene.Row(entity);
        REQUIRE(row != nullptr);
        CHECK(!row->spatiallyLoaded);
        CHECK(row->runtimeGrid.View() == StringView("Foliage"));
        CHECK(row->worldLayers.Size() == 2);
        CHECK(SortedRows(Span<const StreamingActorDescriptor>(row, 1)));

        // 다시 열어 값이 돌아오는지 본 뒤 다시 저장한다.
        scene.StopWorld();
        REQUIRE(scene.StartWorld(2 + pass));
        const ObjectHandle loaded = scene.world->FindActorByEntityId(entity);
        REQUIRE(!loaded.IsNull());
        auto same = scene.world->With<Actor>(loaded, [&](Actor& value) noexcept {
            return value.RuntimeGrid() == foliage.Value() && !value.IsSpatiallyLoaded() &&
                   value.WorldLayers().Size() == 3 &&
                   value.WorldLayers()[0].asset == FixedId(RainId);
        });
        CHECK(same && same.Value());
        REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
            CHECK(value.enabled && value.mainGrid.cellSize == 6400);
            CHECK(value.GridCount() == 2 && value.Grid(1).loadingRange == 777 &&
                  value.Grid(1).name == foliage.Value());
            CHECK(value.layers.Size() == 1 && value.layers[0].layer.asset == FixedId(NightId) &&
                  value.layers[0].initialState == WorldLayerState::Activated);
            CHECK(value.layerOperator == WorldLayerOperator::And);
        }));
        REQUIRE(scene.Save());
    }
}

// 참조: 강한·weak 참조는 대상 Component의 Actor 행으로 적고, 자기 자신·EditorOnly 필드·EditorOnly
// Actor를 가리키는 weak·지운 대상은 적지 않는다.
TEST(LevelStreaming_DescriptorReferences) {
    DescriptorScene scene("level-streaming-references");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const ObjectHandle holder = scene.Spawn<Actor>();
    const ObjectHandle strong = scene.Spawn<Actor>();
    const ObjectHandle weak = scene.Spawn<Actor>();
    const ObjectHandle editorTarget = scene.Spawn<Actor>();
    const ObjectHandle marker = scene.Spawn<EditorMarkerActor>();
    const ObjectHandle weakPart = scene.AddScene<SaveComponent>(weak, Vec3d(0.0, 0.0, 0.0), true);
    auto probe = world.AddComponent<ReferenceProbeComponent>(holder);
    auto second = world.AddComponent<ReferenceProbeComponent>(holder);
    REQUIRE(!weakPart.IsNull() && probe && second);
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    REQUIRE(world.With<ReferenceProbeComponent>(
        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
            CHECK(registry.SetReference(access, probe.Value(), value.strong, strong));
            CHECK(registry.SetReference(access, probe.Value(), value.editorStrong, editorTarget));
            value.weak = WeakObjectRef<Object>(weakPart);
        }));
    REQUIRE(world.With<ReferenceProbeComponent>(
        second.Value(), [&](ReferenceProbeComponent& value) noexcept {
            CHECK(registry.SetReference(access, second.Value(), value.strong, holder));
            value.weak = WeakObjectRef<Object>(marker);
        }));
    REQUIRE(scene.Save());
    const StreamingActorDescriptor* row = scene.RowOf(holder);
    REQUIRE(row != nullptr);
    CHECK(row->references.Size() == 2);
    CHECK(HasReference(*row, world.GetEntityId(strong)));
    CHECK(HasReference(*row, world.GetEntityId(weak)));
    const StreamingActorDescriptor* target = scene.RowOf(strong);
    REQUIRE(target != nullptr);
    CHECK(target->references.IsEmpty());

    // 대상을 지우면 다음 저장에서 빠진다.
    REQUIRE(world.DestroyActor(weak));
    REQUIRE(world.Settle());
    REQUIRE(scene.Save());
    row = scene.RowOf(holder);
    REQUIRE(row != nullptr);
    CHECK(row->references.Size() == 1 && HasReference(*row, world.GetEntityId(strong)));
}

// 배치 원소는 인스턴스 Guid의 행 하나다. 펼친 Actor가 없으면 공간 로드를 끄고 한 줄로 알린다. 빈
// 인스턴스 Guid 원소는 행이 없다.
TEST(LevelStreaming_UnexpandedPlacementRow) {
    DescriptorScene scene("level-streaming-placement");
    REQUIRE(scene.ready);
    Array<InstancedStruct<>> placements(scene.env.allocator);
    for (const Guid& instance : {PlacedInstance, Guid{}}) {
        InstancedStruct<> element;
        REQUIRE(element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator));
        element.Get<SavePlacement>()->instance = instance;
        REQUIRE(placements.TryPushBack(Move(element)));
    }

    REQUIRE(scene.world->SetLevelPlacements(scene.level, Move(placements)));
    DescriptorLogs logs("placements without an actor that has a location");
    REQUIRE(logs.started);
    REQUIRE(scene.Save());
    logs.Pump();
    CHECK(logs.counter.infos == 1 && logs.counter.warnings == 0);
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->streamingDescriptors.Size() == 2);
    const StreamingActorDescriptor* row = scene.Row(PlacedInstance);
    REQUIRE(row != nullptr);
    CHECK(row->kind == StreamingDescriptorKind::Placement &&
          row->type == GeneratedType<SavePlacement>::Id() && !row->spatiallyLoaded);
}

// 층이 아닌 에셋을 층으로 가리키면 저장이 TypeMismatch(진단 related = 그 에셋)이고 패키지가
// 그대로다. 색인에 없는 층은 막지 않는다.
TEST(LevelStreaming_LayerAssetTypeChecked) {
    DescriptorScene scene("level-streaming-layer-type");
    REQUIRE(scene.ready);
    REQUIRE(scene.Save());
    const uint64 saves = scene.set.Find(FixedId(MainId))->saves;
    const ObjectHandle actor = scene.Spawn<Actor>();
    const uint64 wrong[] = {NightId, BaseId};
    REQUIRE(SetLayers(scene, actor, wrong));
    AssetDiagnostic failure;
    CHECK(scene.Save(&failure).Error() == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch && failure.related == FixedId(BaseId));
    CHECK(scene.set.Find(FixedId(MainId))->saves == saves);

    // 맵 설정 층도 같다.
    REQUIRE(SetLayers(scene, actor, {}));
    REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
        WorldLayerEntry entry(scene.env.allocator);
        CHECK(entry.layer.TryAssign(FixedId(BaseId), ""));
        CHECK(value.layers.TryPushBack(Move(entry)));
    }));
    CHECK(scene.Save().Error() == ErrorCode::TypeMismatch);
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.layers.Clear(); }));

    const uint64 missing[] = {MissingLayerId};
    REQUIRE(SetLayers(scene, actor, missing));
    auto saved = scene.Save();
    REQUIRE(saved);
    CHECK(saved.Value().missingReferences == 1);
}

// 켠 설정이 규칙을 어기면 저장이 거부된다(진단 InvalidStreamingSettings).
TEST(LevelStreaming_SaveRejectsBadSettings) {
    DescriptorScene scene("level-streaming-bad-settings");
    REQUIRE(scene.ready);
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = 0;
    }));
    AssetDiagnostic failure;
    CHECK(scene.Save(&failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::InvalidStreamingSettings && failure.detail == 1);
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = false; }));
    CHECK(scene.Save());
}

// 이동·회전해 편입한 레벨: 행 bounds는 레벨 좌표다(본문 상대 Transform과 같은 좌표계).
TEST(LevelStreaming_DescriptorsUseLevelCoordinates) {
    DescriptorScene scene("level-streaming-moved");
    REQUIRE(scene.ready);
    World& editor = *scene.world;
    // 빈 레벨을 옮겨 편입하고 Main 패키지의 레벨로 삼는다.
    REQUIRE(editor.DestroyLevel(scene.level));
    REQUIRE(editor.Settle());
    auto source = editor.CreateLevel("Source");
    REQUIRE(source);
    auto bytes =
        SaveObjectGraph(scene.env.allocator, editor.Objects(), editor.Access(), source.Value());
    REQUIRE(bytes);
    auto permit = editor.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions options;
    options.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(scene.env.allocator, editor.Objects(), scene.env.types,
                                  editor.Access(), bytes.Value().View(), options);
    REQUIRE(loaded);
    scene.level = loaded.Value().Handle();
    LevelAdoptOptions adopt;
    adopt.levelInstanceGuid = MovedInstance;
    adopt.levelAsset = FixedId(MainId);
    adopt.levelTransform.translation = Vec3d(1000.0, 0.0, 0.0);
    // yaw 90도다: 레벨 +X가 World +Y로 간다.
    adopt.levelTransform.rotation = Quatd(0.0, 0.0, sqrt(0.5), sqrt(0.5));
    REQUIRE(editor.AdoptLevel(Move(loaded.Value()), Move(adopt)));
    permit.Value().Release();

    const ObjectHandle box = scene.Spawn<Actor>();
    const ObjectHandle point = scene.Spawn<Actor>();
    // World (1000, 50, 0)은 레벨 (50, 0, 0)이고 World 축 크기 (10, 20, 30)은 레벨 (20, 10, 30)이다.
    REQUIRE(!scene.AddBox(box, Vec3d(1000.0, 50.0, 0.0), Vec3d(10.0, 20.0, 30.0), true).IsNull());
    REQUIRE(!scene.AddScene<SaveComponent>(point, Vec3d(1000.0, 7.0, 3.0), true).IsNull());
    REQUIRE(scene.Save());
    const auto stored = [&](ObjectHandle actor) noexcept {
        auto entity =
            editor.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        return entity ? scene.Row(entity.Value()) : nullptr;
    };
    const StreamingActorDescriptor* boxRow = stored(box);
    const StreamingActorDescriptor* pointRow = stored(point);
    REQUIRE(boxRow != nullptr && pointRow != nullptr);
    CHECK(NearPoint(boxRow->boundsMin, 30.0, -10.0, -30.0));
    CHECK(NearPoint(boxRow->boundsMax, 70.0, 10.0, 30.0));
    CHECK(NearPoint(pointRow->boundsMin, 7.0, 0.0, 3.0));
}

// 사본 저장은 사본에만 새 행을 쓰고 열린 패키지의 스트리밍 필드를 되돌린다.
TEST(LevelStreaming_SaveCopyRestoresFields) {
    DescriptorScene scene("level-streaming-copy");
    REQUIRE(scene.ready);
    REQUIRE(scene.Save());
    const ObjectHandle added = scene.Spawn<Actor>();
    const Guid entity = scene.world->GetEntityId(added);
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = true; }));
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, scene.set, *scene.world, scene.level,
                          FixedId(MainId), copyPath.View()));
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(!asset->streaming && asset->streamingDescriptors.Size() == 1);

    EditorPackageSet other(scene.env.allocator, SaveConfig(scene.env, scene.project, scene.hooks));
    REQUIRE(other.Initialize());
    auto mainPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    const PackageFingerprint original = scene.set.Find(FixedId(MainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(MainId), copyPath.View(), mainPath.Value(), &original));
    const LevelAsset* copied =
        Pointer<LevelAsset>(other.Registry(), RepresentativeOf(other, MainId));
    REQUIRE(copied != nullptr);
    CHECK(copied->streaming && copied->streamingDescriptors.Size() == 2);
    bool found = false;
    for (const StreamingActorDescriptor& row : copied->streamingDescriptors) {
        found = found || row.entity == entity;
    }

    CHECK(found);
}

// 복제: 행 entity·references가 사본 값(Actor는 DuplicatedEntityDomain, 배치는
// DuplicatedPlacementDomain)이고 다시 정렬한다. 층은 함께 복제한 묶음에서만 사본 id가 된다. 원본
// 행은 그대로이고, 사본을 다시 저장해도 같은 행이다.
TEST(LevelStreaming_DuplicateRemapsDescriptors) {
    DescriptorScene scene("level-streaming-duplicate");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const ObjectHandle holder = scene.Spawn<Actor>();
    const ObjectHandle target = scene.Spawn<Actor>();
    auto probe = world.AddComponent<ReferenceProbeComponent>(holder);
    REQUIRE(probe);
    REQUIRE(world.With<ReferenceProbeComponent>(
        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
            CHECK(
                world.Objects().SetReference(world.Access(), probe.Value(), value.strong, target));
        }));
    const uint64 layers[] = {NightId, RainId};
    REQUIRE(SetLayers(scene, holder, layers));
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator));
    element.Get<SavePlacement>()->instance = PlacedInstance;
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(world.SetLevelPlacements(scene.level, Move(placements)));
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept { value.enabled = true; }));
    REQUIRE(scene.Save());
    const Guid holderEntity = world.GetEntityId(holder);
    const Guid targetEntity = world.GetEntityId(target);

    const auto checkCopy = [&](uint64 id, uint64 night) noexcept {
        const Guid copy = FixedId(id).value;
        const LevelAsset* asset = scene.Asset(id);
        const StreamingActorDescriptor* row =
            scene.Row(DeriveGuid(World::DuplicatedEntityDomain, copy, holderEntity), id);
        const StreamingActorDescriptor* placed =
            scene.Row(DeriveGuid(World::DuplicatedPlacementDomain, copy, PlacedInstance), id);
        if (asset == nullptr || row == nullptr || placed == nullptr) {
            return false;
        }

        bool nightLayer = false;
        bool rainLayer = false;
        for (const AssetId& layer : row->worldLayers) {
            nightLayer = nightLayer || layer == FixedId(night);
            rainLayer = rainLayer || layer == FixedId(RainId);
        }

        return asset->streaming && asset->streamingDescriptors.Size() == 4 &&
               SortedRows(asset->streamingDescriptors.View()) && row->references.Size() == 1 &&
               HasReference(*row, DeriveGuid(World::DuplicatedEntityDomain, copy, targetEntity)) &&
               row->worldLayers.Size() == 2 && nightLayer && rainLayer &&
               placed->kind == StreamingDescriptorKind::Placement;
    };

    auto copyPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/MainCopy");
    REQUIRE(copyPath);
    REQUIRE(scene.set.Duplicate(FixedId(MainId), copyPath.Value(), FixedId(CopyId), scene.lock));
    CHECK(checkCopy(CopyId, NightId));

    // 층 Night와 함께 복제한다.
    REQUIRE(scene.set.Open(FixedId(NightId)));
    Array<PackageAssetRemap> table(scene.env.allocator);
    REQUIRE(table.TryPushBack(PackageAssetRemap{FixedId(MainId), FixedId(GroupCopyId)}) &&
            table.TryPushBack(PackageAssetRemap{FixedId(NightId), FixedId(NightCopyId)}));
    table.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });
    const ObjectAccessContext access = scene.set.Access();
    AssetDuplicateGroup group(scene.env.allocator, scene.set.Registry(), access, scene.hooks,
                              table.View(), &FindDescriptorSource, &scene.set, &ReadDescriptorBulk);
    auto nightPath = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Night");
    auto groupPath = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Main");
    REQUIRE(nightPath && groupPath);
    REQUIRE(scene.set.Duplicate(FixedId(NightId), nightPath.Value(), FixedId(NightCopyId),
                                table.View(), scene.lock, nullptr, nullptr, &group));
    REQUIRE(scene.set.Duplicate(FixedId(MainId), groupPath.Value(), FixedId(GroupCopyId),
                                table.View(), scene.lock, nullptr, nullptr, &group));
    CHECK(checkCopy(GroupCopyId, NightCopyId));

    // 원본은 그대로다.
    const StreamingActorDescriptor* row = scene.Row(holderEntity);
    REQUIRE(row != nullptr);
    CHECK(row->references.Size() == 1 && HasReference(*row, targetEntity));

    // 사본을 열어 다시 저장해도 같은 행이다(본문과 행의 변환이 같다).
    auto opened =
        OpenLevel(scene.env.allocator, scene.set, world, FixedId(GroupCopyId), nullptr, false);
    REQUIRE(opened);
    REQUIRE(SaveLevel(scene.env.allocator, scene.set, scene.lock, world, opened.Value().level,
                      FixedId(GroupCopyId)));
    CHECK(checkCopy(GroupCopyId, NightCopyId));
}

} // namespace rocks::level_streaming_descriptor_tests_file
