#pragma once

#include <Abilities/AttributeSetEntry.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class ObjectRegistry;
class StringBuilderBase;

// 수치의 처음 값으로 등록할 수 있는 목록인지 본다(Docs/Design/Abilities 11.2.2절).
// AbilityWorldSubsystem::AddAttributeDefaults와 게임 기능의 데이터 검사가 부른다. 빈 클래스, 없는
// 클래스, AttributeSet이 아닌 클래스, 처음 값이 없는 항목, 없는 수치, 유한하지 않은 값, 두 번 적은
// 클래스가 문제다. 첫 문제를 problem에 영어로 쓰고 InvalidArgument를 돌려준다. registry에서
// 클래스와 이름을 찾는다. 그 밖의 오류: registry에 이름 pool이 없으면 NotReady, 할당 실패.
//
// 사용 예:
//   StringBuilder<> problem(allocator);
//   if (auto checked = CheckAttributeDefaults(registry, entries.View(), problem); !checked) { ... }
ROCKS_ABILITIES_API Result<void> CheckAttributeDefaults(ObjectRegistry& registry,
                                                        Span<const AttributeSetEntry> entries,
                                                        StringBuilderBase& problem) noexcept;

} // namespace rocks
