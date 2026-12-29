#pragma once

#include "StepChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/StretchChainStepSettings.h>

namespace rocks {

// 사슬의 뼈를 고르게 늘이거나 줄인다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetStretchChainOp).
class ROCKS_POSERETARGET_API StretchChainStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const StretchChainStepSettings& settings,
                                                Allocator& allocator) noexcept;

    explicit StretchChainStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 대상 사슬의 지금 길이다. 앞의 count개가 이번 pose에 있다.
    double TargetLength(const IkPose& pose, const RetargetChain& chain, usize count) const noexcept;

    StretchChainStepSettings settings_;
    Array<StepChainBinding<StretchChainSettings>> chains_;
    const RetargetSkeleton* target_ = nullptr;
};

} // namespace rocks
