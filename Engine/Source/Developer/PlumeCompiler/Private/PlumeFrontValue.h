#pragma once

#include "PlumeFrontNone.h"

#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 핀 값 하나다. type이 무효면 오류 값이다(이미 메시지를 남겼다).
struct FrontValue {
    PlumeTypeId type;
    // 성분 IR 값 [first, first + count) — components_ 자리.
    uint32 first = 0;
    uint32 count = 0;
    // 매개변수 맵이면 맵 사슬 머리(entries_ 자리, 빈 맵은 FrontNone).
    bool isMap = false;
    uint32 map = FrontNone;
    // static 값이면 컴파일 때 정해진 int32다(성분은 쓸 때 상수 하나로 만든다).
    bool isStatic = false;
    int32 staticValue = 0;

    bool IsError() const noexcept {
        return !type.IsValid();
    }
};

} // namespace rocks::plume_compiler_detail
