#pragma once

#include <Prefab/PrefabAlias.h>
#include "PrefabUnpackOneLevelTestScene.h"

// 세션 한 층 풀기 시험의 공용 장면·도우미다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md
// 16.33.15·16.33.16절 — PrefabSessionOneLevelTests.cpp·PrefabSessionOneLevelEdgeTests.cpp가 함께
// 쓴다): 편집 World, Mid·Holder 저작, 원형 주소 비교.
namespace rocks::prefab_placement_test::session_one_level_test {

using namespace layered_test;
using namespace one_level_test;

// Mid를 중첩으로 두는 Top prefab이다(두 층 아래 Leaf).
inline constexpr uint64 SessionLevelTopId = 5801;
inline constexpr const char* SessionLevelTopPath = "/Game/Prefabs/SessionLevelTop";
// Top 안 Mid 배치의 instanceGuid다.
inline constexpr Guid SessionLevelMidSlot{0x534c4d53ull, 1};
// 레벨 배치 I가 옛 주소 [N, L] leafB에 준 score다.
inline constexpr int32 SessionLevelPlacedScore = 83;
// 다른 편집 World의 salt다.
inline constexpr uint64 SessionLevelThirdSalt = 91;
inline constexpr uint64 SessionLevelFourthSalt = 92;

// 같은 패키지 집합의 편집 World 하나다(salt를 고른다 — OpenWorld와 같은 열기·다시 저장).
struct SessionLevelWorld {
    SessionLevelWorld(SaveScene& owner, uint64 salt) noexcept : save(owner), side(owner.scene) {
        ready = side.Start(salt) && side.Open().IsOk();
    }

    Result<void> Open(PrefabEditSession& session, uint64 asset = OuterId) noexcept {
        PrefabEditOpenInput input;
        input.set = save.scene.set.Get();
        input.placements = side.placements.Get();
        input.asset = FixedId(asset);
        input.level = side.level;
        return OpenPrefabAssetForEditing(input, session);
    }

    Result<PrefabSaveResult> Resave(PrefabEditSession& session, uint64 asset = OuterId) noexcept {
        if (auto settled = side.world->Settle(); !settled) {
            return Result<PrefabSaveResult>::Failure(settled.Error());
        }

        return SavePrefab(save.scene.env.allocator, *save.scene.set, save.scene.lock, *side.world,
                          session.SaveInput(*side.prefabs), FixedId(asset));
    }

    PrefabInstanceId NestedOf(const PrefabEditSession& session, const Guid& instance) noexcept {
        for (const PrefabInstanceId id : session.Nested()) {
            const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
            if (record != nullptr && record->instanceGuid == instance) {
                return id;
            }
        }

        return PrefabInstanceId{};
    }

    Guid GuidAt(const PrefabEditSession& session, usize index) noexcept {
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(session.Nested()[index]);
        return record != nullptr ? record->instanceGuid : Guid{};
    }

    SaveScene& save;
    EditorSide side;
    bool ready = false;
};

// prefab id에 inner를 slot으로, (second면) Leaf를 OneLevelSecondNested로 두고 본문 SaveActor
// 하나를 둔 prefab을 저장한다(body = 본문 Actor NodeGuid). inner 배치 leafA에는 score를 주지
// 않는다.
inline bool SessionLevelAuthorHolder(SaveScene& save, uint64 id, uint64 inner, const Guid& slot,
                                     bool second, Guid& body) noexcept {
    World& world = *save.side.world;
    auto placed = save.Place(slot, inner, At(0.0, FirstX, 0.0));
    if (!placed) {
        return false;
    }

    PrefabInstanceId ids[] = {placed.Value(), PrefabInstanceId{}};
    if (second) {
        auto leaf = save.Place(OneLevelSecondNested, OneLevelLeafId, At(0.0, 0.0, FirstX));
        if (!leaf) {
            return false;
        }

        ids[1] = leaf.Value();
    }

    const ObjectHandle actor = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    if (!save.Save(save.Input(Span<const PrefabInstanceId>(ids, second ? 2 : 1), roots), id)) {
        return false;
    }

    body = EntityOf(world, actor);
    for (usize index = 0; index < (second ? 2u : 1u); ++index) {
        if (!OneLevelDestroyInstance(save, ids[index])) {
            return false;
        }
    }

    return world.DestroyActor(actor).IsOk() && world.Settle().IsOk();
}

// Leaf와 Mid(⊃ Leaf OneLevelNested — leafA score OneLevelAuthoredScore, 본문 SaveActor)를
// 저작한다.
inline bool SessionLevelAuthorMid(SaveScene& save, OneLevelOuter& nodes, Guid& midBody) noexcept {
    if (!OneLevelAuthorLeaf(save, nodes) || !save.NewPrefab(OneLevelMidId, OneLevelMidPath)) {
        return false;
    }

    World& world = *save.side.world;
    auto leaf = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    if (!leaf) {
        return false;
    }

    auto leafA = FindPrefabNode(*save.side.prefabs, leaf.Value(), nodes.leafA);
    if (!leafA || !SetScore(world, leafA.Value(), OneLevelAuthoredScore)) {
        return false;
    }

    const PrefabInstanceId ids[] = {leaf.Value()};
    const ObjectHandle actor = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    if (!save.Save(save.Input(ids, roots), OneLevelMidId)) {
        return false;
    }

    midBody = EntityOf(world, actor);
    return OneLevelDestroyInstance(save, leaf.Value()) && world.DestroyActor(actor).IsOk() &&
           world.Settle().IsOk();
}

// Outer(⊃ Mid OneLevelMiddle, Leaf OneLevelSecondNested, 본문 SaveActor) 장면이다.
struct SessionLevelScene {
    explicit SessionLevelScene(const char* name) noexcept : save(name) {
        ready =
            save.ready && SessionLevelAuthorMid(save, nodes, midBody) &&
            SessionLevelAuthorHolder(save, OuterId, OneLevelMidId, OneLevelMiddle, true, outerBody);
    }

    SaveScene save;
    OneLevelOuter nodes;
    Guid midBody;
    Guid outerBody;
    bool ready = false;
};

inline bool SessionLevelResolvesToBody(const PrefabArchetype& archetype, Span<const Guid> path,
                                       const Guid& node) noexcept {
    auto found = archetype.FindNode(path, node);
    return found && archetype.NodePaths()[found.Value()] == 0;
}

// archetype이 두 주소를 같은 노드로 푸는가.
inline bool SessionLevelSameNode(const PrefabArchetype& archetype, Span<const Guid> left,
                                 Span<const Guid> right, const Guid& node) noexcept {
    auto first = archetype.FindNode(left, node);
    auto second = archetype.FindNode(right, node);
    return first && second && first.Value() == second.Value();
}

inline bool SessionLevelBodyHas(const PrefabAsset& asset, const Guid& node) noexcept {
    for (const PrefabNodeInfo& info : asset.nodeInfo) {
        if (info.node == node) {
            return true;
        }
    }

    return false;
}

inline const PrefabPlacement* SessionLevelPlacementOf(const PrefabAsset& asset,
                                                      const Guid& instance) noexcept {
    for (const PrefabPlacement& placement : asset.nested) {
        if (placement.instanceGuid == instance) {
            return &placement;
        }
    }

    return nullptr;
}

inline ObjectHandle SessionLevelNodeAt(PrefabWorld& prefabs, PrefabInstanceId id,
                                       Span<const Guid> path, const Guid& node) noexcept {
    auto found = FindPrefabNode(prefabs, id, path, node);
    return found ? found.Value() : ObjectHandle{};
}

} // namespace rocks::prefab_placement_test::session_one_level_test
