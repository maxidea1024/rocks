#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigIssue.h>

namespace rocks {

// 솔버가 자기 칸을 검사할 때 쓰는 것이다(IkSolverDefinition::Validate). 아래 함수는 칸이 잘못이면
// 그 자리를 적고 이어 간다. field는 솔버 객체에서 그 칸까지의 이름이고 정적 문자열이어야 한다.
// 목록의 항목이면 field는 목록이고 item은 그 번호다.
//
//   context.NeedBone("settings.startBone", settings.startBone);
//   for (usize index = 0; index < settings.goals.Size(); ++index) {
//       context.NeedGoal("settings.goals", settings.goals[index].goal, static_cast<uint32>(index));
//   }
class ROCKS_IKRIG_API IkRigValidateContext {
public:
    // goals와 out은 이 객체보다 오래 살아야 한다. solver는 rig의 목록에서 솔버의 번호다.
    IkRigValidateContext(Span<const IkRigGoal> goals, uint32 solver,
                         Array<IkRigIssue>& out) noexcept
        : goals_(goals), out_(out), solver_(solver) {
    }

    // 본 이름이 있어야 한다. 메시에 있는지는 연결할 때 본다.
    void NeedBone(const char* field, Name bone, uint32 item = IkRigIssue::None) noexcept;
    // rig의 목표 가운데 하나여야 한다.
    void NeedGoal(const char* field, Name goal, uint32 item = IkRigIssue::None) noexcept;
    // 값이 유한해야 한다.
    void NeedFinite(const char* field, bool isFinite, uint32 item = IkRigIssue::None) noexcept;
    // 목록에 항목이 있어야 한다.
    void NeedItems(const char* field, usize count) noexcept;

    // 잘못을 모두 적었는지다. 오류: OutOfMemory.
    Result<void> Finish() const noexcept;

private:
    void Add(IkRigIssue::Kind kind, const char* field, uint32 item) noexcept;

    Span<const IkRigGoal> goals_;
    Array<IkRigIssue>& out_;
    ErrorCode error_ = ErrorCode::None;
    uint32 solver_ = 0;
};

} // namespace rocks
