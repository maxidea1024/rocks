#pragma once

#include "PlumeFrontNone.h"

#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 번역 틀 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절). 단계 틀(요청 그래프)
// 하나에서 시작하고 Plume.Call 노드 하나가 호출 틀 하나를 연다. 틀의 노드는 번역기 노드 표
// [firstNode, firstNode + 그래프 노드 수) 자리다.
struct FrontFrame {
    const nodegraph::GraphDocument* document = nullptr;
    const nodegraph::Graph* graph = nullptr;
    uint32 firstNode = 0;
    // 부모 틀과 이 틀을 연 호출 노드(전역 노드 번호)다. 단계 틀은 FrontNone이다.
    uint32 parent = FrontNone;
    uint32 caller = FrontNone;
    // 호출 깊이(단계 틀 0)다.
    uint32 depth = 0;
    // 모듈 별칭(UE FunctionNameContextStack을 점으로 이은 이름)이다. 단계 틀은 None이다.
    Name alias;
    // 피호출 출력 노드(전역 노드 번호)다. 단계 틀은 요청 출력 노드다.
    uint32 output = FrontNone;
    // 피호출 출력 노드 역할이 모듈이다(결과는 맵 하나). 아니면 함수·동적 입력이다(출력 핀들).
    bool module = false;
};

} // namespace rocks::plume_compiler_detail
