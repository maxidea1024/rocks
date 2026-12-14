#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeIrScript.h>

// IR 스크립트의 정규 글이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 시험
// golden과 편집기 "생성 코드" 보기(PU19)가 쓴다. 같은 IR은 같은 글이다.
//
// 꼴(줄마다 끝에 '\n'). 선언 줄 다음 명령 줄이고 줄의 꼴 전체는 6.12.1절 표다:
//   dataset 0 in f3 i1 h0 out f3 i1 h0
//   uniform 0 float
//   external 0 slot 2 "Sample" (float) -> (float float) flags 0
//   scope 0 "Module"
//   %0 = float input 0 float 2
//   %1 = float const 1.5
//   %2 = float add %0 %1
//   %3 = bool const true
//   acquireindex 0 %3
//   output 0 float 2 %2
// 이름 안 '"'·'\\'는 앞에 '\\', 제어 byte는 \xHH다. float NaN 상수는 "nan 0x7FC00000"처럼 bit다.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   auto written = WritePlumeIrText(script, text);
//
// 오류: out의 할당 실패(OutOfMemory)·용량 초과(CapacityExceeded). 실패하면 out에 쓰다 만 내용이
// 남는다(호출자가 버린다).
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void> WritePlumeIrText(const PlumeIrScript& script,
                                                      StringBuilderBase& out) noexcept;

} // namespace rocks
