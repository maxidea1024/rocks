#include "ControlRigMeshBones.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <ControlRig/ControlRigBone.h>
#include <ControlRig/ControlRigBones.h>
#include <Core/Containers/Array.h>

namespace rocks::detail {

Result<SharedPtr<const ControlRigBones>> MakeMeshRigBones(const PoseSkeleton& bones,
                                                          Span<const Name> curves,
                                                          Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const ControlRigBones>>;
    Array<ControlRigBone> list(allocator);
    if (auto reserved = list.TryReserve(bones.BoneCount() + bones.Sockets().Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    const Span<const Transform3f> reference = bones.ReferenceLocal();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        const ControlRigBone entry{bones.BoneName(bone), bones.ParentIndex(bone),
                                   reference[bone].ToTransform3d(), false};
        if (auto added = list.TryPushBack(entry); !added) {
            return Made::Failure(added.Error());
        }
    }

    for (const PoseSocket& socket : bones.Sockets()) {
        // 본이 없는 소켓은 메시를 읽을 때 알렸다.
        if (socket.bone < 0) {
            continue;
        }

        const ControlRigBone entry{socket.name, socket.bone, socket.local.ToTransform3d(), true};
        if (auto added = list.TryPushBack(entry); !added) {
            return Made::Failure(added.Error());
        }
    }

    return ControlRigBones::Create(list.View(), curves, allocator);
}

} // namespace rocks::detail
