#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <IkRig/IkRigTemplate.h>
#include <Object/Object.h>
#include <PoseRetarget/RetargetStepCreateContext.h>

namespace rocks::pose_bench {

// 에셋 없이 step을 만들 때 준다. 어느 rig를 물어도 처음에 받은 것을 답한다.
class BenchStepContext final : public RetargetStepCreateContext {
public:
    BenchStepContext(ObjectRegistry& registry, const ObjectAccessContext& access,
                     Allocator& allocator, SharedPtr<const IkRigTemplate> rig) noexcept
        : RetargetStepCreateContext(registry, access, allocator), rig_(Move(rig)) {
    }

    Result<SharedPtr<const IkRigTemplate>> Rig(ObjectHandle) noexcept override {
        return Result<SharedPtr<const IkRigTemplate>>::Success(rig_);
    }

    const RetargetPose* FindTargetPose(Name) const noexcept override {
        return nullptr;
    }

private:
    SharedPtr<const IkRigTemplate> rig_;
};

} // namespace rocks::pose_bench
