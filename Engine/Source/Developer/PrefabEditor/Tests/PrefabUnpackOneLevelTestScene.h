#pragma once

#include <ContentHashing/DeriveGuid.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabUnpack.h>
#include <World/Level.h>
#include <World/WorldCreationPermit.h>
#include <math.h>
#include <stdio.h>
#include "PrefabLayeredTestScene.h"

// 한 층 풀기 시험의 공용 장면·도우미다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.9·16.33.10절
// — PrefabUnpackOneLevelTests.cpp·PrefabUnpackOneLevelRestoreTests.cpp가 함께 쓴다):
// Leaf·Outer·variant 저작, 층·노드 찾기, 행렬·출처 비교, 레벨 인스턴스 Level.
namespace rocks::prefab_placement_test::one_level_test {

using namespace layered_test;

// 이 파일의 인스턴스 Guid다.
inline constexpr Guid OneLevelFirst{0x4f4e454cull, 1};
inline constexpr Guid OneLevelSecond{0x4f4e454cull, 2};
inline constexpr Guid OneLevelNested{0x4f4e454cull, 3};
inline constexpr Guid OneLevelMiddle{0x4f4e454cull, 4};
// 중첩 층 prefab(Leaf — root 있는 SubobjectActor와 SaveActor 셋)과 중간 prefab(Mid — Leaf 중첩과
// SaveActor 하나)이다.
inline constexpr uint64 OneLevelLeafId = 5791;
inline constexpr const char* OneLevelLeafPath = "/Game/Prefabs/OneLevelLeaf";
inline constexpr uint64 OneLevelMidId = 5792;
inline constexpr const char* OneLevelMidPath = "/Game/Prefabs/OneLevelMid";
// 시험 score다(저작 O 값·인스턴스 I 값).
inline constexpr int32 OneLevelAuthoredScore = 61;
inline constexpr int32 OneLevelInstanceScore = 67;
// 다른 편집 World의 salt다.
inline constexpr uint64 OneLevelReopenSalt = 81;
inline constexpr uint64 OneLevelSecondReopenSalt = 82;
// 월드 행렬 비교 허용 오차다(J 앵커를 다시 열었을 때의 값으로 다시 걸어 반올림 차가 있다).
inline constexpr double OneLevelTolerance = 1.0e-6;
// shear를 만드는 인스턴스 비균일 scale이다.
inline constexpr double OneLevelShearScale = 3.0;
// variant V(Outer의 variant)가 중첩 leafB에 주는 score다.
inline constexpr int32 OneLevelVariantScore = 71;
// 사슬 고아로 바꾼 주소의 NodeGuid다(Leaf 원형에 없다).
inline constexpr Guid OneLevelMissingNode{0x4f4e454cull, 0x10};
// V가 중첩 leafRoot 아래 더한 SaveComponent의 NodeGuid다.
inline constexpr Guid OneLevelPartNode{0x4f4e454cull, 0x30};
// Outer 저작이 중첩 배치 leafRoot 아래 더한 SaveComponent(O 추가 노드)의 NodeGuid다.
inline constexpr Guid OneLevelOuterPartNode{0x4f4e454cull, 0x31};
// 둘째 직속 층 배치의 instanceGuid다.
inline constexpr Guid OneLevelSecondNested{0x4f4e454cull, 5};
// I를 놓을 레벨 인스턴스 Guid다.
inline constexpr Guid OneLevelHostInstance{0x4f4e454cull, 0x20};

// Outer(본문 SubobjectActor·SaveActor + 회전한 경로의 중첩 Leaf)의 NodeGuid다.
struct OneLevelOuter {
    Guid body;
    Guid bodySave;
    Guid leafRoot;
    Guid leafA;
    Guid leafB;
    Guid leafC;
};

inline PrefabUnpackOptions OneLevelOptions(SaveScene& save) noexcept {
    PrefabUnpackOptions options;
    options.set = save.scene.set.Get();
    return options;
}

// Leaf를 저작한다(본문 root SubobjectActor와 SaveActor 셋).
inline bool OneLevelAuthorLeaf(SaveScene& save, OneLevelOuter& out) noexcept {
    if (!save.NewPrefab(OneLevelLeafId, OneLevelLeafPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle leaf[] = {save.Spawn<SubobjectActor>(), save.Spawn<SaveActor>(),
                                 save.Spawn<SaveActor>(), save.Spawn<SaveActor>()};
    if (!save.Save(MakePrefabBodySaveInput(leaf), OneLevelLeafId)) {
        return false;
    }

    out.leafRoot = EntityOf(world, leaf[0]);
    out.leafA = EntityOf(world, leaf[1]);
    out.leafB = EntityOf(world, leaf[2]);
    out.leafC = EntityOf(world, leaf[3]);
    for (const ObjectHandle actor : leaf) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// save World 인스턴스 id의 Actor를 모두 지운다.
inline bool OneLevelDestroyInstance(SaveScene& save, PrefabInstanceId id) noexcept {
    World& world = *save.side.world;
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
    if (record == nullptr) {
        return false;
    }

    Array<ObjectHandle> doomed(save.scene.env.allocator);
    if (!doomed.TryAppend(record->actors.View())) {
        return false;
    }

    for (const ObjectHandle actor : doomed) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// Outer를 저작한다: 본문 SubobjectActor·SaveActor와 회전한 경로의 중첩 Leaf(leafA score =
// OneLevelAuthoredScore — 중첩 배치 집합 O의 값). withPart면 중첩 leafRoot 아래 SaveComponent
// (O 추가 노드 OneLevelOuterPartNode)도 더한다. secondBody면 본문에 SubobjectActor를 하나 더
// 둔다(본문 앵커 둘).
inline bool OneLevelAuthorOuter(SaveScene& save, OneLevelOuter& out, bool withPart = false,
                                bool secondBody = false) noexcept {
    if (!OneLevelAuthorLeaf(save, out)) {
        return false;
    }

    World& world = *save.side.world;
    auto nested =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    if (!nested) {
        return false;
    }

    auto leafA = FindPrefabNode(*save.side.prefabs, nested.Value(), out.leafA);
    if (!leafA || !SetScore(world, leafA.Value(), OneLevelAuthoredScore)) {
        return false;
    }

    GuidFill fill{nested.Value(), ObjectHandle{}, OneLevelOuterPartNode};
    if (withPart) {
        auto leafRoot = FindPrefabNode(*save.side.prefabs, nested.Value(), out.leafRoot);
        auto part = leafRoot ? world.AddComponent<SaveComponent>(leafRoot.Value())
                             : Result<ObjectHandle>::Failure(leafRoot.Error());
        if (!part) {
            return false;
        }

        fill.handle = part.Value();
    }

    const ObjectHandle body = save.Spawn<SubobjectActor>();
    const ObjectHandle bodySave = save.Spawn<SaveActor>();
    const ObjectHandle bodySecond = secondBody ? save.Spawn<SubobjectActor>() : ObjectHandle{};
    if (secondBody && bodySecond.IsNull()) {
        return false;
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle bodyRoots[] = {body, bodySave, bodySecond};
    PrefabSaveInput input =
        save.Input(ids, Span<const ObjectHandle>(bodyRoots, secondBody ? 3 : 2));
    input.inputs = fill.Inputs();
    if (!save.Save(input, OuterId)) {
        return false;
    }

    out.body = EntityOf(world, body);
    out.bodySave = EntityOf(world, bodySave);
    return OneLevelDestroyInstance(save, nested.Value()) && world.DestroyActor(body).IsOk() &&
           world.DestroyActor(bodySave).IsOk() &&
           (!secondBody || world.DestroyActor(bodySecond).IsOk()) && world.Settle().IsOk();
}

// archetype의 직속 중첩 층 NodeGuid다(길이 1 경로 행 — 첫 행).
inline Guid OneLevelLayerOf(const PrefabArchetype& archetype) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (row.path.Size() == 1) {
            return row.path[0];
        }
    }

    return Guid{};
}

inline const PrefabArchetypePath* OneLevelRowOf(const PrefabArchetype& archetype,
                                                const Guid& layer) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (row.path.Size() == 1 && row.path[0] == layer) {
            return &row;
        }
    }

    return nullptr;
}

inline ObjectHandle OneLevelNodeOf(PrefabWorld& prefabs, PrefabInstanceId id, const Guid& layer,
                                   const Guid& node) noexcept {
    const Guid path[] = {layer};
    auto found = FindPrefabNode(prefabs, id, Span<const Guid>(path, 1), node);
    return found ? found.Value() : ObjectHandle{};
}

inline ObjectHandle OneLevelBodyOf(PrefabWorld& prefabs, PrefabInstanceId id,
                                   const Guid& node) noexcept {
    auto found = FindPrefabNode(prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

inline ErrorCode OneLevelErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

inline Mat4d OneLevelMatrixOf(World& world, ObjectHandle scene) noexcept {
    auto matrix = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

inline bool OneLevelSameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    for (usize index = 0; index < 16; ++index) {
        if (fabs(left.m[index] - right.m[index]) > OneLevelTolerance) {
            printf("  matrix[%zu] %.12g, expected %.12g\n", index, left.m[index], right.m[index]);
            return false;
        }
    }

    return true;
}

inline bool OneLevelSameBits(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

inline ObjectOrigin OneLevelOriginOf(World& world, ObjectHandle object) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), object);
    CHECK(origin);
    return origin ? origin.Value() : ObjectOrigin::Runtime;
}

// level 배치 원소 가운데 instanceGuid가 instance인 것이 틀을 지니고 expected와 항목 수가 같은가.
inline bool OneLevelPlacementSizes(World& world, ObjectHandle level, const Guid& instance,
                                   const PrefabOverrideSet& expected) noexcept {
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement == nullptr || placement->instanceGuid != instance) {
                continue;
            }

            const PrefabOverrideSet& set = placement->overrides;
            const bool same = set.values.Size() == expected.values.Size() &&
                              set.keys.Size() == expected.keys.Size() &&
                              set.added.Size() == expected.added.Size() &&
                              set.removed.Size() == expected.removed.Size() &&
                              !placement->entityFrame.IsEmpty();
            if (!same) {
                printf("  saved set values %zu keys %zu added %zu removed %zu, expected %zu %zu "
                       "%zu %zu\n",
                       set.values.Size(), set.keys.Size(), set.added.Size(), set.removed.Size(),
                       expected.values.Size(), expected.keys.Size(), expected.added.Size(),
                       expected.removed.Size());
            }

            return same;
        }

        return false;
    });
    return found && found.Value();
}

// Outer를 저작해 인스턴스 I를 놓은 장면이다.
struct OneLevelScene {
    explicit OneLevelScene(const char* name) noexcept : save(name) {
    }

    bool Build(const Transform& at = Yawed(NestedYawRadians, At(0.0, SecondY, 0.0))) noexcept {
        if (!save.ready || !OneLevelAuthorOuter(save, nodes, false, secondBody)) {
            return false;
        }

        auto placed = save.Place(OneLevelFirst, OuterId, at);
        if (!placed) {
            return false;
        }

        id = placed.Value();
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
        if (record == nullptr) {
            return false;
        }

        layer = OneLevelLayerOf(*record->archetype);
        return layer != Guid{};
    }

    SaveScene save;
    OneLevelOuter nodes;
    PrefabInstanceId id;
    Guid layer;
    // Build 전에 켜면 본문에 SubobjectActor를 하나 더 둔다(OneLevelAuthorOuter secondBody).
    bool secondBody = false;
};

// actor의 첫 SaveComponent다(없으면 null).
inline ObjectHandle OneLevelSaveComponentOf(Allocator& allocator, World& world,
                                            ObjectHandle actor) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    if (!read || !read.Value()) {
        return ObjectHandle{};
    }

    for (const ObjectHandle component : all) {
        if (world.With<SaveComponent>(component, [](SaveComponent&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// actor의 SaveComponent 가운데 출처가 origin인 첫 것이다(없으면 null).
inline ObjectHandle OneLevelSaveComponentWith(Allocator& allocator, World& world,
                                              ObjectHandle actor, ObjectOrigin origin) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    if (!read || !read.Value()) {
        return ObjectHandle{};
    }

    for (const ObjectHandle component : all) {
        auto mine = world.Objects().GetOrigin(world.Access(), component);
        if (world.With<SaveComponent>(component, [](SaveComponent&) noexcept {}) && mine &&
            mine.Value() == origin) {
            return component;
        }
    }

    return ObjectHandle{};
}

inline ObjectHandle OneLevelSiblingOf(World& world, ObjectHandle component) noexcept {
    auto sibling = world.With<SaveComponent>(
        component, [](SaveComponent& value) noexcept { return value.sibling.Handle(); });
    CHECK(sibling);
    return sibling ? sibling.Value() : ObjectHandle{};
}

// level에 저장된 instance 배치의 override 집합을 out에 복사한다.
inline bool OneLevelSavedOverrides(World& world, ObjectHandle level, const Guid& instance,
                                   PrefabOverrideSet& out) noexcept {
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement != nullptr && placement->instanceGuid == instance) {
                return CopyPrefabOverrideSet(placement->overrides, out).IsOk();
            }
        }

        return false;
    });
    return found && found.Value();
}

inline usize OneLevelComponentCount(World& world, ObjectHandle actor) noexcept {
    auto count =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Components().Size(); });
    CHECK(count);
    return count ? count.Value() : 0;
}

// component의 sibling을 target으로 쓴다.
inline bool OneLevelLink(World& world, ObjectHandle component, ObjectHandle target) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, target);
                             })
        .IsOk();
}

// Outer의 variant V(VariantId)를 저작한다: 중첩 leafB score = OneLevelVariantScore, 중첩 leafRoot
// 아래 추가 SaveComponent(V 집합의 [L] 항목 — NodeGuid OneLevelPartNode).
inline bool OneLevelAuthorVariant(SaveScene& save, const OneLevelOuter& nodes) noexcept {
    if (!save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    auto edit = PlaceVariantEdit(save, OuterId, VariantId);
    if (!edit) {
        return false;
    }

    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const PrefabInstanceRecord* record = prefabs.FindInstance(edit.Value());
    if (record == nullptr) {
        return false;
    }

    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafB = OneLevelNodeOf(prefabs, edit.Value(), layer, nodes.leafB);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, edit.Value(), layer, nodes.leafRoot);
    if (leafB.IsNull() || leafRoot.IsNull() || !SetScore(world, leafB, OneLevelVariantScore)) {
        return false;
    }

    auto part = world.AddComponent<SaveComponent>(leafRoot);
    if (!part) {
        return false;
    }

    GuidFill fill{edit.Value(), part.Value(), OneLevelPartNode};
    return save.Save(VariantInput(save, edit.Value(), fill.Inputs()), VariantId).IsOk() &&
           OneLevelDestroyInstance(save, edit.Value());
}

// V 패키지 대표 객체(메모리)의 node 값 항목 주소를 원형에 없는 노드로 바꾼다(사슬 고아 — 아직
// 펼치지 않은 V에만 쓴다).
inline bool OneLevelOrphanVariant(SaveScene& save, const Guid& node) noexcept {
    PrefabAsset* asset = save.Asset(VariantId);
    if (asset == nullptr) {
        return false;
    }

    PrefabOverrideSet& set = asset->overrides;
    for (const PrefabValueOverride& value : set.values) {
        PrefabNodeAddress& address = set.addresses[value.address - 1];
        if (address.node == node) {
            address.node = OneLevelMissingNode;
            return true;
        }
    }

    return false;
}

// save World에 빈 Level을 만들어 저장한 뒤 OneLevelHostInstance 레벨 인스턴스로 다시 편입한 Level
// 이다(실패하면 null).
inline ObjectHandle OneLevelAdoptHost(SaveScene& save) noexcept {
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    auto source = world.CreateLevel("OneLevelHost");
    if (!source) {
        return ObjectHandle{};
    }

    auto bytes = SaveObjectGraph(allocator, world.Objects(), world.Access(), source.Value());
    if (!bytes) {
        return ObjectHandle{};
    }

    // World registry에 WorldOnly 객체를 다시 읽으려면 바깥 생성 허가가 있어야 한다.
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return ObjectHandle{};
    }

    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(allocator, world.Objects(), save.scene.env.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    if (!loaded) {
        permit.Value().Release();
        return ObjectHandle{};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelInstanceGuid = OneLevelHostInstance;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
    permit.Value().Release();
    return adopted ? level : ObjectHandle{};
}

} // namespace rocks::prefab_placement_test::one_level_test
