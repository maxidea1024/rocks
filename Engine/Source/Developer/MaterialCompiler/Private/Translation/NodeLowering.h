#pragma once

#include <MaterialCompiler/MaterialLoweringEntry.h>

#include "LoweringTable.h"

namespace rocks::material::detail {

// 노드 종류 하나의 lowering 함수다. 둘 중 하나만 있다.
struct NodeLowering {
    // 엔진 노드다(비공개 문맥).
    LoweringFn builtin = nullptr;
    // 모듈이 등록한 노드다(공개 문맥 — 지형 14.6.1절).
    MaterialLoweringFn registered = nullptr;
};

} // namespace rocks::material::detail
