#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkGoalBone.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkHierarchyInput.h>
#include <IkRig/IkRigBindIssue.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/IkSolver.h>

namespace rocks {

// rig를 메시 하나의 뼈대에 연결한 것이다(Docs/Design/IkRig 5.1절). 같은 메시를 쓰는 캐릭터가 함께
// 쓴다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다. 여러 IkRigRunner가 동시에 써도 된다.
class ROCKS_IKRIG_API IkRigBinding {
public:
    // 돌 솔버다. 쉬는 솔버는 목록에 없다.
    struct Solver {
        // 에셋의 솔버 목록에서의 번호다.
        uint32 index = 0;
        UniquePtr<const IkSolver> solver;
    };

    IkRigBinding(SharedPtr<const IkRigTemplate> rig, Allocator& allocator) noexcept;
    IkRigBinding(const IkRigBinding&) = delete;
    IkRigBinding& operator=(const IkRigBinding&) = delete;

    const IkRigTemplate& Template() const noexcept {
        return *rig_;
    }

    const IkHierarchy& Hierarchy() const noexcept {
        return hierarchy_;
    }

    // 본이 메시에 있는 목표다. 솔버가 보는 목표의 차례다.
    Span<const IkGoalBone> GoalBones() const noexcept {
        return goalBones_.View();
    }

    // GoalBones마다 Template().Goals()의 번호다.
    Span<const uint32> GoalIndices() const noexcept {
        return goalIndices_.View();
    }

    Span<const Solver> Solvers() const noexcept {
        return solvers_.View();
    }

    // 이 메시에서 쓰지 못하는 목표와 솔버다.
    Span<const IkRigBindIssue> Issues() const noexcept {
        return issues_.View();
    }

private:
    friend ROCKS_IKRIG_API Result<SharedPtr<const IkRigBinding>>
    BindIkRig(SharedPtr<const IkRigTemplate> rig, const IkHierarchyInput& hierarchy,
              Allocator& allocator) noexcept;

    Result<void> Build(const IkHierarchyInput& hierarchy, Allocator& allocator) noexcept;
    Result<void> BindGoals() noexcept;
    Result<void> BindSolvers(Allocator& allocator) noexcept;

    SharedPtr<const IkRigTemplate> rig_;
    IkHierarchy hierarchy_;
    Array<IkGoalBone> goalBones_;
    Array<uint32> goalIndices_;
    Array<Solver> solvers_;
    Array<IkRigBindIssue> issues_;
};

// rig를 뼈대에 연결한다. 메시에 없는 본의 목표와, 연결하지 못한 솔버는 Issues에 적고 나머지는
// 돈다. 메시에 없는 excludedBones는 까닭으로 적지 않는다. rig는 비어 있지 않아야 한다. 오류: 뼈대가
// 잘못이면 InvalidArgument(IkHierarchy::Build). OutOfMemory.
//
//   auto binding = BindIkRig(rig, hierarchy, allocator);
//   if (!binding) { return binding.Error(); }
//   for (const IkRigBindIssue& issue : binding.Value()->Issues()) { ... } // 한 번 로그로 낸다
ROCKS_IKRIG_API Result<SharedPtr<const IkRigBinding>> BindIkRig(SharedPtr<const IkRigTemplate> rig,
                                                                const IkHierarchyInput& hierarchy,
                                                                Allocator& allocator) noexcept;

} // namespace rocks
