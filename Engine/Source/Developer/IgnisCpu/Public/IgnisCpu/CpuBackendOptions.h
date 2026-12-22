#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {
class WorkerScheduler;
} // namespace rocks

namespace rocks::ignis {

class BakeMemoryBudget;

// CPU 백엔드를 만드는 값이다. 두 포인터는 꼭 있어야 하고 백엔드보다 오래 살아야 한다.
struct CpuBackendOptions {
    // 메시 BVH를 나눠 만드는 스레드다. Prepare가 부른 스레드도 함께 일한다.
    WorkerScheduler* scheduler = nullptr;
    // BVH 메모리를 세는 곳이다. 상한을 넘으면 Prepare가 OutOfMemory다.
    BakeMemoryBudget* budget = nullptr;
    // 부른 스레드를 돕는 worker의 최대 수다. 0이면 혼자 만든다. 결과는 이 값과 관계없이 같다.
    uint32 maxHelpers = NumericLimits<uint32>::Max();
};

} // namespace rocks::ignis
