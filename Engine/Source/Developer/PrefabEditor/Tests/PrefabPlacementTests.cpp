#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집기 레벨 배치 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2): 레벨에 놓은
// 추적 프리팹 인스턴스는 저장 때 배치 기록(PrefabPlacement)으로 남고 펼친 Actor는 본문에 들지
// 않는다. 다시 열면 같은 파생 Entity ID·앵커·override 값으로 펼친다. 부착 부모 인스턴스·펼친 노드
// weak 참조는 저장 거부, revision이 바뀐 배치는 Warning 뒤 지금 원형으로, 원형 공급 실패 배치는
// 건너뛴다(읽기 전용). 편집 undo 짝(Capture → 파괴 → Settle → SpawnPrefabPlacement)과 hook 소유
// 규칙도 본다.

namespace rocks::prefab_placement_tests_file {

using namespace editor_set_test;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectSceneComponent;

namespace {

constexpr uint64 PrefabId = 5701;
constexpr uint64 LevelId = 5702;
constexpr uint64 MissingPrefabId = 5703;
constexpr const char* PrefabPath = "/Game/Prefabs/Lamp";
constexpr const char* LevelPath = "/Game/Maps/Placed";
// 배치 인스턴스 Guid다(FirstInstance가 GuidLess 앞).
constexpr Guid FirstInstance{0x504c4143ull, 1};
constexpr Guid SecondInstance{0x504c4143ull, 2};
// 인스턴스에서 바꾼 part 값과 원형을 다시 저장할 때의 part 값이다.
constexpr int32 ChangedSetting = 42;
constexpr int32 RevisedSetting = 3;
// 배치 원점(cm)이다.
constexpr double FirstX = 100.0;
constexpr double SecondY = 200.0;

Transform At(double x, double y, double z) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, z);
    return at;
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 배치 장면이다: Prefab·Level hook을 건 편집기 패키지 집합, 쓰기 잠금, 원형을 저장하는 저작 World와
// 빈 레벨 패키지.
struct PlacementScene {
    explicit PlacementScene(const char* name) noexcept
        : sources(env.allocator), root(name), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), names(env.allocator) {
        ready = env.Ready() && names.Initialize().IsOk() &&
                RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                RegisterPrefabTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                MakeSources(env, sources) && root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) && project.Rebuild();
        if (!ready) {
            return;
        }

        auto prefabHooks = RegisterPrefabAssetHooks(hooks);
        auto levelHooks = RegisterLevelAssetHooks(hooks);
        ready = prefabHooks.IsOk() && levelHooks.IsOk();
        if (!ready) {
            return;
        }

        prefabRegistration = Move(prefabHooks.Value());
        levelRegistration = Move(levelHooks.Value());
        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made) {
            ready = false;
            return;
        }

        set = Move(made.Value());
        ready = set->Initialize().IsOk() && lock.Acquire(project.layout, 0).IsOk() && Author() &&
                NewLevel();
    }

    ~PlacementScene() {
        if (author.Get() != nullptr) {
            CHECK(author->Shutdown());
        }

        author.Reset();
        CHECK(names.Shutdown());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 salt) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Editor;
        desc.context = {0x504c4357ull, salt};
        // 추가 노드 이름을 수집한다(이름 풀 필요 — 편집기 World와 같다).
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return UniquePtr<World>();
        }

        return Move(made.Value());
    }

    // SubobjectActor 하나를 root로 프리팹 패키지를 만든다.
    bool Author() noexcept {
        author = MakeWorld("PlacementAuthor", 1);
        if (author.Get() == nullptr) {
            return false;
        }

        auto level = author->CreateLevel("Author");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto actor = author->SpawnActor<SubobjectActor>(params);
        auto logical = ParseLogicalPath(env.allocator, PrefabPath);
        if (!actor || !logical ||
            !set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(PrefabId))) {
            return false;
        }

        authored = actor.Value();
        return SaveAuthored();
    }

    bool SaveAuthored() noexcept {
        const ObjectHandle roots[] = {authored};
        return SavePrefab(env.allocator, *set, lock, *author, roots, PrefabNodeGuids{},
                          FixedId(PrefabId))
            .IsOk();
    }

    bool NewLevel() noexcept {
        auto logical = ParseLogicalPath(env.allocator, LevelPath);
        return logical &&
               NewLevelAsset(env.allocator, *set, env.types, logical.Value(), FixedId(LevelId))
                   .IsOk();
    }

    // 레벨 패키지의 지금 본문 byte를 out에 복사한다.
    bool Body(Array<uint8>& out) noexcept {
        out.Clear();
        auto package = set->Open(FixedId(LevelId));
        const EditorPackageInfo* info = set->Find(FixedId(LevelId));
        if (!package || info == nullptr || info->store == nullptr) {
            return false;
        }

        auto representative =
            set->Registry().FindChild(set->Access(), package.Value(), StringView());
        const LevelAsset* asset =
            representative ? Pointer<LevelAsset>(set->Registry(), representative.Value()) : nullptr;
        if (asset == nullptr) {
            return false;
        }

        auto bytes = info->store->ReadBulk(asset->body);
        return bytes && out.TryAppend(bytes.Value());
    }

    AssetEnv env;
    Sources sources;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration prefabRegistration;
    AssetTypeHookRegistration levelRegistration;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    NamePool names;
    UniquePtr<World> author;
    ObjectHandle authored{};
    bool ready = false;
};

// 저작 원형의 part 값을 바꾼다.
bool SetPartSetting(World& world, ObjectHandle actor, int32 value) noexcept {
    auto part = world.With<SubobjectActor>(
        actor, [](SubobjectActor& owner) noexcept { return owner.Part(); });
    if (!part) {
        return false;
    }

    return world
        .With<SubobjectSceneComponent>(part.Value(),
                                       [value](SubobjectSceneComponent& scene) noexcept {
                                           scene.setting = value;
                                           return true;
                                       })
        .IsOk();
}

int32 PartSetting(World& world, ObjectHandle actor) noexcept {
    auto part = world.With<SubobjectActor>(
        actor, [](SubobjectActor& owner) noexcept { return owner.Part(); });
    if (!part) {
        return -1;
    }

    auto value = world.With<SubobjectSceneComponent>(
        part.Value(), [](SubobjectSceneComponent& scene) noexcept { return scene.setting; });
    return value ? value.Value() : -1;
}

Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 편집 World 하나와 그 prefab 상태다(배치 hook·편집기 sync).
struct EditorSide {
    explicit EditorSide(PlacementScene& owner) noexcept : scene(owner), cache(owner.env.allocator) {
    }

    ~EditorSide() {
        sync.Reset();
        placements.Reset();
        prefabs.Reset();
        if (world.Get() != nullptr && !shutDown) {
            CHECK(world->Shutdown());
        }
    }

    bool Start(uint64 salt, bool withSync = true) noexcept {
        world = scene.MakeWorld("PlacementEditor", salt);
        if (world.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(scene.env.allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        source.set = scene.set.Get();
        source.cache = &cache;
        source.types = &scene.env.types;
        source.allocator = &scene.env.allocator;
        auto bound = PrefabLevelPlacements::Create(scene.env.allocator, *prefabs,
                                                   MakePrefabPlacementArchetypes(source));
        if (!bound) {
            return false;
        }

        placements = Move(bound.Value());
        if (!withSync) {
            return true;
        }

        auto synced = PrefabPlacementSync::Create(scene.env.allocator, *placements);
        if (!synced) {
            return false;
        }

        sync = Move(synced.Value());
        return true;
    }

    Result<LevelOpenResult> Open() noexcept {
        auto opened = OpenLevel(scene.env.allocator, *scene.set, *world, FixedId(LevelId));
        if (opened) {
            level = opened.Value().level;
        }

        return opened;
    }

    // asset 원형의 지금 revision이다.
    ContentHash Revision(uint64 asset = PrefabId) noexcept {
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(source);
        auto archetype = archetypes.resolve(FixedId(asset), archetypes.user);
        CHECK(archetype);
        return archetype ? archetype.Value()->ResolvedRevision() : ContentHash{};
    }

    // 배치 기록 하나를 만든다(지금 원형 revision).
    bool Placement(Guid instance, uint64 asset, const Transform& at,
                   PrefabPlacement& out) noexcept {
        out.instanceGuid = instance;
        out.transform = at;
        out.baseRevision = asset == PrefabId ? Revision() : ContentHash{};
        return out.prefab.TryAssign(FixedId(asset), StringView()).IsOk();
    }

    Result<PrefabInstanceId> Place(Guid instance, const Transform& at) noexcept {
        PrefabPlacement placement(scene.env.allocator);
        if (!Placement(instance, PrefabId, at, placement)) {
            return Result<PrefabInstanceId>::Failure(ErrorCode::InvalidArgument);
        }

        return SpawnPrefabPlacement(*placements, level, placement);
    }

    Result<LevelSaveResult> Save(AssetDiagnostic* failure = nullptr) noexcept {
        if (auto settled = world->Settle(); !settled) {
            return Result<LevelSaveResult>::Failure(settled.Error());
        }

        return SaveLevel(scene.env.allocator, *scene.set, scene.lock, *world, level,
                         FixedId(LevelId), failure);
    }

    ObjectHandle ActorOf(PrefabInstanceId id) noexcept {
        const PrefabInstanceRecord* record = prefabs->FindInstance(id);
        return record != nullptr && !record->actors.IsEmpty() ? record->actors[0] : ObjectHandle{};
    }

    PlacementScene& scene;
    PrefabArchetypeCache cache;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    PrefabEditorArchetypes source;
    UniquePtr<PrefabLevelPlacements> placements;
    UniquePtr<PrefabPlacementSync> sync;
    ObjectHandle level{};
    bool shutDown = false;
};

// 시험 sync 몫이다(sync 몫 안 SetSync 결과·실패 주입).
struct SyncProbe {
    uint32 calls = 0;
    ErrorCode setInside = ErrorCode::None;
    ErrorCode fail = ErrorCode::None;
};

Result<void> ProbeSync(PrefabLevelPlacements& placements, ObjectHandle, Array<InstancedStruct<>>&,
                       void* user) noexcept {
    SyncProbe& probe = *static_cast<SyncProbe*>(user);
    ++probe.calls;
    PrefabPlacementSyncHook again;
    again.sync = &ProbeSync;
    again.user = user;
    probe.setInside = ErrorOf(placements.SetSync(again));
    if (probe.fail != ErrorCode::None) {
        return Result<void>::Failure(probe.fail);
    }

    return Result<void>::Success();
}

usize PlacementCount(World& world, ObjectHandle level) noexcept {
    auto count =
        world.With<Level>(level, [](Level& value) noexcept { return value.Placements().Size(); });
    return count ? count.Value() : 0;
}

} // namespace

// 저장은 펼친 Actor 없이 배치 기록(instanceGuid 순·override·세션 추가 노드)을 남기고 같은 상태면
// 같은 본문이다. 새 편집 World로 열면 같은 파생 Entity ID·앵커·override 값·추가 노드 NodeGuid로
// 펼친다.
TEST(PrefabPlacement_LevelSaveRoundTrip) {
    PlacementScene scene("prefab-placement-roundtrip");
    REQUIRE(scene.ready);
    Guid firstEntity;
    Guid extraNode;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(!opened.Value().readOnly);
        // 뒤 Guid를 먼저 놓아도 저장 순서는 instanceGuid 순이다.
        auto second = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
        REQUIRE(second);
        auto first = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(first);
        const ObjectHandle actor = side.ActorOf(first.Value());
        REQUIRE(!actor.IsNull());
        REQUIRE(SetPartSetting(*side.world, actor, ChangedSetting));
        auto extra = side.world->AddComponent<SaveComponent>(actor);
        REQUIRE(extra);
        auto node = side.sync->NodeGuid(extra.Value());
        REQUIRE(node);
        extraNode = node.Value();
        firstEntity = EntityOf(*side.world, actor);
        REQUIRE(side.Save());

        const ContentHash revision = side.Revision();
        auto shape = side.world->With<Level>(side.level, [&](Level& value) noexcept {
            if (!value.Actors().IsEmpty() || value.Placements().Size() != 2) {
                return false;
            }

            const PrefabPlacement* a = value.Placements()[0].Get<PrefabPlacement>();
            const PrefabPlacement* b = value.Placements()[1].Get<PrefabPlacement>();
            return a != nullptr && b != nullptr && a->instanceGuid == FirstInstance &&
                   b->instanceGuid == SecondInstance && a->prefab.asset == FixedId(PrefabId) &&
                   a->transform.translation == Vec3d(FirstX, 0.0, 0.0) &&
                   !a->overrides.values.IsEmpty() && a->overrides.added.Size() == 1 &&
                   b->overrides.values.IsEmpty() && b->overrides.added.IsEmpty() &&
                   a->baseRevision == revision;
        });
        REQUIRE(shape);
        CHECK(shape.Value());

        // 같은 상태로 다시 저장하면 같은 본문이다(결정성).
        Array<uint8> once(scene.env.allocator);
        REQUIRE(scene.Body(once));
        REQUIRE(side.Save());
        Array<uint8> twice(scene.env.allocator);
        REQUIRE(scene.Body(twice));
        CHECK(once.Size() == twice.Size());
        bool same = once.Size() == twice.Size();
        for (usize index = 0; same && index < once.Size(); ++index) {
            same = once[index] == twice[index];
        }

        CHECK(same);
        CHECK(side.placements->Stats().spawned == 2);
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(3));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(opened.Value().failedPlacements == 0 && !opened.Value().readOnly);
        CHECK(side.prefabs->InstanceCount() == 2);
        CHECK(side.placements->Stats().spawned == 2);
        CHECK(side.placements->Stats().revisionChanged == 0);
        const PrefabInstanceId first = side.prefabs->FindInstanceByGuid(FirstInstance);
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(first);
        REQUIRE(record != nullptr);
        CHECK(record->transform.translation == Vec3d(FirstX, 0.0, 0.0));
        REQUIRE(!record->actors.IsEmpty());
        const ObjectHandle actor = record->actors[0];
        CHECK(EntityOf(*side.world, actor) == firstEntity);
        CHECK(PartSetting(*side.world, actor) == ChangedSetting);
        REQUIRE(record->added.Size() == 1);
        CHECK(record->added[0].node == extraNode && !record->added[0].handle.IsNull());
        auto anchor = side.world->GetComponentAnchor(RootOf(*side.world, actor));
        REQUIRE(anchor);
        CHECK(anchor.Value().translation == Vec3d(FirstX, 0.0, 0.0));
        // 열린 레벨의 영속 actors에도 펼친 Actor가 없다.
        auto persistent = side.world->With<Level>(
            side.level, [](Level& value) noexcept { return value.Actors().Size(); });
        REQUIRE(persistent);
        CHECK(persistent.Value() == 0);
    }
}

// 부착 부모가 있는 추적 인스턴스는 배치 기록에 담을 수 없어 저장 실패다. 펼친 노드를 weak로
// 가리키는 영속 객체도 배치 참조 행(PF5f) 전까지 저장 거부(ExpandedPrefabReference)다.
TEST(PrefabPlacement_SaveRejectsAttachedInstanceAndExpandedWeakReference) {
    PlacementScene scene("prefab-placement-reject");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(4));
    REQUIRE(side.Open());
    SpawnParams params;
    params.level = side.level;
    // 영속 Actor의 SceneComponent가 부착 기준이다.
    auto holder = side.world->SpawnActor<SaveActor>(params);
    REQUIRE(holder);
    auto attachable = side.world->AddComponent<SaveComponent>(holder.Value());
    REQUIRE(attachable);
    const ObjectHandle holderRoot = attachable.Value();
    // 기준선: 영속 Actor만 있는 레벨은 저장된다.
    CHECK(side.Save());

    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
    auto archetype = archetypes.resolve(FixedId(PrefabId), archetypes.user);
    REQUIRE(archetype);
    SpawnPrefabParams attached;
    attached.level = side.level;
    attached.instanceGuid = FirstInstance;
    attached.tracked = true;
    attached.attachParent = holderRoot;
    auto spawned = SpawnPrefabArchetype(*side.prefabs, archetype.Value(), attached);
    REQUIRE(spawned);
    CHECK(side.Save().Error() == ErrorCode::InvalidArgument);
    PrefabPlacement captured(scene.env.allocator);
    CHECK(CapturePrefabPlacement(*side.prefabs, spawned.Value().instance, {}, captured).Error() ==
          ErrorCode::InvalidArgument);
    for (const ObjectHandle actor : spawned.Value().actors) {
        REQUIRE(side.world->DestroyActor(actor));
    }

    REQUIRE(side.world->Settle());
    CHECK(side.prefabs->InstanceCount() == 0);
    // 부착 인스턴스를 지우면 다시 저장된다.
    CHECK(side.Save());

    auto placed = side.Place(SecondInstance, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle expandedRoot = RootOf(*side.world, side.ActorOf(placed.Value()));
    REQUIRE(!expandedRoot.IsNull());
    REQUIRE(side.world->With<SceneComponent>(
        holderRoot, [&](SceneComponent& value) noexcept { return value.AttachTo(expandedRoot); }));
    AssetDiagnostic failure;
    CHECK(side.Save(&failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::ExpandedPrefabReference);

    // 부착을 풀면 저장된다.
    REQUIRE(side.world->With<SceneComponent>(
        holderRoot, [](SceneComponent& value) noexcept { return value.Detach(); }));
    CHECK(side.Save());
}

// 저장한 baseRevision과 지금 원형이 다르면 Warning 뒤 지금 원형으로 펼친다. 원형 공급이 실패한
// 배치(없는 prefab)는 건너뛰고 나머지는 펼친다 — 열기는 읽기 전용이다.
TEST(PrefabPlacement_OpenWarnsOnRevisionAndSkipsFailedPlacement) {
    PlacementScene scene("prefab-placement-revision");
    REQUIRE(scene.ready);
    {
        // 편집기 sync 없이(원소를 그대로 옮겨 적는다) 배치 기록을 직접 둔다.
        EditorSide side(scene);
        REQUIRE(side.Start(5, false));
        REQUIRE(side.Open());
        Array<InstancedStruct<>> placements(scene.env.allocator);
        const Guid instances[] = {FirstInstance, SecondInstance};
        const uint64 assets[] = {PrefabId, MissingPrefabId};
        for (usize index = 0; index < 2; ++index) {
            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
            REQUIRE(side.Placement(instances[index], assets[index], At(FirstX, 0.0, 0.0),
                                   *element.Get<PrefabPlacement>()));
            REQUIRE(placements.TryPushBack(Move(element)));
        }

        REQUIRE(side.world->SetLevelPlacements(side.level, Move(placements)));
        REQUIRE(side.Save());
        CHECK(PlacementCount(*side.world, side.level) == 2);
    }

    REQUIRE(SetPartSetting(*scene.author, scene.authored, RevisedSetting));
    REQUIRE(scene.SaveAuthored());

    EditorSide side(scene);
    REQUIRE(side.Start(6));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && opened.Value().readOnly);
    CHECK(side.placements->Stats().spawned == 1);
    CHECK(side.placements->Stats().failed == 1);
    CHECK(side.placements->Stats().revisionChanged == 1);
    REQUIRE(side.prefabs->InstanceCount() == 1);
    const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(!actor.IsNull());
    CHECK(PartSetting(*side.world, actor) == RevisedSetting);
}

// 편집 undo 짝: Capture → 인스턴스 Actor 파괴 → (Settle 전에는 같은 열쇠 AlreadyExists) → Settle →
// SpawnPrefabPlacement가 같은 파생 Entity ID·값으로 되살린다.
TEST(PrefabPlacement_CaptureDestroySpawnRoundTrip) {
    PlacementScene scene("prefab-placement-undo");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(7));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    REQUIRE(SetPartSetting(*side.world, actor, ChangedSetting));
    const Guid entity = EntityOf(*side.world, actor);

    PrefabPlacement captured(scene.env.allocator);
    PrefabPlacementCaptureInput input;
    input.guids = side.sync->Guids();
    REQUIRE(CapturePrefabPlacement(*side.prefabs, placed.Value(), input, captured));
    CHECK(captured.instanceGuid == FirstInstance);
    CHECK(captured.prefab.asset == FixedId(PrefabId));
    CHECK(!captured.overrides.values.IsEmpty());

    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Array<ObjectHandle> actors(scene.env.allocator);
    REQUIRE(actors.TryAppend(record->actors.View()));
    for (const ObjectHandle each : actors) {
        REQUIRE(side.world->DestroyActor(each));
    }

    CHECK(SpawnPrefabPlacement(*side.placements, side.level, captured).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(side.world->Settle());
    CHECK(side.prefabs->InstanceCount() == 0);
    auto restored = SpawnPrefabPlacement(*side.placements, side.level, captured);
    REQUIRE(restored);
    const ObjectHandle again = side.ActorOf(restored.Value());
    CHECK(EntityOf(*side.world, again) == entity);
    CHECK(PartSetting(*side.world, again) == ChangedSetting);
}

// hook 소유 규칙: World 묶음은 서비스 수명 동안 하나(겹쳐 묶기 AlreadyExists), sync 몫 안 SetSync는
// Busy, 실패한 sync는 배치 기록을 그대로 두고, 소멸은 World 종료 뒤에도 묶음을 푼다.
TEST(PrefabPlacement_SyncOwnershipRules) {
    PlacementScene scene("prefab-placement-ownership");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(8, false));
    REQUIRE(side.Open());
    const TypeId type = GeneratedType<PrefabPlacement>::Id();
    LevelPlacementHooks other;
    other.spawn = [](World&, ObjectHandle, Span<const uint32>, void*) noexcept {
        return Result<uint32>::Success(0);
    };
    CHECK(side.world->BindLevelPlacementHooks(type, other).Error() == ErrorCode::AlreadyExists);

    // sync 몫이 없으면 원소를 그대로 옮겨 적는다.
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(side.Placement(FirstInstance, PrefabId, At(0.0, 0.0, 0.0),
                           *element.Get<PrefabPlacement>()));
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(side.world->SetLevelPlacements(side.level, Move(placements)));
    REQUIRE(side.world->SyncLevelPlacements(side.level));
    CHECK(PlacementCount(*side.world, side.level) == 1);

    SyncProbe probe;
    PrefabPlacementSyncHook hook;
    hook.sync = &ProbeSync;
    hook.user = &probe;
    CHECK(side.placements->SetSync(PrefabPlacementSyncHook{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(side.placements->SetSync(hook));
    REQUIRE(side.world->SyncLevelPlacements(side.level));
    CHECK(probe.calls == 1 && probe.setInside == ErrorCode::Busy);
    // 아무것도 내지 않는 sync 몫이라 기록이 비었다.
    CHECK(PlacementCount(*side.world, side.level) == 0);

    probe.fail = ErrorCode::InvalidArgument;
    Array<InstancedStruct<>> again(scene.env.allocator);
    InstancedStruct<> kept;
    REQUIRE(kept.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(
        side.Placement(SecondInstance, PrefabId, At(0.0, 0.0, 0.0), *kept.Get<PrefabPlacement>()));
    REQUIRE(again.TryPushBack(Move(kept)));
    REQUIRE(side.world->SetLevelPlacements(side.level, Move(again)));
    CHECK(side.world->SyncLevelPlacements(side.level).Error() == ErrorCode::InvalidArgument);
    CHECK(PlacementCount(*side.world, side.level) == 1);
    side.placements->ClearSync();

    // 소멸이 묶음을 푼다(다시 묶을 수 있다). World 종료 뒤 소멸도 묶음을 푼다.
    side.placements.Reset();
    REQUIRE(side.world->BindLevelPlacementHooks(type, other));
    REQUIRE(side.world->UnbindLevelPlacementHooks(type));
    auto rebound = PrefabLevelPlacements::Create(scene.env.allocator, *side.prefabs,
                                                 MakePrefabPlacementArchetypes(side.source));
    REQUIRE(rebound);
    side.placements = Move(rebound.Value());
    REQUIRE(side.world->Shutdown());
    side.shutDown = true;
    side.placements.Reset();
    CHECK(side.world->UnbindLevelPlacementHooks(type).Error() == ErrorCode::NotFound);
}

} // namespace rocks::prefab_placement_tests_file
