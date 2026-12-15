#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>

// 시스템 컴파일 결과를 PlumeCompiledFormat byte로 쓴다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3 — 런타임은 ReadPlumeCompiledSystemData로 읽는다). 구역은
// SystemScripts·EmitterScripts·ParticleLayouts·SystemLayout·ParameterLayouts·LiveConstants(비면
// 없음)·Stats다. 타입은 타입 등록표 이름 문자열이라 타입 등록 순서가 다른 프로세스에서도 같은
// byte다. 같은 결과는 같은 byte다(쿠킹 결정성).
//
// 사용 예:
//   auto compiled = CompilePlumeSystem(request);
//   Array<uint8> bytes(allocator);
//   if (compiled && compiled.Value().succeeded) {
//       auto written = WritePlumeCompiledSystemData(compiled.Value(), bytes);
//   }
//
// 인자: compiled는 성공한 결과(succeeded)다. out은 비우고 형식 byte 전체를 쓴다.
// 오류: 실패 결과·근원 번호가 결과 밖(엔진 표·즉시 상수·인스턴스 layout)·모르는 타입은 Error
// 로그와 InvalidArgument, 할당 실패는 OutOfMemory다. 실패하면 out 내용은 정하지 않는다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void>
WritePlumeCompiledSystemData(const PlumeCompiledSystem& compiled, Array<uint8>& out) noexcept;

} // namespace rocks
