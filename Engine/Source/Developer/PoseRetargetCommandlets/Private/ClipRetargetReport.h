#pragma once

#include "ClipRetargetSources.h"

#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>

namespace rocks {
class NamePool;
} // namespace rocks

namespace rocks::commandlet_host {

// clip-retarget의 표를 쓴다(Docs/Design/PoseRetarget 6.5절): 에셋마다 한 줄, 대상 뼈대에 더하는 것,
// 끝의 수.
class ROCKS_POSERETARGETCOMMANDLETS_API ClipRetargetReport {
public:
    // isCheck면 실행하지 않은 계획을 적는다. 모두 이 객체보다 오래 산다.
    ClipRetargetReport(CommandletOutput& output, Allocator& allocator, NamePool& names,
                       const ClipRetargetSources& sources, bool isCheck) noexcept;

    // plan의 줄을 모두 쓴다. 오류: 출력 실패, OutOfMemory.
    Result<void> WriteItems(const ClipRetargetPlan& plan) noexcept;

    // 대상 뼈대에 더한 pose와 슬롯을 쓴다. after는 실행한 뒤의 계획이다. before에 있고 after에 없는
    // 것이 더한 것이다. isCheck면 before의 것을 모두 적는다.
    Result<void> WriteSkeletonChanges(const ClipRetargetPlan& before,
                                      const ClipRetargetPlan& after) noexcept;

    // 센 것을 쓴다. 종료 코드를 준다.
    Result<int32> WriteTotals() noexcept;

private:
    enum class Outcome : uint8 {
        Made,
        Reused,
        Skipped,
        Failed
    };

    Outcome Judge(const ClipRetargetItem& item) const noexcept;
    Result<void> WriteItem(const ClipRetargetItem& item) noexcept;
    Result<void> AppendState(StringBuilderBase& line, const ClipRetargetItem& item,
                             Outcome outcome) const noexcept;
    Result<void> WriteSkeletonChange(StringView what, Name name) noexcept;
    Result<void> WriteLine(StringView line) noexcept;

    CommandletOutput* output_;
    Allocator* allocator_;
    NamePool* names_;
    const ClipRetargetSources* sources_;
    bool isCheck_;
    uint32 made_ = 0;
    uint32 reused_ = 0;
    uint32 skipped_ = 0;
    uint32 failed_ = 0;
    // 재생할 수 없거나 그런지 알 수 없는 컴포지션을 만들었다.
    bool hasBroken_ = false;
};

} // namespace rocks::commandlet_host
