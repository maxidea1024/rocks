#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigBone.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// rig를 쓸 메시 하나의 뼈대다(Docs/Design/ControlRig 11.2절). 만든 뒤에는 바꾸지 않는다. 같은
// 메시를 쓰는 캐릭터가 함께 쓰고, 여러 스레드가 동시에 읽어도 된다.
//
// 본의 번호는 pose의 번호와 같고 가상 본도 든다. 소켓은 본들의 뒤에 온다. 소켓은 pose와 주고받지
// 않고 Import Bones 노드만 쓴다.
class ROCKS_CONTROLRIG_API ControlRigBones {
public:
    static constexpr uint32 NoBone = NumericLimits<uint32>::Max();
    // pose를 다루는 쪽이 본의 번호를 uint16으로 쓴다.
    static constexpr uint32 MaxBones = 65535;

    // 빈 뼈대다. Create를 쓴다.
    explicit ControlRigBones(Allocator& allocator) noexcept;

    ControlRigBones(const ControlRigBones&) = delete;
    ControlRigBones& operator=(const ControlRigBones&) = delete;

    // curves는 스켈레톤의 커브 이름이다. 이름이 비었거나 앞의 것과 겹치는 소켓과 빈 커브 이름은
    // 뺀다.
    //
    // 오류: InvalidArgument(이름이 비었거나 겹치는 본, 앞의 본이 아닌 부모, 소켓 뒤의 본, 쓸 수
    // 없는 변환), CapacityExceeded, OutOfMemory.
    static Result<SharedPtr<const ControlRigBones>> Create(Span<const ControlRigBone> bones,
                                                           Span<const Name> curves,
                                                           Allocator& allocator) noexcept;

    // 본이고, 이어서 소켓이다.
    Span<const ControlRigBone> Bones() const noexcept {
        return bones_.View();
    }

    // 소켓을 뺀 수다. pose의 크기와 같다.
    uint32 PoseBoneCount() const noexcept {
        return poseBoneCount_;
    }

    // Bones()와 같은 차례의 component 기준 자세다.
    Span<const Transform3d> ComponentPose() const noexcept {
        return component_.View();
    }

    Span<const Name> Curves() const noexcept {
        return curves_.View();
    }

    // 없으면 NoBone이다. 소켓도 찾는다.
    uint32 Find(Name name) const noexcept;

private:
    Result<void> Fill(Span<const ControlRigBone> bones, Span<const Name> curves) noexcept;
    Result<void> Add(const ControlRigBone& bone) noexcept;

    Array<ControlRigBone> bones_;
    Array<Transform3d> component_;
    Array<Name> curves_;
    HashMap<Name, uint32> indices_;
    uint32 poseBoneCount_ = 0;
};

} // namespace rocks
