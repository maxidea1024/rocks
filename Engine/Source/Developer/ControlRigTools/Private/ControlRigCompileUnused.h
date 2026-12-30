#pragma once

#include "ControlRigCompilation.h"
#include "ControlRigCompileLibrary.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>

namespace rocks {

// 컴파일하는 rig에서 어느 이벤트도 부르지 않는 함수를 하나씩 검사해 경고로
// 적는다(Docs/Design/ControlRig 16.7절). 함수만 있는 rig의 잘못을 부르는 rig보다 먼저 알 수 있다.
//
// library와 reported는 성공한 컴파일이 쓴 것이다. 오류: 할당처럼 문서와 상관없는 것.
Result<void> CheckUnusedControlRigFunctions(ControlRigCompileLibrary& library,
                                            ControlRigCompilation::Reported& reported,
                                            Allocator& allocator,
                                            nodegraph::GraphDiagnosticList& diagnostics) noexcept;

} // namespace rocks
