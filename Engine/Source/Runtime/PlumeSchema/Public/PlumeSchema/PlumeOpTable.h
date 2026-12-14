#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <PlumeSchema/PlumeOp.h>

// 내장 연산 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.3·6.11.4절). UE
// FNiagaraOpInfo::Init의 100개를 같은 순서·이름·핀·기본값으로 둔다. 표는 정적 data라 어느
// 스레드에서든 읽는다.
//
// 사용 예:
//   const PlumeOp* add = FindPlumeOp("Numeric::Add");
//   if (add != nullptr && add->supportsAddedInputs) { ... }
namespace rocks {

// 연산 수다(UE와 같다).
inline constexpr usize PlumeOpCount = 100;

// 표 전체(UE 순서)다.
ROCKS_PLUMESCHEMA_API Span<const PlumeOp> PlumeOps() noexcept;

// 이름(대소문자 구분 — 저장 값이다)으로 찾는다. 없으면 nullptr다.
ROCKS_PLUMESCHEMA_API const PlumeOp* FindPlumeOp(StringView name) noexcept;

} // namespace rocks
