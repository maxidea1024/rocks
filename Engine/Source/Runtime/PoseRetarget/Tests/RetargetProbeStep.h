#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetPelvisMotion.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks::retarget_test {

// ProbeStep이 할 일과, 본 것이다. 한 스레드에서만 쓴다.
struct ProbeLog {
    // Bind가 줄 답이다. 거짓이면 까닭 NoChains를 적고 쉰다.
    bool binds = true;
    // Run이 줄 답이다.
    bool succeeds = true;

    uint32 runs = 0;
    uint32 forgets = 0;
    uint32 works = 0;
    RetargetPelvisMotion pelvis;
    double deltaSeconds = -1.0;
    // 있으면 대상의 component 변환을 담는다. 본 수만큼 길이가 있어야 한다. 계산하지 않는 본의 칸은
    // 그대로다.
    Array<Transform3d>* pose = nullptr;
};

// pose를 고치지 않고 본 것만 적는 step이다. log는 step보다 오래 살아야 한다.
class ProbeStep final : public RetargetStep {
public:
    explicit ProbeStep(ProbeLog& log) noexcept : log_(log) {
    }

    static UniquePtr<RetargetStep> Make(ProbeLog& log, Allocator& allocator) noexcept;

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    ProbeLog& log_;
};

} // namespace rocks::retarget_test
