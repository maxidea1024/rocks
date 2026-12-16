#pragma once

#include <Core/Containers/Span.h>
#include <NodeGraph/GraphDocument.h>
#include <PlumeCompiler/PlumeCompileVariable.h>

// 스크립트 resolver가 찾아 준 스크립트 버전 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.12.7절, 변수는 06.12.16-AddVelocity.ko.md PU4f2c1).
// - document: 버전 그래프 문서다(정규 순서, 요청 등록표의 이름 pool).
// - variables: 그 그래프의 스크립트 변수 기본값 모드다(없으면 비움 — 모든 변수가 Value).
// 둘 다 CompilePlumeScript 호출 동안 살아 있고 바뀌지 않는다.
namespace rocks {

struct PlumeResolvedScript {
    const nodegraph::GraphDocument* document = nullptr;
    Span<const PlumeCompileVariable> variables;
};

} // namespace rocks
