#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledVmScript.h>
#include <PlumeCompiler/PlumeIrScript.h>

// IR 스크립트를 PlumeVm 바이트코드로 옮긴다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.12.2절): 효과 명령에서 거꾸로 산 값을 표시해 죽은 값을 버리고, 상수·uniform을 피연산자 word로
// 바로 쓰고, 명령 순서대로 register를 배정한 뒤(마지막 사용이 끝난 register를 가장 작은 번호부터
// 다시 씀) 명령마다 VM 명령 하나를 낸다. 같은 IR은 같은 byte다.
//
// 사용 예:
//   auto compiled = CompilePlumeIrToVm(script);
//   if (compiled) {
//       PlumeVmProgram program;
//       PlumeVmLoadRejection rejection;
//       auto loaded = PlumeVmProgram::Load(compiled.Value().bytecode.View(), program, rejection);
//   }
//
// 오류(스크립트는 바꾸지 않는다):
// - CapacityExceeded(Error 로그에 어느 칸인지): 동시에 산 값이 PlumeVmMaxRegisters를 넘음,
//   서로 다른 상수 bit가 PlumeVmBuilderMaxLiterals를 넘음, code word(done 포함)가
//   PlumeVmMaxCodeWords를 넘음.
// - OutOfMemory: 할당 실패.
// 성공한 bytecode는 PlumeVmProgram::Load를 통과한다(IR 조립기가 이름·flags·개수를 검사했다).
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<PlumeCompiledVmScript>
CompilePlumeIrToVm(const PlumeIrScript& script) noexcept;

} // namespace rocks
