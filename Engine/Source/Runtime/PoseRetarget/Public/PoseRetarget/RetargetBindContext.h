#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkHierarchyInput.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigTemplate.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetChainPair.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetarget/RetargetStepDrivers.h>

namespace rocks {

class RetargetBinding;

// step을 메시 짝에 연결할 때 보는 것이다. 두 뼈대는 연결한 step보다 오래 살므로 step이 가리켜도
// 된다.
class ROCKS_POSERETARGET_API RetargetBindContext {
public:
    // 연결할 것이다. targetMesh와 pairs는 연결하는 동안만 있으면 된다.
    struct Input {
        const RetargetSkeleton& source;
        const RetargetSkeleton& target;
        const IkHierarchyInput& targetMesh;
        Span<const RetargetChainPair> pairs;
        // 에셋의 step 목록에서의 번호다.
        uint32 step = 0;
        // 앞의 step이 놓은 대상의 골반이다.
        Optional<uint32> placedPelvis = {};
        // 이미 만든 연결이다(RetargetBindInput).
        Span<const SharedPtr<const RetargetBinding>> siblings = {};
        // 이 step에서 매 프레임 바뀌는 칸이다. 없으면 nullptr이다.
        const RetargetStepDrivers* drivers = nullptr;
    };

    // issues와 ikRigs는 지금 만드는 연결의 것이다.
    RetargetBindContext(const Input& input, Array<RetargetBindIssue>& issues,
                        Array<SharedPtr<const IkRigBinding>>& ikRigs) noexcept
        : source_(input.source), target_(input.target), targetMesh_(input.targetMesh),
          pairs_(input.pairs), step_(input.step), issues_(issues), firstIssue_(issues.Size()),
          siblings_(input.siblings), ikRigs_(ikRigs), placedPelvis_(input.placedPelvis),
          drivers_(input.drivers) {
    }

    const RetargetSkeleton& Source() const noexcept {
        return source_;
    }

    const RetargetSkeleton& Target() const noexcept {
        return target_;
    }

    // 짝지은 사슬이다. 도는 차례다(2.3절).
    Span<const RetargetChainPair> ChainPairs() const noexcept {
        return pairs_;
    }

    // 이 step의 설정에 매 프레임 바뀌는 칸이 있는지다. 있으면 지금 값으로 할 일이 없어도 쉬지
    // 않는다. 할 일이 없는 프레임은 Run이 본다.
    bool IsDriven() const noexcept {
        return drivers_ != nullptr && !drivers_->fields.IsEmpty();
    }

    // settings.chains에서 chain의 줄에 있는지다. 있으면 그 줄을 빼지 않는다.
    bool IsRowDriven(Name chain) const noexcept {
        return drivers_ != nullptr && drivers_->HasRow(chain);
    }

    // 그 칸이 바뀌는지다. chain이 비었으면 field는 정의에서 시작한다. 예: settings.alpha. 벡터와
    // 회전은 성분이 하나라도 바뀌면 참이다.
    bool IsDriven(Name chain, StringView field) const noexcept {
        return drivers_ != nullptr && drivers_->HasField(chain, field);
    }

    // rig를 대상 메시에 연결한다. 같은 rig를 이미 연결했으면 그것이다. 이 연결에서 앞의 step이
    // 했거나, 같은 메시의 다른 연결이 했을 수 있다. rig는 비어 있지 않아야 한다. 오류:
    // BindIkRig의 것.
    Result<SharedPtr<const IkRigBinding>>
    ShareIkRig(const SharedPtr<const IkRigTemplate>& rig) noexcept;

    // 쓰지 못한 것을 적는다. 메모리가 모자라면 Finish가 알린다.
    void Report(RetargetBindIssue::Kind kind, Name name = {},
                RetargetSide side = RetargetSide::Target) noexcept;

    // step의 번호는 이 step의 것으로 바꿔 적는다.
    void Report(RetargetBindIssue issue) noexcept;

    // 지금까지 적은 까닭의 수다. MarkResting에 준다.
    usize IssueCount() const noexcept {
        return issues_.Size() - firstIssue_;
    }

    // first번째부터 적은 까닭을 쉬는 까닭으로 바꾼다. step 안의 것이 쉴 때 쓴다. step 자신이 쉬는
    // 것은 Bind의 답으로 알린다.
    void MarkResting(usize first) noexcept;

    // 본을 찾는다. 없으면 까닭을 적고 −1을 준다. 대상에서는 가상 본도 쓰지 못한다.
    int32 FindBone(Name name, RetargetSide side) noexcept;

    // 원본의 자리를 대상의 크기로 바꾸는 비율을 정한다(3.1절). 모든 step이 RetargetFrame에서 본다.
    // 여러 번 정하면 마지막 것이다. 쉬는 step이 정한 것은 쓰지 않는다.
    void SetPelvisScale(const Vec3d& scale) noexcept {
        pelvisScale_ = scale;
    }

    const Optional<Vec3d>& PelvisScale() const noexcept {
        return pelvisScale_;
    }

    // 이 step이 대상의 골반으로 놓는 본을 정한다. 뒤의 step은 그 조상을 옮겨도 이 본을 제자리에
    // 둔다(3.2절). 여러 번 정하면 마지막 것이고, 쉬는 step이 정한 것은 쓰지 않는다.
    void SetPlacedPelvis(uint32 bone) noexcept {
        placedPelvis_ = bone;
    }

    const Optional<uint32>& PlacedPelvis() const noexcept {
        return placedPelvis_;
    }

    // 오류: Report가 적지 못했으면 OutOfMemory.
    Result<void> Finish() const noexcept {
        return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                              : Result<void>::Success();
    }

private:
    const RetargetSkeleton& source_;
    const RetargetSkeleton& target_;
    // 대상 메시의 원래 뼈대다. 기준 pose가 리타깃 pose로 바뀌지 않은 것이다.
    const IkHierarchyInput& targetMesh_;
    Span<const RetargetChainPair> pairs_;
    uint32 step_;
    Array<RetargetBindIssue>& issues_;
    // issues_에서 이 step의 첫 까닭의 자리다.
    usize firstIssue_;
    Span<const SharedPtr<const RetargetBinding>> siblings_;
    Array<SharedPtr<const IkRigBinding>>& ikRigs_;
    Optional<Vec3d> pelvisScale_;
    Optional<uint32> placedPelvis_;
    const RetargetStepDrivers* drivers_;
    bool isOutOfMemory_ = false;
};

} // namespace rocks
