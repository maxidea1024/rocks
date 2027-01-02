#pragma once

#include <Object/TypeLease.h>

namespace rocks {

struct FieldEditorMeta;

} // namespace rocks

// 형·객체·에셋 고르기와 편집 명령이 함께 쓰는 필드 형 필터다(Docs/Design/RocksStrata 29장 ST6b3d
// 세부 3·4·5 — EditorMetadata 2.6절 AllowedTypes·ExcludedTypes·MustImplement).
namespace rocks::editor {

// candidate가 필드 메타 AllowedTypes(있으면 하나라도)·ExcludedTypes(하나도 아님)·MustImplement를
// 지키는지다. 필터 타입 하나를 만족한다는 것은 그 타입이나 파생, 클래스면 interface 구현도다.
// meta가 null이면 참이다.
ROCKS_EDITORBACKEND_API bool PassesTypeFilters(const FieldEditorMeta* meta,
                                               const TypeLease& candidate) noexcept;

// candidate가 필터 타입 filter를 만족하는지다(그 타입이나 파생, 클래스면 interface 구현도).
ROCKS_EDITORBACKEND_API bool MatchesTypeFilter(const TypeLease& candidate, TypeId filter) noexcept;

// 참조 행(객체·Soft 에셋)에 candidate 형을 둘 수 있는지다: 기대 형식 expected(빈 lease면 모두)를
// 만족하고(TypeLease::SatisfiesReference) 필드 필터를 지킨다.
ROCKS_EDITORBACKEND_API bool AcceptsReferenceType(const FieldEditorMeta* meta,
                                                  const TypeLease& expected,
                                                  const TypeLease& candidate) noexcept;

} // namespace rocks::editor
