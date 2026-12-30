#pragma once

#include "PlumeFrontNone.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Plume/PlumeScriptContext.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeCompiler/PlumeCompileVariable.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 번역 틀 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절). 단계 틀(요청 그래프)
// 하나에서 시작하고 Plume.Call 노드 하나가 호출 틀 하나를 연다. 틀의 노드는 번역기 노드 표
// [firstNode, firstNode + 그래프 노드 수) 자리다.
struct FrontFrame {
    const nodegraph::GraphDocument* document = nullptr;
    const nodegraph::Graph* graph = nullptr;
    // 문서 그래프의 스크립트 변수 기본값 모드다(06.12.16 PU4f2c1 — 단계 틀은 요청 variables, 호출
    // 틀은 resolver가 준 것, 이미터 틀은 비어 있다). 요청·resolver가 빌려준 표다.
    Span<const PlumeCompileVariable> variables;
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
    // 틀의 이미터 이름이다(`Emitter` 별칭 — 06.12.11 PU4e1). 이미터 틀은 그 이미터, 호출 틀은 부른
    // 틀 것, 단계 틀은 요청 emitterName(시스템 단계는 빈 값)이다. 요청이 빌려준 글이다.
    StringView emitter;
    // 틀의 이미터 slot 번호(요청 emitters 자리)다. 이미터 틀과 그 호출 틀만 0 이상이다.
    int32 emitterSlot = -1;
    // 틀 문맥이다(UE GetCurrentUsageContext — Script.Context·UsageSelect·쓰기 이름공간 규칙). 호출
    // 틀은 부른 틀 것이다.
    PlumeScriptContext context = PlumeScriptContext::Particle;
    // 틀 역할이다(메시지 위치 — 06.12.11 PU4e5). 단계 틀은 요청 role, 이미터 틀은 EmitterRef 역할
    // (EmitterSpawn·EmitterUpdate), 호출 틀은 부른 틀 것이다.
    PlumeScriptRole role = PlumeScriptRole::Function;
    // 이미터 틀을 연 Plume.EmitterRef 노드(전역 노드 번호)다. 이미터 틀이 아니면 FrontNone이다.
    // 이미터 틀은 호출 틀이 아니다(caller는 FrontNone — 맵 뿌리·출력만 EmitterRef로 잇는다).
    uint32 emitterRef = FrontNone;
    // 이미터 틀의 맵 뿌리 값(values_ 자리 — EmitterRef InputMap 값에서 모듈 매개변수를 가린
    // 맵)이다.
    uint32 mapRoot = FrontNone;
    // 이미터 틀을 열 때의 만난 모듈 이름 수다(닫을 때 그 뒤 이름이 이 틀 안에서 만난 모듈이다).
    uint32 calledStart = 0;
    // 호출 틀이 부른 스크립트와 해석기가 푼 판이다(빈 판 요청이면 노출 판 — 9.8.6절 해석기 판).
    // 포트 원소 owner Script의 근원이다. 단계·이미터 틀은 비어 있다.
    AssetId script;
    Guid scriptVersion;
};

} // namespace rocks::plume_compiler_detail
