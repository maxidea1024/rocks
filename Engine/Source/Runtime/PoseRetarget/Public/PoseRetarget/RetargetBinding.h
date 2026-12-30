#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkHierarchyInput.h>
#include <IkRig/IkRigBinding.h>
#include <PoseRetarget/RetargetBindInput.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetChainPair.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RetargetStepDrivers.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

// 리타깃을 두 메시의 뼈대에 연결한 것이다(Docs/Design/PoseRetarget 2.1절). 같은 메시 짝을 쓰는
// 캐릭터가 함께 쓴다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다. 여러 RetargetRunner가 동시에 써도 된다.
class ROCKS_POSERETARGET_API RetargetBinding {
public:
    // 돌 step이다. 쉬는 step은 목록에 없다.
    struct Step {
        // 에셋의 step 목록에서의 번호다.
        uint32 index = 0;
        int32 lodLimit = RetargetTemplate::Step::EveryLod;
        UniquePtr<const RetargetStep> step;
        // 실행 사본의 것이다.
        SharedPtr<const RetargetStepDrivers> drivers = {};
    };

    RetargetBinding(SharedPtr<const RetargetTemplate> retarget, Allocator& allocator) noexcept;
    RetargetBinding(const RetargetBinding&) = delete;
    RetargetBinding& operator=(const RetargetBinding&) = delete;

    const RetargetTemplate& Template() const noexcept {
        return *retarget_;
    }

    const RetargetSkeleton& Source() const noexcept {
        return source_;
    }

    const RetargetSkeleton& Target() const noexcept {
        return target_;
    }

    // 짝지은 사슬이다. 대상 사슬의 시작 본 차례이고, 같으면 본이 적은 것이 먼저다.
    Span<const RetargetChainPair> ChainPairs() const noexcept {
        return pairs_.View();
    }

    Span<const Step> Steps() const noexcept {
        return steps_.View();
    }

    // 원본의 자리를 대상의 크기로 바꾸는 비율이다. 골반 step이 정하고, 없으면 1이다.
    const Vec3d& PelvisScale() const noexcept {
        return pelvisScale_;
    }

    // 이 메시 짝에서 쓰지 못하는 것이다.
    Span<const RetargetBindIssue> Issues() const noexcept {
        return issues_.View();
    }

    // step이 대상 메시에 연결한 IK rig다. 같은 rig는 하나다.
    Span<const SharedPtr<const IkRigBinding>> IkRigs() const noexcept {
        return ikRigs_.View();
    }

private:
    friend ROCKS_POSERETARGET_API Result<SharedPtr<const RetargetBinding>>
    BindRetarget(SharedPtr<const RetargetTemplate> retarget, const RetargetBindInput& input,
                 Allocator& allocator) noexcept;

    Result<void> Build(const RetargetBindInput& input, Allocator& allocator) noexcept;
    Result<void> PairChains() noexcept;
    Result<void> CheckSharedBones(Allocator& allocator) noexcept;
    Result<void> BindSteps(const RetargetBindInput& input, Allocator& allocator) noexcept;

    SharedPtr<const RetargetTemplate> retarget_;
    // 연결한 step이 아래 둘을 가리킨다.
    RetargetSkeleton source_;
    RetargetSkeleton target_;
    Array<RetargetChainPair> pairs_;
    Array<Step> steps_;
    Array<RetargetBindIssue> issues_;
    Array<SharedPtr<const IkRigBinding>> ikRigs_;
    Vec3d pelvisScale_ = Vec3d::One();
};

// 리타깃을 메시 짝에 연결한다. 쓰지 못하는 사슬과 step은 Issues에 적고 나머지는 돈다. retarget은
// 비어 있지 않아야 한다. 오류: 뼈대가 잘못이면 InvalidArgument(IkHierarchy::Build). OutOfMemory.
//
//   auto binding = BindRetarget(retarget, {sourceHierarchy, targetHierarchy}, allocator);
//   if (!binding) { return binding.Error(); }
//   for (const RetargetBindIssue& issue : binding.Value()->Issues()) { ... } // 한 번 로그로 낸다
ROCKS_POSERETARGET_API Result<SharedPtr<const RetargetBinding>>
BindRetarget(SharedPtr<const RetargetTemplate> retarget, const RetargetBindInput& input,
             Allocator& allocator) noexcept;

} // namespace rocks
