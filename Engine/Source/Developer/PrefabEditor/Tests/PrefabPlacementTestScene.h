#pragma once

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
#include <Object/ModuleRegistration.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabPlacementEntityValues.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <PrefabEditor/PrefabPlacementSoftValues.h>
#include <PrefabEditor/PrefabPlacementTypes.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <Serialization/Archive.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 레벨 배치 시험의 공용 장면이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2·PF5e3):
// Prefab·Level hook을 건 편집기 패키지 집합과 원형 저작 World(PlacementScene), 배치 hook·편집기
// sync를 건 편집 World(EditorSide), 원형 part 값·Entity ID 도우미.
namespace rocks::prefab_placement_test {

using namespace editor_set_test;
using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerComponent;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectSceneComponent;

constexpr uint64 PrefabId = 5701;
constexpr uint64 LevelId = 5702;
constexpr uint64 MissingPrefabId = 5703;
constexpr const char* PrefabPath = "/Game/Prefabs/Lamp";
constexpr const char* LevelPath = "/Game/Maps/Placed";
// 배치 인스턴스 Guid다(FirstInstance가 GuidLess 앞).
constexpr Guid FirstInstance{0x504c4143ull, 1};
constexpr Guid SecondInstance{0x504c4143ull, 2};
constexpr Guid ThirdInstance{0x504c4143ull, 3};
// 세션 표가 추가 노드에 주는 NodeGuid다.
constexpr Guid SessionNode{0x53455353ull, 1};
// 인스턴스에서 바꾼 part 값과 원형을 다시 저장할 때의 part 값이다.
constexpr int32 ChangedSetting = 42;
constexpr int32 RevisedSetting = 3;
// 배치 원점(cm)이다.
constexpr double FirstX = 100.0;
constexpr double SecondY = 200.0;

inline Transform At(double x, double y, double z) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, z);
    return at;
}

inline ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 원형에 없는 노드(VanishedSoftNode)의 SaveActor::asset 값 항목 하나로 target을 Soft로 가리키는
// override 집합을 out에 만든다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.4절 PF7g2 —
// 적용은 고아로 두고 추적 기록 unapplied가 다시 모아 저장한다. payload byte 안이라 본문 인코딩은
// 이 값을 보지 못한다).
inline constexpr Guid VanishedSoftNode{0x534f4654ull, 1};

inline bool MakeSoftOrphanSet(AssetId target, PrefabOverrideSet& out) noexcept {
    Guid assetField{};
    for (const FieldSchema& field : GeneratedType<SaveActor>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "asset") {
            assetField = field.id;
        }
    }

    Allocator& allocator = out.addresses.GetAllocator();
    PrefabNodeAddress address(allocator);
    address.node = VanishedSoftNode;
    ArchiveWriter soft(allocator);
    PrefabValueOverride value(allocator);
    value.address = 1;
    value.wireType = static_cast<uint32>(WireType::SoftObjectReference);
    if (assetField == Guid{} || !out.addresses.TryPushBack(Move(address)) ||
        !soft.WriteGuid(target.value) || !soft.WriteString("") ||
        !value.path.TryPushBack(assetField) || !value.payload.TryAppend(soft.View()) ||
        !out.values.TryPushBack(Move(value)) ||
        !out.typeVersions.TryPushBack(PrefabTypeVersion{
            GeneratedType<SaveActor>::Id(), GeneratedType<SaveActor>::Schema().version})) {
        return false;
    }

    out.archetypeNodes = 1;
    return ValidatePrefabOverrideSet(allocator, out, PrefabOverrideSource::Caller).IsOk();
}

// 시험 fixture 모듈 타입을 등록한다(PrefabPlacementTestScene.cpp — 모듈 생성 헤더는 .cpp에서만).
Result<void> RegisterPlacementFixtureTypes(ModuleRegistration& modules) noexcept;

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
                RegisterPlacementFixtureTypes(env.modules).IsOk() && MakeSources(env, sources) &&
                root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) && project.Rebuild();
        if (!ready) {
            return;
        }

        auto prefabHooks = RegisterPrefabAssetHooks(hooks);
        auto levelHooks = RegisterLevelAssetHooks(hooks);
        // 레벨 복제의 배치 다시 매기기 hook이다(14.9절 PF5g1 — 제품 등록과 같다).
        auto remapHooks = RegisterPrefabPlacementRemap(hooks);
        // 레벨 저장의 배치 override Soft 값 hook이다(16.36.3절 N3 — 제품 등록과 같다).
        auto softHooks = RegisterPrefabPlacementSoftValues(hooks);
        // 레벨 저장의 배치 추가 노드 타입 hook이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5
        // — 제품 등록과 같다).
        auto typeHooks = RegisterPrefabPlacementTypes(hooks);
        // 레벨 저장·쿠킹의 배치 override Entity 값 hook이다(31-GroupDuplicate.ko.md 16.39.2절
        // PA1f3c4 — 제품 등록과 같다).
        auto entityHooks = RegisterPrefabPlacementEntityValues(hooks);
        ready = prefabHooks.IsOk() && levelHooks.IsOk() && remapHooks.IsOk() && softHooks.IsOk() &&
                typeHooks.IsOk() && entityHooks.IsOk();
        if (!ready) {
            return;
        }

        prefabRegistration = Move(prefabHooks.Value());
        levelRegistration = Move(levelHooks.Value());
        remapRegistration = Move(remapHooks.Value());
        softRegistration = Move(softHooks.Value());
        typesRegistration = Move(typeHooks.Value());
        entityRegistration = Move(entityHooks.Value());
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

    UniquePtr<World> MakeWorld(const char* name, uint64 salt,
                               WorldKind kind = WorldKind::Editor) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.context = {0x504c4357ull, salt};
        // 추가 노드 이름을 수집한다(이름 풀 필요 — 편집기 World와 같다). worldNames가 있으면 그
        // pool이다(prefab 중첩 저장은 패키지 집합과 같은 pool을 요구한다 — 15.29.3절).
        desc.objects.names = worldNames != nullptr ? worldNames : &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = worldSubsystems;
        desc.outerSubsystems = worldOuter;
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
        return SavePrefab(env.allocator, *set, lock, *author, MakePrefabBodySaveInput(roots),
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
    AssetTypeHookRegistration remapRegistration;
    AssetTypeHookRegistration softRegistration;
    AssetTypeHookRegistration typesRegistration;
    AssetTypeHookRegistration entityRegistration;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    NamePool names;
    // 뒤에 만드는 World의 이름 pool이다(null이면 names — 저작 World는 생성자에서 만든다).
    NamePool* worldNames = nullptr;
    // 뒤에 만드는 World의 Subsystem 종류와 바깥 계층 조회 창이다(기본은 없음 — Sparks 클래스를 담은
    // prefab 시험이 스크립트 session을 묶는다). 배열은 World를 만들 때까지 산다.
    Span<const WorldSubsystemType> worldSubsystems;
    OuterSubsystemLookup worldOuter;
    UniquePtr<World> author;
    ObjectHandle authored{};
    bool ready = false;
};

// 저작 원형의 part 값을 바꾼다.
inline bool SetPartSetting(World& world, ObjectHandle actor, int32 value) noexcept {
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

inline int32 PartSetting(World& world, ObjectHandle actor) noexcept {
    auto part = world.With<SubobjectActor>(
        actor, [](SubobjectActor& owner) noexcept { return owner.Part(); });
    if (!part) {
        return -1;
    }

    auto value = world.With<SubobjectSceneComponent>(
        part.Value(), [](SubobjectSceneComponent& scene) noexcept { return scene.setting; });
    return value ? value.Value() : -1;
}

inline Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

inline ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// actor의 part(SubobjectSceneComponent — 원형 노드)다.
inline ObjectHandle PartOf(World& world, ObjectHandle actor) noexcept {
    auto part = world.With<SubobjectActor>(
        actor, [](SubobjectActor& owner) noexcept { return owner.Part(); });
    return part ? part.Value() : ObjectHandle{};
}

// level에 Holder Actor 하나와 그 펼친 노드 참조 probe Component를 둔다(Prefab 14.8절 — probe
// handle, 실패하면 null).
template <class Holder>
ObjectHandle SpawnProbe(World& world, ObjectHandle level) noexcept {
    SpawnParams params;
    params.level = level;
    auto holder = world.SpawnActor<Holder>(params);
    if (!holder) {
        return ObjectHandle{};
    }

    auto probe = world.AddComponent<ExpandedReferenceProbe>(holder.Value());
    return probe ? probe.Value() : ObjectHandle{};
}

// level 영속 Actor들의 Component 가운데 첫 probe다(없으면 null).
inline ObjectHandle FindProbe(World& world, ObjectHandle level) noexcept {
    Array<ObjectHandle> components(world.Objects().ObjectAllocator());
    (void)world.With<Level>(level, [&](Level& value) noexcept {
        for (const ObjectHandle actor : value.Actors()) {
            (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
                (void)components.TryAppend(owner.Components());
            });
        }
    });
    for (const ObjectHandle component : components) {
        if (world.With<ExpandedReferenceProbe>(component,
                                               [](ExpandedReferenceProbe&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// probe의 weak 자리 값이다.
struct ProbeView {
    ObjectHandle single{};
    ObjectHandle link{};
    ObjectHandle first{};
    usize listSize = 0;
};

inline ProbeView ReadProbe(World& world, ObjectHandle probe) noexcept {
    auto read =
        world.With<ExpandedReferenceProbe>(probe, [](ExpandedReferenceProbe& value) noexcept {
            ProbeView out;
            out.single = value.single.Handle();
            out.link = value.link.target.Handle();
            out.listSize = value.list.Size();
            out.first = value.list.IsEmpty() ? ObjectHandle{} : value.list[0].Handle();
            return out;
        });
    return read ? read.Value() : ProbeView{};
}

// level에 남은 펼친 노드 참조 행 수다(읽지 못하면 usize 최대).
inline usize RowCount(World& world, ObjectHandle level) noexcept {
    auto count = world.With<Level>(
        level, [](Level& value) noexcept { return value.ExpandedReferences().Size(); });
    return count ? count.Value() : static_cast<usize>(-1);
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

    // kind는 Tryout World 모의에 쓴다(편집기 구성 PrefabWorld를 묶는 것은 같다 — 14.9절).
    bool Start(uint64 salt, bool withSync = true, WorldKind kind = WorldKind::Editor) noexcept {
        world = scene.MakeWorld("PlacementEditor", salt, kind);
        if (world.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(
            prefabAllocator != nullptr ? *prefabAllocator : scene.env.allocator, desc);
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
        auto archetype = archetypes.resolve(FixedId(asset), nullptr, archetypes.user);
        CHECK(archetype);
        return archetype ? archetype.Value().archetype->ResolvedRevision() : ContentHash{};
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
    // Start 전에 두면 PrefabWorld가 이것을 쓴다(할당 실패 시험). EditorSide보다 오래 산다.
    Allocator* prefabAllocator = nullptr;
    UniquePtr<PrefabWorld> prefabs;
    PrefabEditorArchetypes source;
    UniquePtr<PrefabLevelPlacements> placements;
    UniquePtr<PrefabPlacementSync> sync;
    ObjectHandle level{};
    bool shutDown = false;
};

} // namespace rocks::prefab_placement_test
