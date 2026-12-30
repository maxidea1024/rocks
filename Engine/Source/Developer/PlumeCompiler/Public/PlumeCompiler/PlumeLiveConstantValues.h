#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompileConstant.h>
#include <PlumeCompiler/PlumeCompileMessage.h>

// 결과 형식 byte의 즉시 상수 값을 제자리에서 바꾼다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4b — UE가 RapidIterationParameters를 컴파일 결과와 따로 입히는
// 것과 같다). 재컴파일 없이 값을 바꾸고, 캐시 적중 뒤 요청 값을 입힌다.
// LiveConstants 구역의 원소마다 값 byte를 values에서 이름·타입이 같은 첫 값으로, 없으면 원소
// 기본값으로 덮어쓴다(값 길이가 타입 크기로 고정이라 구역 배치가 그대로다). 값 찾기는 시스템
// 결합과 같다:
// - 같은 이름·타입 값의 길이가 타입 크기와 다르면 기본값과 InvalidPinValue(Error, subject 이름).
// - 같은 타입 값이 없고 이름만 같은 값이 있으면 기본값과 LiveConstantTypeMismatch(Warning).
// - values에서 형식에 없는 이름은 무시한다(최적화가 지운 매개변수).
//
// 사용 예:
//   Array<PlumeCompileMessage> messages(allocator);
//   if (auto applied = ApplyPlumeLiveConstantValues(bytes.ViewMut(), values, messages); !applied) {
//       return applied;  // CorruptData
//   }
//
// 인자: format은 WritePlumeCompiledSystemData가 쓴 byte다. 메시지는 messages 끝에 더한다(원소
// 할당자는 messages의 할당자다).
// 오류: 형식 틀 오류(ReadPlumeCompiledSystem과 같음), LiveConstants 구역의 길이·채움 byte·UTF-8·
// 모르는 타입 이름·값과 기본값 길이가 타입 크기와 다름·남는 byte는 원인을 담은 Error 로그와
// CorruptData, 할당 실패 OutOfMemory다. 실패하면 format과 messages는 그대로다(검사를 끝낸 뒤
// 쓴다). 구역이 없으면(굽기 컴파일·즉시 상수 없음) 할 일이 없다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void>
ApplyPlumeLiveConstantValues(Span<uint8> format, Span<const PlumeCompileConstant> values,
                             Array<PlumeCompileMessage>& messages) noexcept;

} // namespace rocks
