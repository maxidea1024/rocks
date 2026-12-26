#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

// 본문을 가진 에셋(레벨·prefab)이 실행 중에 만들 수 있는 클래스를 모으고 쿠킹 키에 쓴다
// (Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절). 레벨과 prefab의 저장·쿠킹이 함께 쓴다.
namespace rocks {

class TypeRegistry;

// values(본문 밖 값에서 모은 Guid — 배치·override payload는 Guid와 클래스 참조를 구별하지 않는다)
// 가운데 types에 등록한 클래스의 것만 out에 더하고, out을 TypeId 순·중복 없음으로 줄인다.
// values는 정렬되고 중복이 준다.
//
// 사용 예(prefab 저장):
//   Array<Guid> values(allocator);
//   (void)CollectPrefabOverrideGuids(allocator, overrides, values);
//   if (auto added = AddRegisteredClasses(types, values, classTypes); !added) { return added; }
//
// 오류: 할당 실패(out은 정렬되지 않은 채 일부가 더해졌을 수 있다).
ROCKS_WORLDBODYEDITOR_API Result<void>
AddRegisteredClasses(TypeRegistry& types, Array<Guid>& values, Array<TypeId>& out) noexcept;

} // namespace rocks
