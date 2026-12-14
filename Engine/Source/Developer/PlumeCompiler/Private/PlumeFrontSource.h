#pragma once

#include <Core/Text/Name.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 입력 핀 근원이다.
struct FrontSource {
    enum class Kind : uint8 {
        // 노드 출력(node·pin).
        Node,
        // 연결 없는 입력 핀 값(node·pin은 그 입력 핀 — 비활성 노드 통과 입력 포함).
        Default,
        // 오류(메시지를 남겼다).
        Error
    };

    Kind kind = Kind::Error;
    uint32 node = 0;
    Name pin;
};

} // namespace rocks::plume_compiler_detail
