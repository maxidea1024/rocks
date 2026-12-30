#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2).
// 차례: 이미터 검사(이름·겹침·Gpu·보간 생성 — 오류면 컴파일하지 않음) → 이미터마다 입자 속성
// 모으기(입자 생성·갱신이 쓰는 속성의 합집합 + Particles.UniqueID, 영속 ID면 Particles.ID — 이름
// 순) → 인스턴스 속성 모으기(시스템 생성·갱신) → 시스템 생성 → 시스템 갱신 → slot 순서로 입자
// 생성 → 입자 갱신 컴파일.
//
// 사용 예:
//   PlumeSystemCompileRequest request{systemGraph, registry};
//   request.spawnOutput = spawnOut;
//   request.updateOutput = updateOut;
//   request.emitters = emitters;
//   auto compiled = CompilePlumeSystem(request);
//   if (!compiled) { /* OutOfMemory */ }
//   for (const PlumeCompileMessage& message : compiled.Value().messages) { /* 보이기 */ }
//
// 반환: 그래프 결함은 succeeded = false와 Error 메시지이고 함수는 성공이다. 함수 실패는 할당 실패
// (OutOfMemory)뿐이다. 스레드: CompilePlumeScript와 같다(다른 요청과 동시에 불러도 된다 —
// Particles.UniqueID·Particles.ID 이름을 등록표 pool에 넣는 것은 pool이 지킨다).
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<PlumeCompiledSystem>
CompilePlumeSystem(const PlumeSystemCompileRequest& request) noexcept;

} // namespace rocks
