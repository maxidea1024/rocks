#pragma once

#include "IkRigRecord.h"
#include "IkRigRequests.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>

namespace rocks {

class IkHierarchy;
struct IkRigGoal;
struct RigTemplateMatch;

} // namespace rocks

namespace rocks::editor {

// 자동 IK가 한 일이다(Docs/Design/IkRig 6.5절).
struct IkRigAutoIkResult {
    explicit IkRigAutoIkResult(Allocator& allocator) noexcept : looseChains(allocator) {
    }

    // 거짓이면 사용자가 시작 본을 골라야 한다.
    bool hasStartBone = false;
    // rig에 같은 이름의 사슬이 없어 목표를 적지 못한 템플릿의 사슬이다.
    Array<Name> looseChains;
};

// IK Rig 창의 편집이다(Docs/Design/IkRig 6.4·6.6절). 함수 하나가 실행 취소 한 단계이고, 목표와 본의
// 이름을 쓰는 사슬과 솔버도 함께 고친다. 바뀐 것이 없으면 단계가 남지 않는다. 실패하면 모두
// 되돌리고 onFailed로 알린다. 오류: 읽기 전용 PermissionDenied, 다른 편집이 열려 있음 Busy, 이름이
// 가리키는 것이 없음 NotFound, 할당 실패.
//
// 목표, 사슬, 본은 이름으로 가리킨다. 솔버는 객체로 가리킨다. 소유 스레드 전용이다.
//
// 사용 예:
//   IkRigEdits edits({.document = &document, .commands = &commands, .packages = &packages,
//                     .rig = rig});
//   Array<Name> made(allocator);
//   const IkRigGoalRequest goal{.name = "hand_l_Goal", .bone = handLeft};
//   (void)edits.AddGoals({&goal, 1}, {.solvers = solvers}, made);
class IkRigEdits final {
public:
    // 편집의 이름과 오류다.
    using FailedHandler = Delegate<void(StringView title, ErrorCode error)>;

    explicit IkRigEdits(const IkRigRecordArgs& args) noexcept : args_(args) {
    }

    void SetOnFailed(FailedHandler&& handler) noexcept {
        onFailed_ = Move(handler);
    }

    // --- 목표 ---

    // 목표를 더해 targets에 잇고, 지은 이름을 out에 더한다.
    Result<void> AddGoals(Span<const IkRigGoalRequest> goals, const IkRigGoalTargets& targets,
                          Array<Name>& out) noexcept;
    // 지은 이름을 준다. 이름이 겹치면 번호를 센다. 오류: 빈 글 InvalidArgument.
    Result<Name> RenameGoal(Name goal, StringView name) noexcept;
    Result<void> SetGoalBone(Name goal, Name bone) noexcept;
    Result<void> ConnectGoals(Span<const Name> goals, Span<const ObjectHandle> solvers) noexcept;
    Result<void> DisconnectGoals(Span<const Name> goals, Span<const ObjectHandle> solvers) noexcept;
    // goals의 줄마다 edit를 부른다. 이름과 본은 고치지 않는다. 없는 목표는 건너뛴다.
    template <class Edit>
    Result<void> EditGoals(Span<const Name> goals, StringView title, Edit&& edit) noexcept {
        return WriteGoals(goals, title, GoalWrite::CreateLambda([&edit](IkRigGoal& goal) noexcept {
                              return edit(goal);
                          }));
    }

    // 목표, 잇기, 본 설정을 함께 지운다.
    Result<void> Remove(const IkRigRemoval& removal) noexcept;

    // --- 본 ---

    Result<void> SetStartBone(Span<const ObjectHandle> solvers, Name bone) noexcept;
    Result<void> SetEndBone(Span<const ObjectHandle> solvers, Name bone) noexcept;
    Result<void> AddBoneSettings(Span<const Name> bones, Span<const ObjectHandle> solvers) noexcept;
    Result<void> RemoveBoneSettings(Span<const Name> bones,
                                    Span<const ObjectHandle> solvers) noexcept;
    Result<void> SetBonesExcluded(Span<const Name> bones, bool isExcluded) noexcept;
    Result<void> SetPelvisBone(Name bone) noexcept;
    Result<void> SetRootBone(Name bone) noexcept;

    // --- 사슬 ---

    // 사슬을 더한다. 새로 만드는 목표는 targets에 잇는다. 지은 이름을 out에 더한다.
    Result<void> AddChains(Span<const IkRigChainRequest> chains, const IkRigGoalTargets& targets,
                           Array<Name>& out, bool isMirror = false) noexcept;
    Result<Name> RenameChain(Name chain, StringView name) noexcept;
    Result<void> SetChainStartBone(Name chain, Name bone) noexcept;
    Result<void> SetChainEndBone(Name chain, Name bone) noexcept;
    Result<void> SetChainGoal(Name chain, Name goal) noexcept;
    Result<void> RemoveChains(Span<const Name> chains) noexcept;
    Result<void> SortChains(const IkHierarchy& hierarchy) noexcept;

    // --- 솔버 ---

    Result<ObjectHandle> AddSolver(TypeId type) noexcept;
    Result<void> RemoveSolvers(Span<const ObjectHandle> solvers) noexcept;
    // solver를 목록의 index 자리로 옮긴다. index는 옮긴 뒤의 번호다.
    Result<void> MoveSolver(ObjectHandle solver, uint32 index) noexcept;
    Result<void> SetSolverEnabled(ObjectHandle solver, bool isEnabled) noexcept;

    // --- 에셋 ---

    Result<void> SetPreviewMesh(AssetId mesh) noexcept;
    // 모든 목표의 차이를 0으로 한다.
    Result<void> ResetGoalOffsets() noexcept;
    Result<void> ApplyAutoChains(const RigTemplateMatch& match) noexcept;
    Result<void> ApplyAutoIk(const RigTemplateMatch& match, IkRigAutoIkResult& out) noexcept;

    // 솔버의 목록이다.
    Result<Array<ObjectHandle>> Solvers() const noexcept;

    const IkRigRecordArgs& Args() const noexcept {
        return args_;
    }

private:
    using GoalWrite = Delegate<Result<bool>(IkRigGoal&)>;
    using Body = Delegate<Result<void>(IkRigRecord&)>;

    template <class Edit>
    Result<void> Run(StringView title, Edit&& edit) noexcept {
        return RunBody(title, Body::CreateLambda(
                                  [&edit](IkRigRecord& record) noexcept { return edit(record); }));
    }

    Result<void> RunBody(StringView title, const Body& body) noexcept;
    Result<void> WriteGoals(Span<const Name> goals, StringView title,
                            const GoalWrite& write) noexcept;
    // 사슬 하나를 고친다. edit는 Result<bool>(IkRigChain&)이다.
    template <class Edit>
    Result<void> EditChain(Name chain, StringView title, Edit&& edit) noexcept;
    // targets의 솔버를 out에 모은다. 새 솔버는 record에서 먼저 더한다.
    Result<void> PrepareTargets(IkRigRecord& record, const IkRigGoalTargets& targets,
                                Array<ObjectHandle>& out) noexcept;
    // goal이 이어졌고 목표를 여럿 잇는 솔버를 out에 모은다.
    Result<void> FindSolversOf(IkRigRecord& record, Name goal,
                               Array<ObjectHandle>& out) const noexcept;
    Result<Name> BoneOfGoal(Name goal) const noexcept;
    // 목표를 더하고 solvers에 잇는다.
    Result<Name> AddGoal(IkRigRecord& record, StringView name, Name bone,
                         Span<const ObjectHandle> solvers) noexcept;
    // 본이 적힌 전신 솔버를 찾거나 하나 더한다.
    Result<ObjectHandle> FindOrAddFullBody(IkRigRecord& record, Name pelvis) noexcept;

    IkRigRecordArgs args_;
    FailedHandler onFailed_{};
};

} // namespace rocks::editor
