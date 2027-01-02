#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <World/EntityRemap.h>

// 레벨에 놓은 인스턴스의 사본을 뜨기와 놓기로 나눈 것이다(Docs/Design/Prefab/
// 41-Pf10dDuplicate.ko.md 16.45.20절). 여러 인스턴스와 보통 Actor를 함께 복제할 때, 뜬 기록 안의
// Entity 값을 서로의 사본으로 고친 뒤 놓을 수 있다. 하나만 복제하면 DuplicatePrefabPlacement를
// 쓴다. 편집기 게임 스레드 전용이다.
//
// 사용 예(인스턴스 둘을 1m 옮겨 복제):
//   for (...) { CapturePrefabPlacementCopy(sync, sources[i], guids[i], copies[i]); }
//   // 서로의 entities를 모아 만든 표로 RemapPrefabCopyEntities(allocator, copies[i], table)
//   for (...) {
//       Transform at = copies[i].transform;
//       at.translation.x += 100.0;
//       auto made = SpawnPrefabPlacementCopy(sync.Placements(), copies[i], at);
//       AppendPrefabCopyPairs(prefabs, made.Value(), copies[i], pairs);
//   }
namespace rocks {

class PrefabArchetype;
class PrefabLevelPlacements;
class PrefabPlacementSync;
class PrefabWorld;
struct AssetDiagnostic;

// 원본의 Actor 하나와 그 사본의 Level 안 Entity Guid다.
struct PrefabCopyEntity {
    ObjectHandle actor{};
    EntityRemap ids;
};

// 떠 놓은 사본 하나다.
struct PrefabPlacementCopy {
    explicit PrefabPlacementCopy(Allocator& allocator) noexcept
        : placement(allocator), numbers(allocator), entities(allocator) {
    }

    // 사본의 배치 기록이다. instanceGuid는 새 값이고 entityFrame은 비었다. transform은 원본의 레벨
    // 좌표이고 놓을 때 바뀐다.
    PrefabPlacement placement;
    // 원본이 쓰는 원형이다. null이면 놓을 때 공급에 묻는다(잃은 노드가 있는 인스턴스, 게임 형태).
    SharedPtr<const PrefabArchetype> archetype;
    // 원본이 든 Level이다. 사본도 여기에 든다.
    ObjectHandle level{};
    // 원본의 자리다(World 좌표, cm).
    Transform transform{};
    // 원본의 객체 → placement.overrides.addresses의 번호(1부터)다. 저장하지 않는 객체는 없다.
    HashMap<ObjectHandle, uint32> numbers;
    // 사본이 생길 Actor마다 하나다. 놓기 전에 이미 정해진 값이다. 인스턴스 안의 참조는 뜰 때 노드
    // 기준 값이 되므로, 이 표는 함께 복제하는 다른 것이 이 인스턴스를 가리킬 때 쓴다.
    Array<PrefabCopyEntity> entities;
};

// 추적 인스턴스 source의 지금 상태를 저장 길과 같은 입력으로 뜬다. World를 바꾸지 않는다. issues는
// 뜨면서 잃은 값을 끝에 받는다. 오류(out은 쓰지 않는다): 빈 instanceGuid InvalidArgument, fill의
// 오류, CapturePrefabPlacement의 오류.
ROCKS_PREFABEDITOR_API Result<void>
CapturePrefabPlacementCopy(PrefabPlacementSync& sync, PrefabInstanceId source,
                           const Guid& instanceGuid, PrefabPlacementCopy& out,
                           Array<PrefabOverrideIssue>* issues = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept;

// 뜬 기록의 override와 더한 노드 안 SoftEntityId 값을 table(from 오름차순 — GuidLess)로 고친다.
// table에 없는 값은 그대로다. 오류: 손상된 값 CorruptData, 할당 실패. 실패하면 일부가 고쳐졌을 수
// 있으므로 copy를 버린다.
ROCKS_PREFABEDITOR_API Result<void> RemapPrefabCopyEntities(Allocator& scratch,
                                                            PrefabPlacementCopy& copy,
                                                            Span<const EntityRemap> table) noexcept;

// RemapPrefabCopyEntities가 고치는 자리의 빈 아닌 Entity Guid를 out 끝에 더한다. 차례는 정해져
// 있지 않고 같은 값이 여럿일 수 있다. 오류: 손상된 값 CorruptData, 할당 실패.
ROCKS_PREFABEDITOR_API Result<void> CollectPrefabCopyEntities(Allocator& scratch,
                                                              const PrefabPlacementCopy& copy,
                                                              Array<Guid>& out) noexcept;

// 뜬 사본을 transform(World 좌표)에 놓는다. copy.placement.transform을 그 레벨 좌표로 바꾼다.
// 주소 목록(placement.overrides.addresses)은 뜬 뒤 바꾸지 않아야 짝을 찾을 수 있다. 오류:
// SpawnPrefabPlacementAs와 SpawnPrefabPlacement의 오류.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
SpawnPrefabPlacementCopy(PrefabLevelPlacements& placements, PrefabPlacementCopy& copy,
                         const Transform& transform, Array<PrefabOverrideIssue>* issues = nullptr,
                         AssetDiagnostic* failure = nullptr) noexcept;

// 원본의 객체와 놓은 사본의 같은 주소 객체를 짝지어 out 끝에 더한다. 차례는 정해져 있지 않다.
// 사본에 없는 객체는 더하지 않는다. 오류: 추적하지 않는 instance StaleHandle, 할당 실패(out은
// 그대로다).
ROCKS_PREFABEDITOR_API Result<void> AppendPrefabCopyPairs(const PrefabWorld& prefabs,
                                                          PrefabInstanceId instance,
                                                          const PrefabPlacementCopy& copy,
                                                          Array<ObjectReplacement>& out) noexcept;

} // namespace rocks
