#pragma once

#include "PrefabPlacementTestScene.h"

// SubobjectActor·SaveActor 두 root 원형의 배치 시험 도움이다(레벨 복제 시험과 entityLevels 행
// 시험이 같이 쓴다 — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절, 31-GroupDuplicate.ko.md
// 16.39절). SaveActor::target(SoftEntityId)이 override payload에 담기는 값이다.
namespace rocks::prefab_placement_test {

// 인스턴스 하나의 펼친 Actor 둘이다(SubobjectActor·SaveActor).
struct ExpandedPair {
    ObjectHandle subobject{};
    ObjectHandle save{};
};

inline ExpandedPair PairOf(EditorSide& side, PrefabInstanceId id) noexcept {
    ExpandedPair pair;
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
    if (record == nullptr) {
        return pair;
    }

    for (const ObjectHandle actor : record->actors) {
        if (side.world->With<SaveActor>(actor, [](SaveActor&) noexcept {})) {
            pair.save = actor;
        } else if (side.world->With<SubobjectActor>(actor, [](SubobjectActor&) noexcept {})) {
            pair.subobject = actor;
        }
    }

    return pair;
}

inline bool SetTarget(World& world, ObjectHandle actor, Guid entity) noexcept {
    return world
        .With<SaveActor>(actor,
                         [entity](SaveActor& value) noexcept { value.target.entity = entity; })
        .IsOk();
}

inline Guid TargetOf(World& world, ObjectHandle actor) noexcept {
    auto target =
        world.With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.target.entity; });
    return target ? target.Value() : Guid{};
}

// 원형을 SubobjectActor·SaveActor 두 root로 다시 저장한다.
inline bool SavePairPrefab(PlacementScene& scene) noexcept {
    auto level = scene.author->GetActorLevel(scene.authored);
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto save = scene.author->SpawnActor<SaveActor>(params);
    if (!save) {
        return false;
    }

    const ObjectHandle roots[] = {scene.authored, save.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                      MakePrefabBodySaveInput(roots), FixedId(PrefabId))
        .IsOk();
}

} // namespace rocks::prefab_placement_test
