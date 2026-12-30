#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledScript.h>
#include <PlumeCompiler/PlumeScriptCompileRequest.h>

// 단계 스크립트 그래프 컴파일(그래프 앞단 → IR → VM 백엔드)이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.4절). 출력 노드에서 거꾸로 필요한 노드만 낮추고(반복 깊이
// 우선), 매개변수 맵 이력으로 속성·상수를 읽고 쓴 뒤 입자 데이터셋 출력을 커밋한다. 데이터셋
// layout은 스크립트가 쓰는 속성으로 정하므로 번역을 두 번 한다(처음은 쓰는 속성 모으기 — 메시지는
// 두 번째 것만 남는다).
//
// 사용 예:
//   PlumeScriptCompileRequest request{document, registry};
//   request.outputNode = outputNode;
//   request.role = PlumeScriptRole::ParticleSpawn;
//   auto compiled = CompilePlumeScript(request);
//   if (!compiled) { /* OutOfMemory */ }
//   for (const PlumeCompileMessage& message : compiled.Value().messages) { /* 보이기 */ }
//
// 반환: 그래프 결함은 succeeded = false와 Error 메시지이고 함수는 성공이다. 함수 실패는 할당 실패
// (OutOfMemory)뿐이다. IR 조립기·VM 백엔드가 거부하면 InternalError 메시지(한도 초과는
// ScriptTooLarge)와 그 Error 로그가 남는다. Warning 메시지만 있으면 succeeded는 true다. 스레드:
// 다른 요청과 동시에 불러도 된다. 요청이 가리키는 데이터는 읽기만 하고(NamePool 조회 포함), 쓰는
// 곳은 엔진 상수 표가 처음 쓸 때 전역 PlumeTypeRegistry에 두 타입을 등록하는 것뿐이다(등록표가
// 내부 mutex로 지킨다 — 같은 정의 재등록은 같은 id).
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<PlumeCompiledScript>
CompilePlumeScript(const PlumeScriptCompileRequest& request) noexcept;

} // namespace rocks
