#pragma once

#include "PrefabPlacementTestScene.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetRuntime/PackageWriter.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <PrefabEditor/PrefabCook.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>

// 레벨·프리팹 쿠킹 시험 장치다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.5절 PF8b): 제품 등록과
// 같은 레벨·프리팹 처리기 묶음(배치 쿠커 연결), 배치 장면 패키지 하나의 쿠킹 문맥, 쿠킹 prefab에서
// 빠지는 EditorOnly 노드를 둔 원형 저작.
namespace rocks::prefab_level_cook_test {

using namespace prefab_placement_test;
using world_fixture::AssetValueScene;
using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerScene;
using world_fixture::EditorValueScene;
using world_fixture::ReferenceProbeComponent;

// 원형에 더하는 Component의 NodeGuid다(EditorOnly 값 노드·지울 수 있는 일반 노드·EditorOnly
// 필드가 있는 일반 노드).
constexpr Guid ValueMarkerNode{0x564d524bull, 1};
constexpr Guid ExtraPartNode{0x45585452ull, 1};
constexpr Guid AssetValueNode{0x41564c53ull, 1};
// 배치 값 항목이 넣는 int 값이다.
constexpr int32 MarkerValue = 7;

// 레벨·프리팹 처리기와 그 등록 표다. placementCooker가 참이면 prefab 처리기를 레벨 처리기의
// PrefabPlacement 배치 쿠커로 건다(제품 RegisterProductCookProcessors와 같다).
struct CookRig {
    CookRig(Allocator& allocator, TypeRegistry& types, bool placementCooker = true) noexcept
        : level(allocator), prefab(allocator), table(allocator, types, fallback) {
        ready = RegisterLevelCookProcessor(&level, table).IsOk() &&
                RegisterPrefabCookProcessor(&prefab, table).IsOk() &&
                (!placementCooker || RegisterPrefabPlacementCooker(level, prefab).IsOk());
    }

    DefaultCookProcessor fallback;
    LevelCookProcessor level;
    PrefabCookProcessor prefab;
    CookProcessorTable table;
    bool ready = false;
};

// 쿠킹 한 번의 출력이다.
struct CookOutput {
    explicit CookOutput(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 배치 장면 패키지 하나의 쿠킹 문맥이다(쿠킹 실행기가 채우는 칸 — 프로필·쿠커 판은 시험 로더가
// 받는 CookedOptions 값).
class CookCall {
public:
    CookCall(PlacementScene& scene, CookOutput& out) noexcept
        : scene_(scene), out_(out), profile_(scene.env.allocator), opener_(*scene.set, opens_) {
    }

    bool Prepare(uint64 id) noexcept {
        EditorPackageSet& set = *scene_.set;
        auto opened = set.Open(FixedId(id));
        auto entry = scene_.project.index.FindById(FixedId(id));
        const EditorPackageInfo* info = set.Find(FixedId(id));
        const PackageWriteOptions expected = CookedOptions();
        if (!opened || !entry || info == nullptr || !profile_.id.TryAssign(expected.profileId)) {
            return false;
        }

        context.allocator = &scene_.env.allocator;
        context.registry = &set.Registry();
        context.access = set.Access();
        context.package = opened.Value();
        context.entry = entry.Value();
        context.index = &scene_.project.index;
        context.hooks = &scene_.hooks;
        context.profile = &profile_;
        context.profileSettings = expected.profileSettings;
        context.cookerVersion = expected.cookerVersion;
        context.bulkSource = info->store;
        context.sink = &out_.sink;
        context.sidecar = &out_.sidecar;
        context.failure = &out_.failure;
        context.dependencies = &opener_;
        context.warnings = &out_.warnings;
        return true;
    }

    CookContext context;

private:
    PlacementScene& scene_;
    CookOutput& out_;
    TargetProfile profile_;
    uint64 opens_ = 0;
    EditorDependencyOpener opener_;
};

// id 패키지를 processor로 쿠킹한다.
inline Result<void> CookAsset(PlacementScene& scene, const CookProcessor& processor, uint64 id,
                              CookOutput& out) noexcept {
    CookCall call(scene, out);
    if (!call.Prepare(id)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return processor.Cook(call.context);
}

// 원형 저작이 더한 Component에 NodeGuid를 준다(SavePrefab guids).
struct AuthoredGuids {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const AuthoredGuids*>(user);
        if (handle == self->marker) {
            return Result<Guid>::Success(ValueMarkerNode);
        }

        if (handle == self->extra) {
            return Result<Guid>::Success(ExtraPartNode);
        }

        if (handle == self->value) {
            return Result<Guid>::Success(AssetValueNode);
        }

        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&AuthoredGuids::Lookup, this};
    }

    ObjectHandle marker{};
    ObjectHandle extra{};
    ObjectHandle value{};
};

// actor의 Component 가운데 T인 첫 것이다(없으면 null).
template <class T>
ObjectHandle FindComponent(World& world, ObjectHandle actor) noexcept {
    Array<ObjectHandle> components(world.Objects().ObjectAllocator());
    (void)world.With<Actor>(
        actor, [&](Actor& value) noexcept { (void)components.TryAppend(value.Components()); });
    for (const ObjectHandle component : components) {
        if (world.With<T>(component, [](T&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// 저작 원형의 part에 EditorValueScene(EditorOnly — 쿠킹 prefab에서 빠진다)을 붙이고, extra면 일반
// SaveComponent도 붙이고, editorRoot면 EditorMarkerActor를 둘째 뿌리로 더하고 part에
// AssetValueScene(EditorOnly 필드가 있는 일반 노드)을 붙여 다시 저장한다.
inline bool AuthorMarkedPrefab(PlacementScene& scene, bool extra = false,
                               bool editorRoot = false) noexcept {
    World& world = *scene.author;
    const ObjectHandle part = PartOf(world, scene.authored);
    auto marker = world.AddComponent<EditorValueScene>(scene.authored);
    if (part.IsNull() || !marker ||
        !world.With<SceneComponent>(
            marker.Value(), [&](SceneComponent& value) noexcept { return value.AttachTo(part); })) {
        return false;
    }

    AuthoredGuids guids;
    guids.marker = marker.Value();
    if (extra) {
        auto added = world.AddComponent<SaveComponent>(scene.authored);
        if (!added ||
            !world.With<SceneComponent>(added.Value(), [&](SceneComponent& value) noexcept {
                return value.AttachTo(part);
            })) {
            return false;
        }

        guids.extra = added.Value();
    }

    ObjectHandle editorActor{};
    if (editorRoot) {
        auto valued = world.AddComponent<AssetValueScene>(scene.authored);
        if (!valued ||
            !world.With<SceneComponent>(valued.Value(), [&](SceneComponent& value) noexcept {
                return value.AttachTo(part);
            })) {
            return false;
        }

        guids.value = valued.Value();
        SpawnParams params;
        auto level = world.With<Actor>(scene.authored,
                                       [](Actor& value) noexcept { return value.GetLevel(); });
        if (!level) {
            return false;
        }

        params.level = level.Value();
        auto spawned = world.SpawnActor<EditorMarkerActor>(params);
        if (!spawned) {
            return false;
        }

        editorActor = spawned.Value();
    }

    const ObjectHandle roots[] = {scene.authored, editorActor};
    const usize rootCount = editorRoot ? 2 : 1;
    return SavePrefab(
               scene.env.allocator, *scene.set, scene.lock, world,
               MakePrefabBodySaveInput(Span<const ObjectHandle>(roots, rootCount), guids.Guids()),
               FixedId(PrefabId))
        .IsOk();
}

// 저작 원형에서 extra SaveComponent를 지우고 다시 저장한다(배치 집합이 가리키던 노드가 사라진다).
inline bool RemoveExtraPart(PlacementScene& scene) noexcept {
    World& world = *scene.author;
    const ObjectHandle extra = FindComponent<SaveComponent>(world, scene.authored);
    const ObjectHandle marker = FindComponent<EditorValueScene>(world, scene.authored);
    if (extra.IsNull() || !world.DestroyComponent(extra) || !world.Settle()) {
        return false;
    }

    AuthoredGuids guids;
    guids.marker = marker;
    const ObjectHandle roots[] = {scene.authored};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, world,
                      MakePrefabBodySaveInput(roots, guids.Guids()), FixedId(PrefabId))
        .IsOk();
}

// 쿠킹 prefab에서 빠진 노드의 항목을 둔 배치를 저장한다(AuthorMarkedPrefab(editorRoot) 뒤):
// - 인스턴스의 EditorValueScene에 값·Soft 값(Base)을 준다(빠진 노드의 값 항목).
// - 인스턴스의 AssetValueScene EditorOnly 필드에 Soft 값(Base)을 준다(EditorOnly 필드 값 항목).
// - EditorValueScene 아래 EditorMarkerScene(EditorOnly 타입 추가 노드)을 붙인다.
// - 인스턴스의 EditorMarkerActor에 일반 SaveComponent(Outer가 빠진 주소 — 부모 사슬)를 더한다.
// - part 아래 일반 SaveComponent, EditorValueScene을 weak로 가리키는 ReferenceProbeComponent,
// EditorOnly
//   필드에 Soft 값(Base)을 둔 AssetValueScene(record의 EditorOnly 필드)을 더한다(남는 추가 노드).
inline bool SaveDroppedOverridesLevel(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    // 인스턴스 Actor 순서는 뿌리 순서가 아니다(Entity 순) — 타입으로 고른다.
    World& world = *side.world;
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    ObjectHandle actor{};
    ObjectHandle editorActor{};
    if (record != nullptr) {
        for (const ObjectHandle candidate : record->actors) {
            if (world.With<EditorMarkerActor>(candidate, [](EditorMarkerActor&) noexcept {})) {
                editorActor = candidate;
            } else if (world.With<SubobjectActor>(candidate, [](SubobjectActor&) noexcept {})) {
                actor = candidate;
            }
        }
    }

    const ObjectHandle part = PartOf(world, actor);
    const ObjectHandle marker = FindComponent<EditorValueScene>(world, actor);
    const ObjectHandle archetypeValue = FindComponent<AssetValueScene>(world, actor);
    auto editorValued =
        world.With<AssetValueScene>(archetypeValue, [&](AssetValueScene& value) noexcept {
            return value.editorAsset.TryAssign(FixedId(BaseId), StringView()).IsOk();
        });
    auto addedValue = world.AddComponent<AssetValueScene>(actor);
    if (!editorValued || !editorValued.Value() || !addedValue) {
        return false;
    }

    auto addedValued =
        world.With<AssetValueScene>(addedValue.Value(), [&](AssetValueScene& value) noexcept {
            return value.AttachTo(part).IsOk() &&
                   value.editorAsset.TryAssign(FixedId(BaseId), StringView()).IsOk();
        });
    if (!addedValued || !addedValued.Value()) {
        return false;
    }

    if (actor.IsNull() || part.IsNull() || marker.IsNull() || editorActor.IsNull() ||
        !world.AddComponent<SaveComponent>(editorActor)) {
        return false;
    }

    auto valued = world.With<EditorValueScene>(marker, [&](EditorValueScene& value) noexcept {
        value.value = MarkerValue;
        return value.asset.TryAssign(FixedId(BaseId), StringView()).IsOk();
    });
    auto child = world.AddComponent<EditorMarkerScene>(actor);
    auto live = world.AddComponent<SaveComponent>(actor);
    auto probe = world.AddComponent<ReferenceProbeComponent>(actor);
    if (!valued || !valued.Value() || !child || !live || !probe ||
        !world.With<SceneComponent>(
            child.Value(),
            [&](SceneComponent& value) noexcept { return value.AttachTo(marker); }) ||
        !world.With<SceneComponent>(
            live.Value(), [&](SceneComponent& value) noexcept { return value.AttachTo(part); }) ||
        !world.With<ReferenceProbeComponent>(probe.Value(),
                                             [&](ReferenceProbeComponent& value) noexcept {
                                                 value.weak = WeakObjectRef<Object>(marker);
                                             })) {
        return false;
    }

    return side.Save().IsOk();
}

// 배치의 추가 probe가 prefab에서 지운 노드를 weak로 가리키는 레벨을 만든다: extra SaveComponent가
// 있는 원형을 저장하고, 배치 probe가 그것을 가리키게 레벨을 저장한 뒤 원형에서 extra를 지운다.
inline bool SaveRemovedReferenceLevel(PlacementScene& scene) noexcept {
    if (!AuthorMarkedPrefab(scene, true)) {
        return false;
    }

    {
        EditorSide side(scene);
        if (!side.Start(2) || !side.Open()) {
            return false;
        }

        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        if (!placed) {
            return false;
        }

        World& world = *side.world;
        const ObjectHandle actor = side.ActorOf(placed.Value());
        const ObjectHandle extra = FindComponent<SaveComponent>(world, actor);
        auto probe = world.AddComponent<ReferenceProbeComponent>(actor);
        if (extra.IsNull() || !probe ||
            !world.With<ReferenceProbeComponent>(probe.Value(),
                                                 [&](ReferenceProbeComponent& value) noexcept {
                                                     value.weak = WeakObjectRef<Object>(extra);
                                                 }) ||
            !side.Save()) {
            return false;
        }
    }

    return RemoveExtraPart(scene);
}

// 추가 중첩 배치(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 6)의 기준 prefab(SaveActor
// 하나)과 노드가 모두 EditorOnly인 prefab(EditorMarkerActor 하나)이다.
constexpr uint64 HolderId = 5704;
constexpr const char* HolderPath = "/Game/Prefabs/Holder";
constexpr uint64 EditorOnlyPrefabId = 5705;
constexpr const char* EditorOnlyPrefabPath = "/Game/Prefabs/EditorOnlyMarker";
// 배치에 더한 추가 중첩 G의 NodeGuid와 층 원점이다.
constexpr Guid NestedLayerNode{0x4e4c4159ull, 1};
constexpr double NestedLayerY = 300.0;

// T 하나를 뿌리로 id prefab을 저작 World에 저장한다(node = 그 뿌리 NodeGuid).
template <class T>
bool AuthorSingleActorPrefab(PlacementScene& scene, uint64 id, const char* path,
                             Guid& node) noexcept {
    World& world = *scene.author;
    auto level =
        world.With<Actor>(scene.authored, [](Actor& value) noexcept { return value.GetLevel(); });
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    if (!level || !logical ||
        !scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto spawned = world.SpawnActor<T>(params);
    if (!spawned) {
        return false;
    }

    node = EntityOf(world, spawned.Value());
    const ObjectHandle roots[] = {spawned.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, world,
                      MakePrefabBodySaveInput(roots), FixedId(id))
        .IsOk();
}

// 4096 노드를 넘는 배치 시험(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.3절 PF8c3)의 층
// prefab(SaveActor BigLayerNodes개)과 둘째 추가 중첩 NodeGuid, 둘째 층 첫 Actor에 둘 점수다.
constexpr uint64 BigLayerId = 5713;
constexpr const char* BigLayerPath = "/Game/Prefabs/BigLayer";
constexpr uint32 BigLayerNodes = 3000;
constexpr Guid SecondLayerNode{0x4e4c4159ull, 2};
constexpr int32 BigLayerScore = 77;

// T count개를 뿌리로 id prefab을 저작 World에 저장한다(first = 첫 뿌리 NodeGuid).
template <class T>
bool AuthorManyActorPrefab(PlacementScene& scene, uint64 id, const char* path, uint32 count,
                           Guid& first) noexcept {
    World& world = *scene.author;
    auto level =
        world.With<Actor>(scene.authored, [](Actor& value) noexcept { return value.GetLevel(); });
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    if (!level || !logical ||
        !scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))) {
        return false;
    }

    Array<ObjectHandle> roots(scene.env.allocator);
    SpawnParams params;
    params.level = level.Value();
    for (uint32 index = 0; index < count; ++index) {
        auto spawned = world.SpawnActor<T>(params);
        if (!spawned || !roots.TryPushBack(spawned.Value())) {
            return false;
        }
    }

    first = EntityOf(world, roots[0]);
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, world,
                      MakePrefabBodySaveInput(roots.View()), FixedId(id))
        .IsOk();
}

// 추가 중첩 배치 레벨을 저장한다(B9 1·6): Holder 배치 하나에 G(nested — 층 뿌리 NodeGuid
// layerRoot)를 레벨 인스턴스 편집(AddLevelInstanceAddedNested)으로 더한다. layerValues면(G = Lamp,
// AuthorMarkedPrefab 뒤) G 층 EditorValueScene(EditorOnly 노드)에 MarkerValue, G 층 part(남는
// 노드)에 ChangedSetting을 둔다. layerComponent면 G 층 뿌리 Actor에 SaveComponent를 더한다(부모가
// [G, …] 원형 주소인 추가 노드). edit가 있으면 G 층 뿌리 Actor로 한 번 부른다(거짓이면 실패한다).
inline bool SaveNestedPlacementLevel(PlacementScene& scene, uint64 nested, Guid layerRoot,
                                     bool layerValues, bool layerComponent,
                                     bool (*edit)(World& world, ObjectHandle actor,
                                                  void* user) noexcept = nullptr,
                                     void* user = nullptr) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    PrefabPlacement placement(scene.env.allocator);
    if (!side.Placement(FirstInstance, HolderId, At(FirstX, 0.0, 0.0), placement)) {
        return false;
    }

    auto placed = SpawnPrefabPlacement(*side.placements, side.level, placement);
    if (!placed) {
        return false;
    }

    PrefabLevelInstanceEditInput input;
    input.sync = side.sync.Get();
    input.instance = placed.Value();
    auto added = AddLevelInstanceAddedNested(input, NestedLayerNode, FixedId(nested),
                                             At(0.0, NestedLayerY, 0.0));
    if (!added) {
        return false;
    }

    World& world = *side.world;
    const Guid layer[] = {NestedLayerNode};
    auto layerActor = FindPrefabNode(*side.prefabs, added.Value(), layer, layerRoot);
    if (!layerActor) {
        return false;
    }

    if (layerValues) {
        const ObjectHandle marker = FindComponent<EditorValueScene>(world, layerActor.Value());
        auto valued = world.With<EditorValueScene>(
            marker, [&](EditorValueScene& value) noexcept { value.value = MarkerValue; });
        if (marker.IsNull() || !valued ||
            !SetPartSetting(world, layerActor.Value(), ChangedSetting)) {
            return false;
        }
    }

    if (layerComponent && !world.AddComponent<SaveComponent>(layerActor.Value())) {
        return false;
    }

    if (edit != nullptr && !edit(world, layerActor.Value(), user)) {
        return false;
    }

    return side.Save().IsOk();
}

// 4096 노드를 넘는 배치 레벨을 저장한다: Holder 배치 하나에 BigLayerId 층을 추가 중첩
// 둘(NestedLayerNode·SecondLayerNode)로 더하고(펼침 1 + 2 × BigLayerNodes 노드), 둘째 층 첫
// SaveActor(layerFirst) 점수를 BigLayerScore로 바꾼다(값 항목).
inline bool SaveBigPlacementLevel(PlacementScene& scene, Guid layerFirst) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    PrefabPlacement placement(scene.env.allocator);
    if (!side.Placement(FirstInstance, HolderId, At(FirstX, 0.0, 0.0), placement)) {
        return false;
    }

    auto placed = SpawnPrefabPlacement(*side.placements, side.level, placement);
    if (!placed) {
        return false;
    }

    PrefabLevelInstanceEditInput input;
    input.sync = side.sync.Get();
    input.instance = placed.Value();
    auto added = AddLevelInstanceAddedNested(input, NestedLayerNode, FixedId(BigLayerId),
                                             At(0.0, NestedLayerY, 0.0));
    if (!added) {
        return false;
    }

    input.instance = added.Value();
    auto again = AddLevelInstanceAddedNested(input, SecondLayerNode, FixedId(BigLayerId),
                                             At(0.0, 2.0 * NestedLayerY, 0.0));
    if (!again) {
        return false;
    }

    const Guid layer[] = {SecondLayerNode};
    auto actor = FindPrefabNode(*side.prefabs, again.Value(), layer, layerFirst);
    if (!actor) {
        return false;
    }

    auto scored = side.world->With<SaveActor>(
        actor.Value(), [](SaveActor& value) noexcept { value.score = BigLayerScore; });
    return scored && side.Save().IsOk();
}

// 저장한 레벨의 첫 배치 기록 원소를 out에 복사한다(편집기 World — 배치 쿠커 직접 호출 입력).
// 원소의 이름 값(추가 노드 이름)이 쿠킹 문맥 Registry의 pool을 쓰도록 World를 패키지 집합과 같은
// 이름 pool로 연다.
inline bool SavedPlacement(PlacementScene& scene, InstancedStruct<>& out) noexcept {
    NamePool* previous = scene.worldNames;
    scene.worldNames = scene.set->Registry().Names();
    EditorSide side(scene);
    const bool started = side.Start(3) && side.Open();
    scene.worldNames = previous;
    if (!started) {
        return false;
    }

    auto copied = side.world->With<Level>(side.level, [&](Level& value) noexcept {
        if (value.Placements().IsEmpty()) {
            return false;
        }

        auto clone = value.Placements()[0].TryClone(scene.env.allocator);
        if (!clone) {
            return false;
        }

        out = Move(clone.Value());
        return true;
    });
    return copied && copied.Value();
}

} // namespace rocks::prefab_level_cook_test
