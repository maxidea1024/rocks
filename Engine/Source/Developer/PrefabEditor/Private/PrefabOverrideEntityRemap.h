#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Prefab/PrefabOverride.h>
#include <World/EntityRemap.h>

// override 집합 안 SoftEntityId 값 다시 쓰기 공용 부품이다(Docs/Design/Prefab/11-Pf5Placement.ko.md
// 14.9절 레벨 복제 hook, 20-Pf7c3Inner.ko.md 16.29.13절 목표 기준 plan — 둘이 같이 쓴다). payload는
// wire byte라 리플렉션 훑기가 보지 못하므로 스키마 걷기로 고친다.
namespace rocks::prefab_editor_detail {

// SoftEntityId::entity 멤버 ID다(정적 스키마라 처음 한 번만 찾는다 — 없으면 빈 Guid).
Guid PrefabSoftEntityFieldId() noexcept;

// set의 값 항목(단위 끝 필드가 SoftEntityId::entity이고 wire Guid면 그 Guid, 아니면 payload 안
// SoftEntityId Record)·key 항목 값·추가 노드 record의 SoftEntityId entity를 table(from 오름차순 —
// GuidLess)로 고친다. table에 없는 값은 그대로 둔다. to가 빈 Guid인 대응은 clearEmpty가 거짓이면
// 그대로 두고(지우기 대응 표를 함께 쓰는 호출), 참이면 값을 빈 Guid로 지운다(spawn이 만들지 않은
// 노드 값을 지우는 것과 같게 — 한 층 풀기). scratch는 임시 메모리다.
//
// 사용 예:
//   table.Sort([](const EntityRemap& a, const EntityRemap& b) { return GuidLess(a.from, b.from);
//   }); if (auto ok = RemapPrefabOverrideSetEntities(allocator, set, table.View()); !ok) { return
//   ok; }
//
// 오류: SoftEntityId 스키마에 entity 멤버 없음 NotFound(Error 로그), payload 손상 CorruptData, 할당
// 실패. 실패하면 set 일부가 고쳐졌을 수 있다(호출자가 버린다).
Result<void> RemapPrefabOverrideSetEntities(Allocator& scratch, PrefabOverrideSet& set,
                                            Span<const EntityRemap> table,
                                            bool clearEmpty = false) noexcept;

} // namespace rocks::prefab_editor_detail
