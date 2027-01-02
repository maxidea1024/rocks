#pragma once

#include <Core/Result.h>
#include <Object/NativeClass.h>

namespace rocks {

class TypeLease;
class TypeRegistry;
struct FieldEditorMeta;

} // namespace rocks

// 안쪽 객체 필드(Instanced)가 받는 클래스의 조건이다(Docs/Design/RocksStrata/
// 64-InlineObjects.ko.md IO-D2). 편집 명령과 Inspector의 고르기 목록이 함께 쓴다.
namespace rocks::editor {

// candidate를 어느 안쪽 객체 필드에든 만들 수 있는지다. Abstract, Deprecated, Transient,
// HiddenInPicker, 에셋, Actor·Component·Level과 그 파생이면 거짓이다. 오류: World 타입의 조회 오류.
ROCKS_EDITORBACKEND_API Result<bool> IsInlineObjectClass(TypeRegistry& types,
                                                         const TypeLease& candidate) noexcept;

// outer 타입의 객체가 가진 필드에 candidate를 만들 수 있는지다. IsInlineObjectClass에 더해 기대
// 타입 expected(0이면 모두), 필드 메타의 AllowedTypes·ExcludedTypes·MustImplement, candidate의
// Within을 본다. meta가 null이면 필터가 없다. 오류: 타입 조회의 오류.
//
// 사용 예:
//   auto accepted = AcceptsInlineObject(types, outerLease, field.value.type, field.editor, lease);
//   if (accepted && accepted.Value()) { /* 목록에 보인다 */ }
ROCKS_EDITORBACKEND_API Result<bool> AcceptsInlineObject(TypeRegistry& types,
                                                         const TypeLease& outer, TypeId expected,
                                                         const FieldEditorMeta* meta,
                                                         const TypeLease& candidate) noexcept;

} // namespace rocks::editor
