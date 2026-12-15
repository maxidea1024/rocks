#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <World/EntityRemap.h>

// 배치 구성 걷기 공용 부품이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절 레벨 복제 배치
// hook, 26-Pf7fDuplicate.ko.md 16.34.2절 D3 prefab 복제, 31-GroupDuplicate.ko.md 16.39.2절 G7 묶음
// 복제 — 셋이 같이 쓴다).
namespace rocks {

class AssetDuplicateGroup;
struct PrefabOverrideSet;
struct PrefabPlacement;

namespace prefab_editor_detail {

// placement prefab의 구성을 걸어 펼친 노드 지역 Entity 쌍(옛 → 새)을 out 끝에 더한다(15.27절 —
// 원형을 해석하지 않고 assets의 열린 패키지 찾기만 쓴다). 배치 자기 overrides 주소·추가 노드·추가
// 중첩도 더한다. 값은 틀 밖 지역 값 v다 — 배치 안 Entity는 PrefabInstanceEntity(instanceGuid, 틀,
// v)다.
//
// group이 null이면 모든 쌍이 v → v다. group이 있으면(16.39.2절 G7 묶음 복제) 사본 안에서 가리키는
// 묶음 prefab X(variant 아님) 층은 기록 X의 entities로 Derive(접두, e) → Derive(접두, e')를 더하고
// 그 아래로 걷지 않는다. 사본 밖 층(원본 그대로 남는 층) 안의 참조는 v → v다(복사 표지).
//
// 같은 쌍이 여러 번 들어갈 수 있다(호출자가 MergePrefabEntityPairs로 합친다). 레벨 복제 hook과 달리
// 엄격하다: 못 읽은 prefab·한도를 넘는 가지·기록 실패는 Error 로그와 실패다(prefab 복제의 구성
// 대상은 모두 열린 Hard 의존이다 — 26-Pf7fDuplicate.ko.md 16.34.2절 D3).
//
// 사용 예:
//   Array<EntityRemap> pairs(allocator);
//   if (auto added = AddPrefabPlacementEntities(&assets, context.group, placement, pairs); !added)
//   {
//       return added;
//   }
//   if (auto merged = MergePrefabEntityPairs(pairs); !merged) { return merged; }
//
// 오류: 찾을 수 없는 prefab(찾기 없음·열리지 않음) NotFound, 찾기 오류·대표가 PrefabAsset 아님
// TypeMismatch·찾기가 null handle InvalidArgument, 중첩 깊이·기준 사슬·걷기 한도 초과(순환 포함)
// CapacityExceeded, 묶음 기록 오류(Error 로그), 할당 실패.
Result<void> AddPrefabPlacementEntities(const EntityRemapAssets* assets, AssetDuplicateGroup* group,
                                        const PrefabPlacement& placement,
                                        Array<EntityRemap>& out) noexcept;

// 걷기 쌍을 from 오름차순·from마다 하나로 합친다(16.39.2절 G7). 같은 from에 v → v(상위 집합 값)와
// v → v'(v' ≠ v)가 함께면 바뀐 쪽을 쓴다. 바뀐 값이 서로 다르면 Error 로그와 InvalidArgument다.
Result<void> MergePrefabEntityPairs(Array<EntityRemap>& pairs) noexcept;

// 주소가 속한 층이다(FindPrefabAddressLayer 결과). found가 거짓이면 원형에서 사라진 가지다.
struct PrefabAddressLayer {
    AssetId prefab{};
    // 그 층을 가리키는 참조가 사본 안에 있는지다(복사 표지 — 16.39.2절 G7).
    bool copied = false;
    bool found = false;
};

// 주소 (path, node)의 node가 속한 층 prefab(기준 사슬 끝의 본문 있는 prefab)을 찾는다(16.39.2절 G7
// 주소 층 찾기). start는 path가 시작하는 층 prefab, copied는 그 층 참조의 복사 표지, set은 그 층에
// 놓인 집합(추가 중첩 인스턴스가 path 첫 걸음일 수 있다 — null 가능)이다. path 한 걸음은 지금 층
// 기준 사슬 끝의 nested instanceGuid, 없으면 사슬 variant 집합·지금 층 집합의 추가 중첩 인스턴스,
// 그래도 없으면 사슬 끝 prefab의 접두 별칭(남은 경로 접두인 가장 긴 from → [to], 원형 찾기와 같은
// 규칙)으로 바꾼 걸음이다(path 자체는 바꾸지 않는다). 다음 층 표지는 걷기와 같다: 사슬 끝 nested는
// `지금 표지 && 사슬 끝 prefab이 묶음에 있음`, variant 기준은 `지금 표지 && 그 variant가 묶음에
// 있음`, 집합의 추가 중첩 후보는 그 집합의 표지다. 별칭으로도 못 찾은 걸음(원형에서 사라진 가지)은
// found 거짓이다.
//
// 오류: 찾기 없음·null 찾기 결과 InvalidArgument(Error 로그 — null handle은 Error 없음), 경로·기준
// 사슬 한도 초과 CapacityExceeded(Error 로그), 열리지 않은 prefab NotFound(Error 로그 — 구성 대상은
// 모두 열린 Hard 의존이다), 찾기·접근 오류, 대표가 PrefabAsset 아님 TypeMismatch, 할당 실패.
Result<PrefabAddressLayer> FindPrefabAddressLayer(const EntityRemapAssets& assets,
                                                  AssetDuplicateGroup* group, AssetId start,
                                                  bool copied, const PrefabOverrideSet* set,
                                                  Span<const Guid> path) noexcept;

// 묶음 prefab 층 노드 node의 사본 NodeGuid다(16.39.2절 G7 — 기록 nodes, 없으면 그대로). 오류: 기록
// 오류(Error 로그).
Result<Guid> MapGroupPrefabNode(AssetDuplicateGroup& group, AssetId prefab,
                                const Guid& node) noexcept;

// (path, node) 주소의 node를 그 층이 사본 안 묶음 prefab이면 사본 NodeGuid로 바꾼다(16.39.2절 G7
// 주소 node). start는 path가 시작하는 층, set은 그 층 집합(추가 중첩 걸음 — null 가능)이다.
// 바꿨으면 true다. 오류: 층 찾기·기록 오류.
Result<bool> RemapGroupAddressNode(const EntityRemapAssets& assets, AssetDuplicateGroup& group,
                                   AssetId start, const PrefabOverrideSet* set,
                                   Span<const Guid> path, Guid& node) noexcept;

// set(층 start에 놓인 사본 집합 — prefab 중첩 배치 집합·variant 자기 집합·레벨 배치 집합)의 원형
// 노드 주소 node를 묶음 층 대응으로 바꾼다(16.39.2절 G7 — 추가 노드 행은 추가 노드 Guid라 그대로).
// 바꾼 주소 수를 준다. 오류: 층 찾기·기록 오류.
Result<usize> RemapGroupSetAddresses(const EntityRemapAssets& assets, AssetDuplicateGroup& group,
                                     AssetId start, PrefabOverrideSet& set) noexcept;

// 원본 assetReferences에서 닿는 열린 PrefabAsset 표다(16.34.2절 D3 — 구성 걷기의 prefab 찾기).
struct PrefabCopyLookup {
    explicit PrefabCopyLookup(Allocator& allocator) noexcept : objects(allocator) {
    }

    HashMap<Guid, ObjectHandle> objects;
};

// lookup의 원본 대표 객체 찾기다(EntityRemapAssets::find 꼴 — user는 PrefabCopyLookup, 없으면
// NotFound).
Result<ObjectHandle> FindPrefabCopyAsset(void* user, AssetId asset) noexcept;

// start에서 PrefabAsset의 assetReferences를 따라 닿는 열린 PrefabAsset을 lookup에 모은다(구성
// 대상은 Hard 의존이라 assetReferences에 있다). 못 연 의존(null 칸)과 대표가 PrefabAsset이 아닌
// 것은 건너뛴다. 오류: 객체 접근 오류, 할당 실패.
Result<void> CollectPrefabCopyAssets(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access,
                                     Span<const ObjectHandle> start,
                                     PrefabCopyLookup& lookup) noexcept;

} // namespace prefab_editor_detail

} // namespace rocks
