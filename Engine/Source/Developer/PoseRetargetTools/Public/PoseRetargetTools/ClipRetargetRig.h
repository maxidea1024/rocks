#pragma once

#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetTools/ClipRetargetMesh.h>

namespace rocks {

// 클립을 옮길 메시 짝이다(Docs/Design/PoseRetarget 6.2절). 한 번 만들어 모든 클립이 함께 쓴다.
//
//   auto rig = ClipRetargetRig::Build(retarget, {sourceMesh, sourceSkeleton},
//                                     {targetMesh, targetSkeleton}, allocator);
//   if (!rig) { return rig.Error(); }
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 읽는다.
class ROCKS_POSERETARGETTOOLS_API ClipRetargetRig {
public:
    explicit ClipRetargetRig(Allocator& allocator) noexcept;

    // 두 메시를 뼈대와 잇고 retarget을 연결한다. 메시의 모든 본을 쓴다. 메시와 뼈대에서 버린
    // 것(가상 본, 소켓)은 경고 로그로 낸다. 리타깃에서 쓰지 못한 것은 Binding().Issues()에 있다.
    // 에셋을 가진 Registry의 소유 스레드에서 부른다. 오류(Error 로그): 빈 인자 InvalidArgument,
    // BuildPoseSkeleton의 것, BindRetarget의 것, OutOfMemory.
    static Result<SharedPtr<const ClipRetargetRig>>
    Build(SharedPtr<const RetargetTemplate> retarget, const ClipRetargetMesh& source,
          const ClipRetargetMesh& target, Allocator& allocator) noexcept;

    const PoseSkeleton& Source() const noexcept {
        return source_;
    }

    const PoseSkeleton& Target() const noexcept {
        return target_;
    }

    // 원본 메시의 모든 본이다.
    const RequiredBones& SourceBones() const noexcept {
        return sourceBones_;
    }

    const SharedPtr<const RetargetBinding>& Binding() const noexcept {
        return binding_;
    }

private:
    PoseSkeleton source_;
    PoseSkeleton target_;
    RequiredBones sourceBones_;
    SharedPtr<const RetargetBinding> binding_;
};

} // namespace rocks
