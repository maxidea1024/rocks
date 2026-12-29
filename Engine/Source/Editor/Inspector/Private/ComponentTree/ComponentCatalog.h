#pragma once

#include "ComponentCatalogEntry.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Localization/TextContext.h>

namespace rocks {

class TypeLease;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// Inspector가 더할 수 있는 컴포넌트 목록이다(Docs/Design/RocksStrata 47.6.1절 6 — UE
// FComponentTypeRegistry). 차례는 Common, Basic Shapes, 타입 범주(이름순, 범주가 없으면 "Custom")
// 이고 묶음 안은 이름순이다(Common은 정한 순서). Common의 타입은 자기 범주에도 나온다. 이름
// 순서는 보이는 글자(기본 문맥의 화면 언어)로 정한다. 언어가 바뀌면 다시 모은다.
//
// 사용 예:
//   Array<ComponentCatalogEntry> entries(allocator);
//   if (ComponentCatalog::Collect(types, entries)) { ... }
//
// types를 만든 스레드 전용이다(편집기 UI 스레드).
class ComponentCatalog final {
public:
    // out을 덮어쓴다. 오류: 할당 실패, 등록부 오류(out은 비어 있다).
    static Result<void> Collect(TypeRegistry& types, Array<ComponentCatalogEntry>& out) noexcept;

    // entries에서 base와 그 파생 타입을 뺀다(순서는 그대로다). 오류: 할당 실패, 등록부
    // 오류(entries는 비어 있다).
    static Result<void> Exclude(TypeRegistry& types, TypeId base,
                                Array<ComponentCatalogEntry>& entries) noexcept;

    // 고를 수 있는 타입인지다(Component 파생이고 Abstract·Deprecated·NotPlaceable·HiddenInPicker가
    // 아님).
    static bool IsAddable(const TypeLease& lease) noexcept;

    // filter의 낱말마다 이름이나 묶음 이름에 들어 있는지다(ASCII 대소문자 무시, context 언어의 글과
    // 원문을 함께 본다). 빈 filter는 참이다. 오류: 글을 풀지 못함(ResolveText).
    static Result<bool> Matches(const ComponentCatalogEntry& entry, StringView filter,
                                const TextContextSnapshot& context) noexcept;
};

} // namespace rocks::editor
