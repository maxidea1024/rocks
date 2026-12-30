#pragma once

#include "PlumeFrontNone.h"

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCodeTree.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 노드 하나를 낮추는 동안의 상태다(6.12.9절 PU4d4).
struct FrontCodeContext {
    const PlumeCodeTree* tree = nullptr;
    // 메시지를 붙일 그래프 노드 id다.
    Guid node;
    // 번역기 노드 번호다(별칭·호출 깊이 — 6.12.7절).
    uint32 graphNode = 0;
    // 맵 핀이 있다(점 이름이 맵 이름 후보다 — PU4d4c1).
    bool hasMap = false;
    // 맵 입력·출력 핀 이름이다(없으면 빈 값 — M.<이름> 꼴의 뿌리).
    StringView mapInputPin;
    StringView mapOutputPin;
    // 노드 안 맵 사슬 머리다(입력 맵의 사슬 + 코드 쓰기, 없으면 FrontNone).
    uint32 mapHead = FrontNone;
    // 맵 입력 값이 오류다(맵 읽기는 새 메시지 없이 오류 값).
    bool mapFailed = false;
    // 코드가 맵 이름을 썼다(맵 출력 핀 값은 mapHead — PU4d4c2).
    bool mapWritten = false;
    // 지금 블록 깊이다(몸 맨 바깥 0).
    uint32 scope = 0;
    // 이 노드에 Error 메시지를 남겼다(출력은 모두 오류 값이 된다).
    bool failed = false;
};

} // namespace rocks::plume_compiler_detail
