#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigPoseTransferOptions.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

// 메시의 pose와 rig의 본을 이름으로 이어 주고받는다(Docs/Design/ControlRig 11.5절). 부모가 같은
// 본은 부모 기준의 자세를, 다른 본은 component 기준의 자리를 옮긴다.
//
// rig가 바꾸지 않은 본은 받은 값을 비트까지 그대로 둔다. 한 번에 한 스레드만 쓴다.
//
// 사용 예:
//   RigPoseTransfer transfer(allocator);
//   if (auto bound = transfer.Bind(rig.Hierarchy(), bones); !bound) { return bound; }
//   transfer.Read(pose, required, rig.Hierarchy());
//   (void)rig.Execute(RigEvent::Forward, input);
//   bool isRejected = false;
//   const Span<const uint16> changed = transfer.Write(rig.Hierarchy(), required, pose, isRejected);
class ROCKS_CONTROLRIG_API RigPoseTransfer {
public:
    explicit RigPoseTransfer(Allocator& allocator) noexcept;

    RigPoseTransfer(const RigPoseTransfer&) = delete;
    RigPoseTransfer& operator=(const RigPoseTransfer&) = delete;

    // 만들기를 마친 계층에 잇는다. 계층의 구조가 바뀌면(ControlRigInstance::ConstructionSerial)
    // 다시 잇는다. 그 뒤로는 할당하지 않는다. 오류: OutOfMemory. 그때는 다시 이을 때까지 쓰지
    // 못한다.
    Result<void> Bind(const RigHierarchy& hierarchy, const SharedPtr<const ControlRigBones>& bones,
                      const RigPoseTransferOptions& options = {}) noexcept;

    // pose를 rig에 넣는다. pose는 메시의 본마다 부모 기준의 자세다. bones는 pose에 값이 있는
    // 본이고 오름차순이며, 있는 본의 부모는 늘 함께 있다. 받을 본인데 bones에 없으면 Initial의
    // 자세다.
    void Read(Span<const Transform3f> pose, Span<const uint16> bones, RigHierarchy& rig) noexcept;

    // Read 뒤에 바뀐 본을 pose에 쓴다. bones는 Read에 준 것이고 pose에는 Read에 준 자세가 들어
    // 있어야 한다. 넣지 않은 본은 언제나 쓴다. 돌려준 것은 쓴 본이고 오름차순이다. 다음에 부를
    // 때까지 유효하다.
    //
    // 결과가 float의 범위를 넘거나 유한하지 않은 본은 받은 자세를 두고 isRejected를 참으로 한다.
    Span<const uint16> Write(const RigHierarchy& rig, Span<const uint16> bones,
                             Span<Transform3f> pose, bool& isRejected) noexcept;

private:
    // 이름이 같은 본 하나씩이다.
    struct Pair {
        uint32 element = RigHierarchy::NoElement;
        uint16 bone = 0;
        bool isInput = false;
        bool isOutput = false;
        // 거짓이면 component 기준의 자리를 옮긴다.
        bool readsLocal = false;
        bool writesLocal = false;
        // Read가 넣은 뒤의 값이 kept에 있다.
        bool isKept = false;
        Transform3f kept;
    };

    Result<void> AddPairs(const RigHierarchy& hierarchy,
                          const RigPoseTransferOptions& options) noexcept;
    void ChooseSpaces(const RigHierarchy& hierarchy) noexcept;
    // 부모를 먼저 넣도록 readOrder_를 맞춘다.
    void SortReads(const RigHierarchy& rig) noexcept;
    // 앞의 본들이 component_에 있을 때 bone의 component 기준 자리를 구한다.
    void PlaceBone(uint32 bone, const Transform3f& local) noexcept;
    Transform3d ParentPlace(uint32 bone) const noexcept;

    SharedPtr<const ControlRigBones> bones_;
    // 메시의 본의 차례다.
    Array<Pair> pairs_;
    // 메시의 본마다 pairs_의 번호다. 없으면 NoPair다.
    Array<uint32> pairOfBone_;
    // 넣을 짝의 번호다.
    Array<uint32> readOrder_;
    Array<Transform3d> component_;
    // 메시의 본마다의 표시다.
    Array<uint8> marks_;
    Array<uint16> written_;
    bool resetsToInitial_ = true;
    bool needsReadPlaces_ = false;
    bool needsWritePlaces_ = false;
};

} // namespace rocks
