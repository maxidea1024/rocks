#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Platform/Atomics.h>

namespace rocks {
class WorkerScheduler;
} // namespace rocks

namespace rocks::ignis {

class BakeMemoryBudget;

// CPU 백엔드를 만드는 값이다. budget은 꼭 있어야 한다. 포인터는 모두 백엔드보다 오래 살아야 한다.
struct CpuBackendOptions {
    // 메시 BVH를 나눠 만드는 스레드다. Prepare를 부른 스레드도 함께 일한다. nullptr이면 부른
    // 스레드가 혼자 만든다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
    // BVH 메모리를 세는 곳이다. 상한을 넘으면 Prepare가 OutOfMemory다.
    BakeMemoryBudget* budget = nullptr;
    // 부른 스레드를 돕는 worker의 최대 수다. 0이면 혼자 만든다. 결과는 이 값과 관계없이 같다.
    uint32 maxHelpers = NumericLimits<uint32>::Max();
    // 일이 나아갈 때마다 올리는 수다(Docs/Design/Ignis 14.10.12절): texel 하나, 표본
    // 1024개, Prepare의 단계 하나, 메시 BVH를 만드는 단계 하나마다 1이다. 부모가 멈춘 worker를
    // 가려내는 데 쓴다. nullptr이면 세지 않는다.
    platform::Atomic<uint64>* workCounter = nullptr;
};

} // namespace rocks::ignis
