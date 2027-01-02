#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class TypeRegistry;

} // namespace rocks

// 안쪽 객체 필드(Instanced)를 찾고 읽는 도우미다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// 64.3·64.4절). 모듈 내부 전용이다.
namespace rocks::editor::detail {

// field가 안쪽 객체를 담는 필드 자신인지다(객체 참조, 그 배열, 값이 그것인 Map).
bool IsInlineObjectField(const FieldSchema& field) noexcept;

// field나 그 struct 안에 안쪽 객체 필드가 있는지다. 오류: struct 타입의 조회 오류.
Result<bool> HoldsInlineObjects(TypeRegistry& types, const FieldSchema& field) noexcept;

// holder의 최상위 필드 field 안에서 안쪽 객체 필드가 가리키는 객체를 out 끝에 더한다. struct와
// 배열, Map 안도 보고, 안쪽 객체의 필드로는 내려가지 않는다. null은 뺀다. 오류: 경로 읽기의 오류,
// 할당 실패.
Result<void> AppendInlineObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle holder, const FieldSchema& field,
                                 Array<ObjectHandle>& out) noexcept;

// outer 안에 둘 type 객체의 이름을 out에 짓는다. 네임스페이스를 뺀 클래스 이름과 쓰지 않는 가장
// 작은 번호다("HealModifier_0"). 오류: 타입과 이름 조회의 오류, 할당 실패.
Result<void> MakeInlineObjectName(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle outer, TypeId type, String& out) noexcept;

} // namespace rocks::editor::detail
