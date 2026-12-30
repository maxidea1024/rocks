#pragma once

#include <Core/Containers/Array.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRegistry.h>
#include <World/LevelSaveChecks.h>

namespace rocks {

// StripEditorOnlyLevelObjects의 결과다.
struct LevelStripResult {
    // Level actors에서 뺀 EditorOnly 클래스 Actor 수다.
    uint32 removedActors = 0;
    // 남은 Actor의 components에서 뺀 EditorOnly 클래스 Component 수다.
    uint32 removedComponents = 0;
    // Level expandedReferences에서 뺀 행 수다(editorOnly 행, referrer가 null·죽음이거나 EditorOnly
    // 클래스 객체 자신·그 아래인 행 — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절).
    uint32 removedReferences = 0;
};

// node 자신이나 그 Outer 사슬에 EditorOnly 클래스(ROCKS_CLASS(EditorOnly) — LP-W5) 객체가 있는지다
// — 쿠킹이 빼는 객체인지다(StripEditorOnlyLevelObjects와 같은 규칙, Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.2절 C5 3). Tryout 복제가 native 편집 데이터 노드를 고를 때도
// 쓴다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.8절 2). 오류: 객체 접근 오류(StaleHandle
// 등).
//
// 사용 예:
//   auto stripped = IsUnderEditorOnlyClass(registry, access, component);
//   if (stripped && !stripped.Value()) { ... }   // 쿠킹·Tryout에 남는다
ROCKS_WORLD_API Result<bool> IsUnderEditorOnlyClass(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle node) noexcept;

// 편입하지 않은 level에서 EditorOnly 클래스(ROCKS_CLASS(EditorOnly) — 클래스 플래그 하나, LP-W5)
// 객체를 뺀다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 LP-W6 — 쿠킹 전처리, UE
// AActor::IsEditorOnly로 쿠킹에서 빼는 것과 같은 몫). Level actors에서 EditorOnly Actor를, 남은
// Actor의 components에서 EditorOnly Component를 순서를 지키며 뺀다(뺀 자리에 null 원소를 남기지
// 않는다). 소유 배열 밖에서 강한 참조로 가리키지 않으면 뺀 객체는 Cooked 인코딩(Include 발견)이
// 찾지 않고, 그것을 가리키던 weak는 graph 규칙대로 null이 된다. 펼친 노드 참조 행(Level
// expandedReferences — Prefab 14.8절)도 순서를 지키며 고친다: editorOnly 행과 referrer가
// null·죽음이거나 EditorOnly 클래스 객체 자신·그 Outer 아래(뺀 Actor·Component 아래 포함)인 행을
// 뺀다. 배열을 고치기 전에 쿠킹 저장 검증 (ValidateLevelForSave(Cook) — World/LevelSaveChecks.h)을
// 돌려 소유 배열 밖 강한 참조·EditorOnly root·EditorOnly 부모·LD6 위반이 있으면 found에 담고
// 거부한다. 쿠커는 따로 검증하지 않고 이 결과를 진단으로 낸다(검증은 한 번 — 06장 6.2절). 버릴 임시
// Registry(쿠커·복제 hook·Tryout 복제 사본)에서만 부른다.
//
// 오류: level이 Level이 아니면 TypeMismatch, 편입한 Level(World 장부에 있음)이면 InvalidArgument,
// 쿠킹 검증 위반이면 InvalidArgument(found에 위반 — 비어 있지 않다), 검증·객체 접근 오류는 그 오류.
// 실패해도 그때까지 뺀 원소는 돌아오지 않는다(임시 Registry를 버린다).
//
// 사용 예(쿠커):
//   Array<LevelDiagnostic> found(allocator);
//   auto stripped = StripEditorOnlyLevelObjects(scratch, access, level, found);
//   if (!stripped && !found.IsEmpty()) { /* found를 에셋 진단으로 낸다 */ }
ROCKS_WORLD_API Result<LevelStripResult>
StripEditorOnlyLevelObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle level, Array<LevelDiagnostic>& found) noexcept;

// actor의 components에서 EditorOnly Component(자신이나 Outer 사슬에 EditorOnly 클래스 객체가
// 있는 것 — 쿠킹 검증의 EditorOnly 노드와 같다)를 순서를 지키며 빼고 뺀 수를 돌려준다
// (Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 — StripEditorOnlyLevelObjects가 Actor마다 하는
// 몫과 같다). 뺀 자리에 null 원소를 남기지 않는다. 검증(ValidateEditorOnlyObjects 또는
// ValidateLevelForSave(Cook))을 먼저 지나야 한다 — root Component가 EditorOnly면 고치기 전에
// InvalidArgument다. 버릴 임시 Registry(쿠커)의 편입하지 않은 Actor에서만 부른다.
//
// 사용 예(prefab 쿠킹 — 검증 뒤 남는 Actor마다):
//   auto removed = StripEditorOnlyComponents(scratch, access, actor);
//   if (!removed) { return removed.Error(); }
//
// 오류: actor가 Actor가 아니면 TypeMismatch, EditorOnly root InvalidArgument, 객체 접근 오류는 그
// 오류. 실패해도 그때까지 뺀 원소는 돌아오지 않는다(임시 Registry를 버린다).
ROCKS_WORLD_API Result<uint32> StripEditorOnlyComponents(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle actor) noexcept;

// 편입하지 않은 level의 배치 기록(Level::Placements)과 placements를 맞바꾼다(Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.3절 B2 — 레벨 쿠커가 Strip 뒤·인코딩 전에 배치 원소를 쿠킹 값으로
// 고친다). 이동으로 맞바꾸므로 할당하지 않는다. 원소 모양은 검사하지 않는다(인코딩이 본다). 버릴
// 임시 Registry(쿠커)에서만 부른다 — 편입한 Level은 World::SetLevelPlacements가 맡는다.
//
// 사용 예(쿠커):
//   Array<InstancedStruct<>> placements(allocator);
//   (void)ExchangeUnadoptedLevelPlacements(scratch, access, level, placements);  // 꺼내기
//   /* 원소 고치기 */
//   (void)ExchangeUnadoptedLevelPlacements(scratch, access, level, placements);  // 넣기
//
// 오류: level이 Level이 아니면 TypeMismatch, 편입한 Level InvalidArgument(그대로 둔다), 객체 접근
// 오류는 그 오류.
ROCKS_WORLD_API Result<void>
ExchangeUnadoptedLevelPlacements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle level, Array<InstancedStruct<>>& placements) noexcept;

} // namespace rocks
