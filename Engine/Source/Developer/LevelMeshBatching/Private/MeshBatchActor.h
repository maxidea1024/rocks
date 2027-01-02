#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <LevelMeshBatching/MeshBatchGroups.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>

// 저장된 묶음 prefab을 읽는 일과 새 묶음 Actor를 만드는 일이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.2절 MB2–MB2a·MB13·MB16).
namespace rocks::mesh_batch {

// 저장된 묶음에서 이어받는 값이다. prefab이 비었으면 exists가 거짓이고 나머지도 빈다.
struct StoredBatch {
    explicit StoredBatch(Allocator& allocator) noexcept
        : actorRecord(allocator), rootRecord(allocator), uses(allocator) {
    }

    bool exists = false;
    // root Actor의 노드 번호다.
    Guid entity;
    // 묶은 원본 레벨과 그때의 내용이다. 둘 다 같아야 다시 쓰지 않는다.
    AssetId sourceLevel;
    Guid key;
    // Actor와 그 root 컴포넌트의 값이다(소유 목록, 참조, 도구가 쓰는 값은 뺀다).
    Array<uint8> actorRecord;
    Array<uint8> rootRecord;
    // 게임에서 쓰는 값이 가리키는 에셋이다(편집기 전용 값은 빼고, 중복이 있을 수 있다).
    Array<WorldBodySoftUse> uses;
};

// world에 만든 묶음 Actor다.
struct BuiltBatch {
    explicit BuiltBatch(Allocator& allocator) noexcept : components(allocator) {
    }

    ObjectHandle actor;
    // MeshBatchSet::batches의 순서다.
    Array<ObjectHandle> components;
};

// prefab을 world에 잠깐 열어 이어받을 값을 읽고 닫는다. 오류: 여는 오류, 이 도구가 만든 것이 아닌
// 내용(variant·중첩·별칭·다른 Actor나 컴포넌트·이벤트 바인딩) InvalidArgument(Error 로그).
Result<void> ReadStoredBatch(Allocator& allocator, EditorPackageSet& packages,
                             EditorLevelWorld& world, AssetId prefab, StoredBatch& out,
                             AssetDiagnostic* failure) noexcept;

// 묶음 Actor를 만들어 영속 Level에 넣는다. stored의 값을 이어받고 sourceLevel과 key를 쓴다.
// entity는 Actor의 노드 번호다. 실패하면 world에 아무것도 남지 않거나 파괴를 요청한 Actor만 남는다.
//
// 사용 예:
//   BuiltBatch built(allocator);
//   if (auto made = BuildBatchActor(allocator, world.Get(), set, stored, entity, level, built);
//       !made) { ... }
Result<void> BuildBatchActor(Allocator& allocator, World& world, const MeshBatchSet& batches,
                             const StoredBatch& stored, const Guid& entity, AssetId sourceLevel,
                             BuiltBatch& out) noexcept;

// 공개 전 InstancedStaticMeshComponent에 묶음의 값을 쓴다(인스턴스와 자리는 빼고).
Result<void> ApplyBatchRecord(Allocator& allocator, ConstructionContext& context,
                              ObjectHandle staged, const MeshBatch& batch) noexcept;

// World에 들어간 빈 컴포넌트에 인스턴스를 넣는다.
Result<void> FillBatchInstances(World& world, ObjectHandle component,
                                const MeshBatch& batch) noexcept;

} // namespace rocks::mesh_batch
