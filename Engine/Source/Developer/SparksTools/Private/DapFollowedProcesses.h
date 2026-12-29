#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <SparksTools/DebugAdapter.h>

// allProcesses로 붙은 동안 어느 process에 세션을 더할지 정하는 규칙이다(Docs/Design/
// SparksDebugger.ko.md 6.4절 DB-D17). 목록과 시각은 부르는 쪽이 준다.
namespace rocks::sparks::tools::detail {

// 정한 일 하나다.
struct DapFollowStep {
    explicit DapFollowStep(Allocator& allocator) noexcept : process(allocator) {
    }

    DebugProcess process;
    bool gaveUp = false; // 세션을 더하는 대신, 여러 번 부탁해도 붙지 않아 그만둔다
};

class ROCKS_SPARKSTOOLS_API DapFollowedProcesses final {
public:
    // 부탁한 세션이 붙지 않으면 이만큼 뒤에 다시 부탁한다(부탁할 때마다 두 배).
    static constexpr uint64 RetryNanoseconds = 10'000'000'000;
    static constexpr uint32 MaxTries = 3;
    // 목록에서 이만큼 잇달아 빠져야 끝난 것으로 친다. 붙거나 떨어지는 사이에 잠깐 안 보일 수 있다.
    static constexpr uint32 MaxMissed = 2;

    explicit DapFollowedProcesses(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 이 세션이 맡은 process를 넣는다. 부탁하지 않는다.
    Result<void> AddOwn(uint32 process) noexcept;

    // 목록 하나를 보고 할 일을 steps 뒤에 더한다. 할 일이 된 process는 list에서 옮겨 간다. now는
    // 단조 시계(ns)다. 실패: OutOfMemory.
    Result<void> Look(Array<DebugProcess>& list, uint64 now, Array<DapFollowStep>& steps) noexcept;

private:
    struct Entry {
        uint32 process = 0;
        uint32 missed = 0; // 잇달아 목록에 없던 횟수
        uint32 tries = 0;
        uint64 retryAt = 0;
        // 더 부탁하지 않는다: 디버거가 붙은 것을 보았거나(그 뒤에 비었으면 사람이 끝낸 것이다)
        // 그만두었다.
        bool settled = false;
    };

    Entry* Find(uint32 process) noexcept;
    void ForgetEnded(const Array<DebugProcess>& list) noexcept;

    Array<Entry> entries_;
};

} // namespace rocks::sparks::tools::detail
