#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <WorldIntegration/Components/BoneSpace.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

// 코드가 본 변환을 직접 쓰는 skinned 메시 컴포넌트다(UE UPoseableMeshComponent — Docs/Design/
// EngineRuntime 38.11절). 애니메이션 없이 본마다 local pose를 두고, 쓰면 다음 Tick에 component
// 공간·skinning을 다시 만든다. 읽기는 Tick 전에도 지금 local을 합성한 새 값이다. 영속 필드는
// 더하지 않는다(UE와 같다).
//
// 사용 예:
//   auto mesh = world.AddComponent<PoseableMeshComponent>(actor);
//   world.With<PoseableMeshComponent>(mesh.Value(), [&](PoseableMeshComponent& component) noexcept
//   {
//       return component.SetBoneRotationByName(headName, Rotator<double>(0.0, 30.0, 0.0),
//                                              BoneSpace::Component);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Poseable Mesh", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API PoseableMeshComponent : public SkinnedMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PoseableMeshComponent(Allocator& allocator) noexcept;

    // name 본의 변환을 space 기준 transform으로 쓴다(UE SetBoneTransformByName). 부모 본 기준
    // local로 바꿔 두고 다음 Tick에 component 공간을 다시 만든다.
    //
    // 오류: 로드 사본이 없거나 없는 이름, transform이 유효하지 않으면(비유한·정규화 안 된 회전)
    // InvalidArgument. leader pose 중이면 InvalidArgument와 Warning이다(pose는 leader 것이다).
    Result<void> SetBoneTransformByName(Name name, const Transform& transform,
                                        BoneSpace space) noexcept;

    // space 기준 지금 변환의 위치·회전·scale 하나만 바꿔 쓴다(UE SetBoneLocationByName·
    // SetBoneRotationByName·SetBoneScaleByName). 오류는 SetBoneTransformByName과 같다.
    Result<void> SetBoneLocationByName(Name name, const Vec3d& location, BoneSpace space) noexcept;
    Result<void> SetBoneRotationByName(Name name, const Rotator<double>& rotation,
                                       BoneSpace space) noexcept;
    Result<void> SetBoneScaleByName(Name name, const Vec3d& scale, BoneSpace space) noexcept;

    // name 본의 space 기준 변환이다(UE GetBoneTransformByName). leader가 없으면 지금 local을 바로
    // 합성한다(Tick 전에도 새 값). leader가 있으면 leader(SkeletalMeshComponent)의 같은 이름 본
    // 값이다.
    //
    // 오류: 로드 사본이 없거나 없는 이름이면 InvalidArgument. leader가 SkeletalMeshComponent가
    // 아니거나 leader에 그 이름이 없으면 InvalidArgument와 Warning이다.
    Result<Transform> GetBoneTransformByName(Name name, BoneSpace space) const noexcept;

    // GetBoneTransformByName의 위치·회전·scale이다. 오류도 같다.
    Result<Vec3d> GetBoneLocationByName(Name name, BoneSpace space) const noexcept;
    Result<Rotator<double>> GetBoneRotationByName(Name name, BoneSpace space) const noexcept;
    Result<Vec3d> GetBoneScaleByName(Name name, BoneSpace space) const noexcept;

    // name 본 local을 참조 local로 되돌린다(UE ResetBoneTransformByName — Rocks는 바로 다음 Tick에
    // 보이게 갱신 표지를 세운다). 오류: 로드 사본이 없거나 없는 이름이면 InvalidArgument.
    Result<void> ResetBoneTransformByName(Name name) noexcept;

    // source(SkeletalMeshComponent)의 지금 pose를 local로 복사한다(UE
    // CopyPoseFromSkeletalComponent). 같은 공유 사본·같은 본 수면 통째로, 아니면 참조 local 위에
    // 같은 이름 본만 덮는다. source local은 source component 공간에서 부모 기준 상대로 얻는다.
    // source pose가 비었으면(해제 중) 무동작 성공이다.
    //
    // 오류: 로드 사본이 없으면 InvalidArgument, source가 SkeletalMeshComponent가 아니거나 죽은
    // handle이면 World 조회 오류다.
    Result<void> CopyPoseFromSkeletalComponent(ObjectHandle source) noexcept;

    // 본 local pose다(본 수 길이 — 사본이 없으면 빈다, UE GetBoneSpaceTransforms).
    Span<const Transform3f> BoneLocalTransforms() const noexcept {
        return boneLocal_.View();
    }

    // 다음 Tick에 component 공간을 다시 만들지다(UE bNeedsRefreshTransform).
    bool IsPoseRefreshPending() const noexcept {
        return poseDirty_;
    }

protected:
    void OnPoseTick(const TickContext& context) noexcept override;
    void OnSkinnedMeshChanged() noexcept override;
    void OnLeaderPoseChanged() noexcept override;

private:
    // leader pose 중이면 Warning 뒤 InvalidArgument다(쓰기 API — pose는 leader 것이다).
    Result<void> RejectWhileFollowing(StringView api) const noexcept;
    // name의 본 번호다. 사본이 없거나 없는 이름이면 InvalidArgument다.
    Result<uint32> FindPoseBone(Name name) const noexcept;
    // 지금 local을 루트부터 합성한 bone의 component 변환이다(UE FA2CSPose).
    Transform3d ComposeComponent(uint32 bone) const noexcept;
    // local로 모든 본 component 공간을 채우고 skinning·bounds·소켓 자식을 갱신한다.
    void ApplyLocalPose() noexcept;
    // 컴포넌트 월드 변환이다(UE GetComponentTransform).
    Transform3d ComponentWorld() const noexcept;

    ROCKS_NATIVE() Array<Transform3f> boneLocal_;
    ROCKS_NATIVE() Array<uint16> poseBones_;
    ROCKS_NATIVE() bool poseDirty_ = false;
};

} // namespace rocks
