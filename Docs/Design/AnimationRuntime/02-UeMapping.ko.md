# 2. UE 5.8 대응

| UE 5.8 | Rocks | 단계 |
|---|---|---|
| `FReferenceSkeleton` 최종 계층(원본 본 + 가상 본, `RebuildRefSkeleton` — `E/Private/Animation/ReferenceSkeleton.cpp:484`) | `PoseSkeleton`의 본 표 | AR1 |
| `FSkeletonToMeshLinkup`·`USkeleton::IsCompatibleMesh`(`E/Private/Animation/Skeleton.cpp:648`) | `PoseSkeleton`의 스켈레톤 ↔ 메시 대응(`MergeBoneHierarchy` 판정 재사용) | AR1 |
| `USkeletalMeshComponent::ComputeRequiredBones`(`E/Private/Components/SkeletalMeshComponent.cpp:2198`)·`FReferenceSkeleton::EnsureParentsExist` | `BuildRequiredBones` | AR1 |
| `USkinnedMeshComponent::GetSocketRequiredBones`(`E/Private/Components/SkinnedMeshComponent.cpp:6001`)·`USkeletalMesh::FindSocketInfo`(`E/Private/SkeletalMesh.cpp:5306`) | `PoseSkeleton` 소켓 표 | AR1 |
| `FCompactPose`·`FAnimationRuntime::FillWithRefPose`·`FillUpComponentSpaceTransforms` | `Pose`(전체 길이 local 배열)·`ResetToReferencePose`·`FillComponentSpace` | AR1 |
| `FTransform::Multiply`·`GetRelativeTransform`(`C/Private/Math/TransformVectorized.cpp:205·295`) | `Transform3::MultiplyDiscardShear`·`RelativeToDiscardShear` | AR1 |
| `UAnimSequence::GetAnimationPose`·`FAnimationRuntime::RetargetBoneTransform`(`E/Private/Animation/AnimationRuntime.cpp:2928`) | 클립 평가 | AR2 |
| `UAnimSequence::ExtractRootMotion`·`ExtractRootTrackTransform`·`FRootMotionMovementParams` | root motion 뽑기 | AR3 |
| `FAnimationRuntime::BlendPosesTogether`·`BlendTwoPosesTogether`·`ConvertPoseToAdditive`·`AccumulateAdditivePose`·`FBlendedCurve` | 섞기·additive·커브 섞기 | AR4 |
| `UAnimSequenceBase::GetAnimNotifies`·`FAnimNotifyQueue` | 이벤트 뽑기 | AR5 |
| `USkinnedMeshComponent::GetSocketTransform`(`SkinnedMeshComponent.cpp:3525`)·`UpdateRefToLocalMatrices`(`E/Private/SkeletalRender.cpp`) | 소켓·본 변환 질의, skinning 행렬 | AR6 |

정밀도: UE 5.8 pose(`FCompactPose`·component 변환)는 double `FTransform`이고 Rocks pose는 `Transform3f`다(1.2절). 클립 키는 양쪽 다 float이다. UE 값 대조 시험은 float 반올림 허용치(상대 1e-5, 위치 1e-3 cm 수준 — 단계마다 시험에 적는다)로 비교한다.
