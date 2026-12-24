#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <SparksTools/DebugAdapter.h>

// 디버거를 받는 process의 목록이다(Docs/Design/SparksDebugger.ko.md 6.4절).
namespace rocks::sparks::tools::detail {

// 이 컴퓨터에서 도는 게임에 물어서 만든 목록이다.
class LocalDebugProcessList final : public DebugProcessList {
public:
    explicit LocalDebugProcessList(Allocator& allocator) noexcept : silent_(allocator) {
    }

    Result<void> List(Array<DebugProcess>& out) noexcept override;

private:
    // 답하지 않은 process다. 볼 때마다 기다리지 않게 얼마 동안은 다시 묻지 않는다.
    struct Silent {
        uint32 process = 0;
        uint64 until = 0; // 단조 시계(ns)
    };

    // 끝난 process와 때가 지난 것을 잊는다.
    void ForgetSilent(const Array<uint32>& processes) noexcept;
    bool IsSilent(uint32 process) const noexcept;

    Array<Silent> silent_;
};

// 사람이 읽는 이름을 쓴다(`Castle (Strata, process 12)`).
void DapAppendProcess(StringBuilderBase& text, const DebugProcess& process) noexcept;

// `dap --list`의 출력이다: [{"process","project","kind","problem"?}] 한 줄.
Result<void> DapWriteProcesses(StringBuilderBase& text, const Array<DebugProcess>& list) noexcept;

} // namespace rocks::sparks::tools::detail
