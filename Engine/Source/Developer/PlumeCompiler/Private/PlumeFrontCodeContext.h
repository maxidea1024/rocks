#pragma once

#include <Base/Guid.h>
#include <PlumeCompiler/PlumeCodeTree.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 노드 하나를 낮추는 동안의 상태다(6.12.9절 PU4d4).
struct FrontCodeContext {
    const PlumeCodeTree* tree = nullptr;
    // 메시지를 붙일 그래프 노드 id다.
    Guid node;
    // 지금 블록 깊이다(몸 맨 바깥 0).
    uint32 scope = 0;
    // 이 노드에 Error 메시지를 남겼다(출력은 모두 오류 값이 된다).
    bool failed = false;
};

} // namespace rocks::plume_compiler_detail
