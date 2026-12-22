#include <IgnisRunner/RunBake.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Thread.h>
#include <Platform/VirtualMemory.h>

#include "BakeRunner.h"

namespace rocks::ignis {

namespace RunBake_cpp {

// scheduler worker 상한(64)에 부른 스레드를 더한 수다.
constexpr uint32 MaxThreads = 65;
// 물리 메모리 크기를 알 수 없을 때의 상한이다.
constexpr uint64 FallbackBudgetBytes = uint64{8} << 30;

uint32 ThreadsOf(uint32 requested) noexcept {
    const uint32 threads = requested > 0 ? requested : platform::LogicalProcessorCount();
    return math::Min(math::Max(threads, 1u), MaxThreads);
}

uint64 BudgetOf(uint64 requested) noexcept {
    if (requested > 0) {
        return requested;
    }

    uint64 physical = 0;
    return platform::QueryPhysicalMemory(physical) && physical > 0 ? physical / 2
                                                                   : FallbackBudgetBytes;
}

} // namespace RunBake_cpp

BakeWorkerExit RunBake(const BakeRunDesc& desc, Allocator& allocator) noexcept {
    using namespace RunBake_cpp;
    // 큰 상태를 부른 쪽 스택에 두지 않는다.
    auto runner = UniquePtr<BakeRunner>::TryMake(allocator, desc, ThreadsOf(desc.threads),
                                                 BudgetOf(desc.memoryBudgetBytes), allocator);
    return runner ? runner.Value()->Run() : BakeWorkerExit::Failed;
}

} // namespace rocks::ignis
