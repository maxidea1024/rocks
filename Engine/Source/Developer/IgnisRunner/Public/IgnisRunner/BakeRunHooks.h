#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks::ignis {

inline constexpr uint32 NoBakeRunHook = NumericLimits<uint32>::Max();

// 시험이 굽기를 정해진 자리에서 멈추게 하는 값이다. 수는 이번 실행이 쓴 단위 파일 수다. 묶음이
// 끝날 때 본다. 제품은 쓰지 않는다.
struct BakeRunHooks {
    // 이만큼 쓰면 취소된 것처럼 끝난다.
    uint32 cancelAfterUnits = NoBakeRunHook;
    // 할당 파일을 이만큼 쓰면 취소된 것처럼 끝난다. 할당 묶음이 끝날 때 본다.
    uint32 cancelAfterAllocations = NoBakeRunHook;
    // 이만큼 쓰면 취소 요청이 올 때까지 기다린다. 요청이 전달되는지를 시간에 기대지 않고 본다.
    uint32 waitForCancelAfterUnits = NoBakeRunHook;
    // 이만큼 쓰면 정리 없이 프로세스를 끝낸다.
    uint32 exitAfterUnits = NoBakeRunHook;
    // 이만큼 쓰면 더 일하지 않고 부모가 끝낼 때까지 기다린다.
    uint32 hangAfterUnits = NoBakeRunHook;
};

} // namespace rocks::ignis
