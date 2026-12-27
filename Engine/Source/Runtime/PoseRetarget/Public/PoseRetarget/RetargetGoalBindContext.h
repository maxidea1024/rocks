#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <IkRig/IkGoalBone.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetGoalChain.h>
#include <PoseRetarget/RetargetSkeleton.h>

namespace rocks {

// 목표 step을 메시 짝에 연결할 때 보는 것이다(Docs/Design/PoseRetarget 4.2절). 두 뼈대와 Chains는
// 연결한 step보다 오래 살므로 step이 가리켜도 된다.
class ROCKS_POSERETARGET_API RetargetGoalBindContext {
public:
    // goalStep은 IK step의 목표 step 목록에서의 번호다. drivers는 이 목표 step에서 매 프레임 바뀌는
    // 칸이고, 없으면 nullptr이다.
    RetargetGoalBindContext(RetargetBindContext& context, Span<const RetargetGoalChain> chains,
                            Span<const IkGoalBone> goalBones, uint32 goalStep,
                            const RetargetStepDrivers* drivers = nullptr) noexcept
        : context_(context), chains_(chains), goalBones_(goalBones), goalStep_(goalStep),
          drivers_(drivers) {
    }

    const RetargetSkeleton& Source() const noexcept {
        return context_.Source();
    }

    const RetargetSkeleton& Target() const noexcept {
        return context_.Target();
    }

    // 목표를 만드는 사슬이다. 도는 차례다.
    Span<const RetargetGoalChain> Chains() const noexcept {
        return chains_;
    }

    // 목표와 그 본이다. RetargetGoalFrame::goals와 같은 차례다.
    Span<const IkGoalBone> GoalBones() const noexcept {
        return goalBones_;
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

    // 쓰지 못한 것을 적는다.
    void Report(RetargetBindIssue::Kind kind, Name name = {}) noexcept;

    // 대상의 본을 찾는다. 없거나 가상 본이면 −1이다. reports이면 그 까닭을 적는다.
    int32 FindBone(Name name, bool reports) noexcept;

private:
    RetargetBindContext& context_;
    Span<const RetargetGoalChain> chains_;
    Span<const IkGoalBone> goalBones_;
    uint32 goalStep_;
    const RetargetStepDrivers* drivers_;
};

} // namespace rocks
