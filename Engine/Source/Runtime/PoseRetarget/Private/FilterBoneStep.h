#pragma once

#include "OneEuroSettings.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/FilterBoneSettings.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 떨리는 본의 회전을 부드럽게 한다(Docs/Design/PoseRetarget 4.3절 — UE FIKRetargetFilterBoneOp).
class ROCKS_POSERETARGET_API FilterBoneStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const FilterBoneSettings& settings,
                                                Allocator& allocator) noexcept;

    explicit FilterBoneStep(Allocator& allocator) noexcept
        : settings_(allocator), bones_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;
    const void* MemoryKind() const noexcept override;
    void CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override;

private:
    FilterBoneSettings settings_;
    // 부모가 자식보다 앞이고, 같은 본은 하나다.
    Array<uint32> bones_;
};

} // namespace rocks
