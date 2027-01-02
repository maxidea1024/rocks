#pragma once

#include "IkRigGoalOffset.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigRunner.h>

namespace rocks {

class IkRigTemplate;
class NamePool;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

// 지금 메시에서 본을 찾은 목표 하나다.
struct IkRigPreviewGoal {
    Name name{};
    uint32 bone = 0;
    // 비율을 곱하기 전의 자리다. component 공간이고, 크기는 본의 것이다.
    Transform3d place = Transform3d::Identity();
};

// IK Rig 창의 캐릭터를 푼다(Docs/Design/IkRig 6.8절): 로드한 메시에 rig를 연결하고, 에셋에 적힌
// 미리 보기 값으로 목표를 놓고, 재생한 자세를 고친다. 에셋을 읽거나 쓰지 않는다. UI 스레드
// 전용이다.
//
// 사용 예(AnimationPreview의 PoseEdit):
//   if (auto followed = solver.Follow(state.Template(), *mesh.LoadedSkinnedMesh(), names);
//       !followed) { return followed; }
//   return solver.Solve(local);
class IkRigPreviewSolver final {
public:
    explicit IkRigPreviewSolver(Allocator& allocator) noexcept;

    IkRigPreviewSolver(const IkRigPreviewSolver&) = delete;
    IkRigPreviewSolver& operator=(const IkRigPreviewSolver&) = delete;

    // rig나 메시가 바뀌었으면 다시 연결한다. names는 rig의 이름이 있는 편집기의 pool이다. 메시에
    // 없는 본을 쓰는 목표와 솔버는 쉰다. 오류: 연결의 오류. 같은 rig와 메시로 다시 부르면 다시
    // 해 보지 않고 같은 오류를 준다.
    Result<void> Follow(const SharedPtr<const IkRigTemplate>& rig, const SkinnedMeshShared& mesh,
                        NamePool& names) noexcept;

    // local(메시의 모든 본의 부모 기준 자세)을 목표에 맞게 고친다. 오류: 연결하지 않음 NotReady,
    // 본의 수가 다름 InvalidArgument.
    Result<void> Solve(Span<Transform3f> local) noexcept;

    // 솔버가 앞 프레임에서 기억한 것을 지운다. 자세가 건너뛰었을 때 부른다.
    void Forget() noexcept {
        runner_.Forget();
    }

    // 연결을 버린다. Goals가 빈다.
    void Clear() noexcept;

    // --- 끄는 동안의 값 ---

    // 에셋에 적힌 차이 대신 쓸 것이다. 사본을 다시 만들지 않고 값만 준다. ReleaseGoals까지
    // 남는다. 오류: 할당 실패(앞의 것이 남는다).
    Result<void> HoldGoals(Span<const IkRigGoalOffset> offsets) noexcept;
    void ReleaseGoals() noexcept {
        held_.Clear();
    }

    Span<const IkRigGoalOffset> HeldGoals() const noexcept {
        return held_.View();
    }

    // --- 화면 ---

    // 마지막 Solve의 목표다. 본이 지금 메시에 있는 것만 있다.
    Span<const IkRigPreviewGoal> Goals() const noexcept {
        return goals_.View();
    }

    const IkRigPreviewGoal* FindGoal(Name name) const noexcept;

    // 연결한 메시의 본이다. 연결하지 않았으면 null이다.
    const IkHierarchy* Hierarchy() const noexcept {
        return runner_.Binding() != nullptr ? &runner_.Binding()->Hierarchy() : nullptr;
    }

    // 마지막 Solve가 받은, 풀기 전의 자세다. Hierarchy가 null이 아니고 Solve한 뒤에만 쓴다.
    const IkPose& InputPose() const noexcept {
        return input_;
    }

    // 도는 솔버가 있는지다.
    bool HasSolvers() const noexcept {
        return runner_.Binding() != nullptr && !runner_.Binding()->Solvers().IsEmpty();
    }

private:
    Result<void> Bind(const SharedPtr<const IkRigTemplate>& rig, const SkinnedMeshShared& mesh,
                      NamePool& names) noexcept;
    Result<void> PlaceGoals() noexcept;

    Allocator& allocator_;
    IkRigRunner runner_;
    IkPose input_;
    Array<IkRigPreviewGoal> goals_;
    Array<IkRigGoalOffset> held_;

    // 마지막으로 연결해 본 rig와 메시, 그 결과다.
    SharedPtr<const IkRigTemplate> rig_;
    uint64 mesh_ = 0;
    ErrorCode problem_ = ErrorCode::NotReady;
};

} // namespace rocks::editor
