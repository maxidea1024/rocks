#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

// 연산 표 핀 기본값 문자열을 값 byte로 읽는다(PUD54 — Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.4절). 형식은 UE FNiagaraOpInOutInfo DefaultValue 그대로다:
// 성분을 쉼표로 나눈 10진 수(실수 "1.0", 벡터 "1.0,0.0,0.0", 정수 "0"), bool은 "true"·"false".
// 성분 순서는 타입 layout 순서(float → int32 → half)다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto parsed = ParsePlumeOpDefault(PlumeTypes::Vec3, "1.0,0.0,0.0", bytes); !parsed) {
//       /* InvalidArgument: 타입·성분 수·숫자 형식 */
//   }
//   // bytes.Size() == 12
//
// 인자: type은 핀 타입(Numeric·Enum·Struct), text가 비면 모든 성분이 0이다. out은 비우고 타입
// valueBytes 크기로 채운다(매개변수 저장소 값 형식 — 5.8.1절). bool 참은 −1이다.
// 오류: 값 layout이 없는 타입(genericNumeric·객체 등)·성분 수가 다름·숫자가 아님은 InvalidArgument,
// 범위를 넘는 수는 Overflow, 할당 실패. 실패하면 out 내용은 정해지지 않는다.
namespace rocks {

ROCKS_PLUMESCHEMA_API Result<void> ParsePlumeOpDefault(PlumeTypeId type, StringView text,
                                                       Array<uint8>& out) noexcept;

} // namespace rocks
