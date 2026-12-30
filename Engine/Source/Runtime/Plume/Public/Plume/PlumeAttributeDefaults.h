#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeDefault.h>

// 입자 속성 기본값 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 5).
// UE FNiagaraConstants::Init의 AttrDefaultsValueMap 38개와 같은 이름·타입·값·순서다. 표에 없는
// 속성의 기본값은 0이다.
//
// 사용 예:
//   if (const PlumeAttributeDefault* found = FindPlumeAttributeDefault(name)) {
//       if (!found->source.IsEmpty()) { /* 엔진 상수 found->source를 읽는다 */ }
//   }
namespace rocks {

inline constexpr usize PlumeAttributeDefaultCount = 38;

// 표 전체다(UE 순서). 프로세스 끝까지 유효하다.
ROCKS_PLUME_API Span<const PlumeAttributeDefault> PlumeAttributeDefaults() noexcept;

// 이름으로 찾는다(byte 비교). 없으면 nullptr다.
ROCKS_PLUME_API const PlumeAttributeDefault* FindPlumeAttributeDefault(StringView name) noexcept;

} // namespace rocks
