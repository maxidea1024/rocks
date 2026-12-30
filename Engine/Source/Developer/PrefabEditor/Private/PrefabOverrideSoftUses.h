#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabOverride.h>
#include <WorldBody/WorldBody.h>

// override 집합 payload 안 Soft 쓰임 모으기다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md
// 16.36.3절 N2a). 레벨 저장(배치 hook)과 prefab 저장이 같이 쓴다.
namespace rocks::prefab_editor_detail {

// set의 payload byte 안 Soft 값을 쓰임으로 uses에 합친다. EditorOnly 필드에만 있는 값은
// editorOnly, 한 곳이라도 다른 필드에 있으면 plain이다. 필드를 가진 타입은 set.typeVersions의
// 타입과 추가 노드 타입에서 찾고, 찾지 못한 자리의 값은 plain으로 둔다(쿠킹에서 빠지지 않게).
// 컨테이너 원소 struct의 EditorOnly 멤버도 plain이다(StripPrefabRecordEditorOnlyFields와 같은
// 한계). uses는 빈 배열이거나 WorldBodyEncodeResult::softUses처럼 정렬·같은 값 하나여야 하고 결과도
// 그렇다.
//
// 오류: payload 손상 CorruptData, 타입 lease 오류(NotFound 빼고), 할당 실패. 실패하면 uses는
// 그대로다.
Result<void> CollectPrefabOverrideSoftUses(Allocator& allocator, TypeRegistry& types,
                                           const PrefabOverrideSet& set,
                                           Array<WorldBodySoftUse>& uses) noexcept;

} // namespace rocks::prefab_editor_detail
