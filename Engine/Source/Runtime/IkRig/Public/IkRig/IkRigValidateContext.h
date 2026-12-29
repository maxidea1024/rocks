#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkAxis.h>
#include <IkRig/IkRigFieldPath.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigIssue.h>

namespace rocks {

// 솔버가 자기 칸을 검사할 때 쓰는 것이다(IkSolverDefinition::Validate). 아래 함수는 칸이 잘못이면
// 그 자리를 적고 이어 간다.
//
//   context.NeedBone("settings.startBone", settings.startBone);
//   for (usize index = 0; index < settings.goals.Size(); ++index) {
//       context.NeedGoal({"settings.goals", index, "goal"}, settings.goals[index].goal);
//   }
class ROCKS_IKRIG_API IkRigValidateContext {
public:
    // solver는 rig의 목록에서 솔버의 번호다. usedGoals는 goals와 길이가 같고, 솔버가 쓰는 목표의
    // 칸이 참이 된다. out이 nullptr이면 잘못은 적지 않는다. 모두 이 객체보다 오래 살아야 한다.
    IkRigValidateContext(Span<const IkRigGoal> goals, uint32 solver, Span<bool> usedGoals,
                         Array<IkRigIssue>* out) noexcept;

    // 본 이름이 있어야 한다. 메시에 있는지는 연결할 때 본다.
    void NeedBone(const IkRigFieldPath& field, Name bone) noexcept;
    // rig의 목표 가운데 하나여야 한다. 솔버가 쓰는 목표는 모두 이 함수로 알려야 한다. 알리지 않은
    // 목표는 아무도 쓰지 않는 것으로 센다.
    void NeedGoal(const IkRigFieldPath& field, Name goal) noexcept;
    // 축을 정해야 한다.
    void NeedAxis(const IkRigFieldPath& field, IkAxis axis) noexcept;
    // 값이 유한해야 한다.
    void NeedFinite(const IkRigFieldPath& field, double value) noexcept;
    void NeedFinite(const IkRigFieldPath& field, const Vec3& value) noexcept;
    // 값이 아니라 IsFinite의 결과를 주는 실수를 막는다.
    void NeedFinite(const IkRigFieldPath& field, bool value) noexcept = delete;
    // 목록에 항목이 있어야 한다.
    void NeedItems(const IkRigFieldPath& field, usize count) noexcept;

    // 잘못을 모두 적었는지다. 오류: OutOfMemory.
    Result<void> Finish() const noexcept;

private:
    void Add(IkRigIssue::Kind kind, const IkRigFieldPath& field) noexcept;

    Span<const IkRigGoal> goals_;
    Span<bool> usedGoals_;
    Array<IkRigIssue>* out_;
    ErrorCode error_ = ErrorCode::None;
    uint32 solver_ = 0;
};

} // namespace rocks
