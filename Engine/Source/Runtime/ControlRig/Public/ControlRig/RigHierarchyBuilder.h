#pragma once

#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigParentChange.h>
#include <ControlRig/RigParentWeight.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// rig 계층의 구조를 바꾼다(UE URigHierarchyController). 에셋을 읽을 때와 만들기 이벤트에서만 쓴다.
// 성공할 때마다 hierarchy의 TopologyVersion이 오르고, 실패하면 바뀐 것이 없다.
//
// 오류: InvalidArgument(빈 이름, 유한하지 않은 값, 커브인 부모, 종류에 맞지 않는 일),
// AlreadyExists(종류와 이름이 같은 요소), CapacityExceeded(요소나 부모의 한도), CycleDetected,
// OutOfMemory. 번호가 범위 밖이면 debug에서 멈춘다.
class ROCKS_CONTROLRIG_API RigHierarchyBuilder {
public:
    explicit RigHierarchyBuilder(RigHierarchy& hierarchy) noexcept : hierarchy_(hierarchy) {
    }

    // 더한 요소의 번호를 준다. parent가 RigHierarchy::NoElement면 rig의 원점을 따른다. local은
    // Initial과 Current에 함께 넣는다.
    Result<uint32> AddBone(Name name, uint32 parent, const Transform3d& local) noexcept;
    Result<uint32> AddPivot(Name name, uint32 parent, const Transform3d& local) noexcept;
    // 값은 0(크기는 1)을 제한으로 자른 것이다.
    Result<uint32> AddControl(Name name, uint32 parent, const RigControlSettings& settings,
                              const Transform3d& offset = Transform3d::Identity()) noexcept;
    Result<uint32> AddSocket(Name name, uint32 parent, const Transform3d& local) noexcept;
    // 값이 없는 커브를 더한다.
    Result<uint32> AddCurve(Name name) noexcept;

    // 조립 rig의 모듈을 더하고 번호를 준다(18.3절). 부모를 먼저 더한다. parent가
    // RigHierarchy::NoModule이면 뿌리다. 오류: AlreadyExists, CapacityExceeded(MaxModules).
    Result<uint32> AddModule(Name name, uint32 parent) noexcept;

    // 방금 더한 요소를 module의 것으로 한다. shortName은 모듈의 이름을 뗀 이름이다. 요소를 더한 뒤
    // 한 번만 부른다. 실패하면 요소를 뺀다. 오류: InvalidArgument(빈 이름, 이미 모듈의 것),
    // AlreadyExists(모듈에 종류와 짧은 이름이 같은 요소가 있음), OutOfMemory.
    //
    // 사용 예:
    //   auto hand = builder.AddBone(fullName, arm, local);      // arm_l/hand
    //   if (hand) { auto owned = builder.SetModule(hand.Value(), armModule, shortName); }
    Result<void> SetModule(uint32 element, uint32 module, Name shortName) noexcept;

    // 피벗이나 컨트롤에 부모를 더한다. 이미 부모면 AlreadyExists다. weight는 Initial과 Current에
    // 함께 넣는다.
    Result<void> AddParent(uint32 element, uint32 parent,
                           const RigParentWeight& weight = RigParentWeight(0.0),
                           RigParentChange change = RigParentChange::KeepGlobal) noexcept;

    // 부모를 parent 하나로 바꾼다. NoElement면 부모를 모두 뺀다.
    Result<void> SetParent(uint32 element, uint32 parent,
                           RigParentChange change = RigParentChange::KeepGlobal) noexcept;

    // 부모가 아니면 NotFound다.
    Result<void> RemoveParent(uint32 element, uint32 parent,
                              RigParentChange change = RigParentChange::KeepGlobal) noexcept;

    // 모듈의 요소는 바꾸지 못한다(InvalidArgument).
    Result<void> Rename(uint32 element, Name name) noexcept;

    // 요소를 뺀다. 자식은 제자리에 남고 이 부모만 잃는다. 뒤의 번호가 하나씩 당겨진다. O(요소 수).
    void Remove(uint32 element) noexcept;

    // 모듈까지 모두 비운다. 자리는 남긴다.
    void Clear() noexcept;

private:
    Result<uint32> Add(RigElementKind kind, Name name, uint32 parent,
                       const Transform3d& local) noexcept;
    Result<void> CheckParent(uint32 element, uint32 parent, bool isFollowed) const noexcept;
    // edit로 부모 목록을 바꾸는 동안 두 자세의 global이나 local을 지킨다.
    template <class Edit>
    void ChangeParents(uint32 element, RigParentChange change, Edit&& edit) noexcept;
    template <class Keep>
    void FilterLinks(Keep&& keep) noexcept;

    RigHierarchy& hierarchy_;
};

} // namespace rocks
