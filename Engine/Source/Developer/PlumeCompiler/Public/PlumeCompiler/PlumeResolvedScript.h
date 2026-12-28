#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <NodeGraph/GraphDocument.h>
#include <PlumeCompiler/PlumeCompileVariable.h>

// 스크립트 resolver가 찾아 준 스크립트 버전 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.12.7절, 변수는 06.12.16-AddVelocity.ko.md PU4f2c1).
// - document: 버전 그래프 문서다(정규 순서, 요청 등록표의 이름 pool).
// - variables: 그 그래프의 스크립트 변수 기본값 모드다(없으면 비움 — 모든 변수가 Value).
// - version: 해석기가 푼 판이다(빈 판 요청이면 노출 판 id — Docs/Design/Plume/09-DataPorts/
//   09.8-Pu8bPortCompile.ko.md 9.8.6절). 빈 Guid면 번역기는 ScriptNotFound로 다룬다(판 없는
//   문서는 쿠킹이 다시 찾을 수 없다).
// document·variables는 CompilePlumeScript 호출 동안 살아 있고 바뀌지 않는다.
namespace rocks {

struct PlumeResolvedScript {
    const nodegraph::GraphDocument* document = nullptr;
    Span<const PlumeCompileVariable> variables;
    Guid version;
};

} // namespace rocks
