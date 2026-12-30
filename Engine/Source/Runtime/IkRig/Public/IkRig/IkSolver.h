#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkBindContext.h>
#include <IkRig/IkBindReport.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkSolveInput.h>
#include <IkRig/IkSolveOutcome.h>
#include <IkRig/IkSolverWork.h>

namespace rocks {

// pose를 목표에 맞게 고치는 것 하나다(Docs/Design/IkRig 2.7절 — UE FIKRigSolverBase). 메시마다
// 하나를 연결해 두고 캐릭터가 함께 쓴다. 캐릭터마다 다른 것은 work에 있다.
//
//   IkBindReport report;
//   auto bound = solver.Bind(context, report);     // 메시가 바뀔 때만
//   if (!bound) { ... }                            // 메모리가 모자란다
//   if (!bound.Value()) { ... }                    // report의 까닭으로 쉰다
//   auto work = solver.CreateWork(allocator);      // 캐릭터마다
//   solver.Solve(input, pose, *work.Value());      // 매 프레임
class IkSolver {
public:
    IkSolver() noexcept = default;
    IkSolver(const IkSolver&) = delete;
    IkSolver& operator=(const IkSolver&) = delete;
    virtual ~IkSolver() noexcept = default;

    // 본과 목표의 이름을 번호로 바꾼다. report는 지우고 새로 적는다. 까닭이 여럿이면 마지막 것이다.
    // 거짓이면 이 메시에서 쉰다(report에 까닭). 참인데 report에 까닭이 있으면 그 목표나 본 설정만
    // 빼고 돈다. 오류: OutOfMemory. 거짓이나 오류면 Solve를 부르지 않는다.
    virtual Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept = 0;

    // Bind가 참을 준 뒤에 부른다. 다시 연결하면 work도 다시 만든다. 오류: OutOfMemory.
    virtual Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept = 0;

    // 설정이 같고 아직 연결하지 않은 솔버를 만든다. 메시마다 하나씩 연결할 때 쓴다. 여러
    // 스레드에서 함께 불러도 된다. 성공하면 비어 있지 않은 것을 준다(어기면 단언). 오류:
    // OutOfMemory.
    virtual Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept = 0;

    // pose를 고친다. 솔버가 옮길 본을 이번 pose가 계산하지 않으면 아무것도 하지 않는다. 할당하지
    // 않는다. pose의 뼈대는 연결한 hierarchy와 본 수와 차례가 같아야 하고, work는 이 솔버의
    // CreateWork가 만든 것이어야 한다. work와 pose가 다르면 여러 스레드에서 함께 불러도 된다.
    virtual IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                                 IkSolverWork& work) const noexcept = 0;
};

} // namespace rocks
