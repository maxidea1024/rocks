#pragma once

#include "ControlRigLinkTarget.h"

#include <Base/Types.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ControlRigBones;
class World;
struct ControlRigMeshLink;

namespace detail {

// rig가 만들 때 읽는 메시의 뼈대다(Docs/Design/ControlRig 12.1절): referenceMesh, 없으면 첫 메시
// 잇기의 메시. 처음 자세는 referenceMesh일 때만 바꾼다.
//
// 스레드: World의 게임 스레드 전용이다.
class ControlRigReferenceMesh {
public:
    explicit ControlRigReferenceMesh(Allocator& allocator) noexcept
        : allocator_(allocator), text_(allocator) {
    }

    // 메시를 다시 보고, 뼈대가 바뀌었는지 돌려준다. 바뀌었으면 rig를 다시 연결한다. 메시를
    // 로드하는 동안과 없어진 뒤에는 앞의 뼈대가 남는다. 오류: OutOfMemory. 그때는 바뀌지 않는다.
    Result<bool> Refresh(World& world, ObjectHandle self, Name referenceMesh,
                         Span<const ControlRigMeshLink> links) noexcept;

    // 메시가 없으면 비었다.
    const SharedPtr<const ControlRigBones>& Bones() const noexcept {
        return bones_;
    }

    bool ReplacesInitialPose() const noexcept {
        return bones_ && isNamed_;
    }

    ObjectHandle& Component() noexcept {
        return component_;
    }

private:
    void Report(ObjectHandle self, ControlRigLinkState state) noexcept;

    Allocator& allocator_;
    ControlRigLinkTarget target_;
    // target_을 referenceMesh가 정했다.
    bool isNamed_ = false;
    bool hasTarget_ = false;
    ObjectHandle component_;
    // 뼈대를 만든 메시 자료의 번호다. 0이면 없다.
    uint64 generation_ = 0;
    SharedPtr<const ControlRigBones> bones_;
    ControlRigLinkState reported_ = ControlRigLinkState::Linked;
    // 작업 버퍼다.
    String text_;
};

} // namespace detail
} // namespace rocks
