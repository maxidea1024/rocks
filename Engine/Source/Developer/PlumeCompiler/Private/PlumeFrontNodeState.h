#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

enum class FrontNodeState : uint8 {
    Unvisited,
    Visiting,
    Done
};

} // namespace rocks::plume_compiler_detail
