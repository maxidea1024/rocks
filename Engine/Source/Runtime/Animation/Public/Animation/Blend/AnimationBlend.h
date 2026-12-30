#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlendAnalysis.h>
#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendBoneSpeed.h>
#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendEventMode.h>
#include <Animation/Blend/AnimationBlendRateAxis.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <Base/Compiler.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class ObjectRegistry;

// 축 수의 상한이다.
inline constexpr uint32 AnimationBlendMaxAxes = 2;

// 애니메이션 블렌드다(UE UBlendSpace·UBlendSpace1D·UAimOffsetBlendSpace —
// Docs/Design/AnimationBlend 3장). 클립을 축 위의 점에 놓고, 입력 값에 가까운 클립들을 섞어
// 재생한다. 속도와 방향으로 걷기와 달리기를 섞을 때 쓴다. 표본이 모두 가산이면 조준 블렌드다.
//
// 사용 예(코드로 만들기):
//   AnimationBlend& locomotion = ...;                 // Registry가 만든 객체
//   InitializeAnimationBlend(locomotion, 1);          // 축 하나
//   locomotion.axes[0].max = 600.0f;                  // cm/s
//   auto walk = AddAnimationBlendClip(registry, access, locomotionHandle, walkClip);
//   AnimationBlendSample sample;
//   sample.clip = walk.Value();
//   sample.position = {150.0f, 0.0f};
//   (void)locomotion.samples.TryPushBack(sample);
//   AnimationBlendDiagnostic failure;
//   ValidateAnimationBlend(registry, access, locomotion, &failure);
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class AnimationBlend final : public AnimationAsset {
    ROCKS_GENERATED_BODY()

public:
    explicit AnimationBlend(Allocator& allocator) noexcept
        : clips(allocator), axes(allocator), samples(allocator), boneWeightSpeeds(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          previewMesh(allocator), previewBaseClip(allocator), analysis(allocator)
#endif
    {
    }

    // 표본이 쓰는 클립이다(Hard). 비어 있는 원소와 같은 클립을 두지 않는다. 표본이 번호로
    // 가리키므로 순서를 바꾸면 표본도 고쳐야 한다.
    ROCKS_PROPERTY() ObjectRefArray<AnimationClip> clips;
    // 입력 축 1개나 2개다.
    ROCKS_PROPERTY(Edit, Category = "Axis Settings") Array<AnimationBlendAxis> axes;
    ROCKS_PROPERTY() Array<AnimationBlendSample> samples;

    // 참이면 삼각형 대신 격자로 보간한다(4.4절).
    ROCKS_PROPERTY(Edit, Category = "Input Interpolation") bool useGrid = false;
    ROCKS_PROPERTY(Edit, Category = "Input Interpolation",
                   DisplayName = "Preferred Triangulation Direction")
    AnimationBlendDiagonal diagonal = AnimationBlendDiagonal::Tangential;
    ROCKS_PROPERTY(Edit, Category = "Input Interpolation", DisplayName = "Axis to Scale Animation",
                   Help = "Speeds the animation up or down when the input leaves the axis range or "
                          "the smoothed input lags behind, so feet do not slide.")
    AnimationBlendRateAxis rateAxis = AnimationBlendRateAxis::None;

    // 표본 가중이 1초에 바뀌는 양이다(유한, 0 이상). 0이면 바로 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", Min = 0, DisplayName = "Weight Speed")
    float weightSpeed = 0.0f;
    // 가중을 부드럽게 시작하고 끝내는지다. 거짓이면 일정한 속도로 바꾼다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", DisplayName = "Smoothing")
    bool weightEaseInOut = true;
    // 본과 그 자손마다 weightSpeed를 대신하는 속도다. boneProfile과 함께 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", DisplayName = "Per Bone Overrides")
    Array<AnimationBlendBoneSpeed> boneWeightSpeeds;
    // 본별 속도를 정하는 스켈레톤의 블렌드 프로필이다(Skeleton::blendProfiles). scale이 0이면
    // weightSpeed, 1이면 boneProfileSpeed다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", DisplayName = "Blend Profile",
                   Help = "Name of a blend profile on the skeleton that sets the weight speed per "
                          "bone.")
    Name boneProfile;
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", Min = 0,
                   DisplayName = "Blend Profile Weight Speed")
    float boneProfileSpeed = 0.0f;
    // 본별 속도가 있을 때 회전을 메시 공간에서 섞는지다.
    ROCKS_PROPERTY(Edit, Category = "Sample Smoothing", DisplayName = "Allow Mesh Space Blending")
    bool meshSpaceBoneBlend = false;

    // 애니메이션 그래프 노드가 쓸 기본값이다. 단일 재생은 PlayAnimation의 인자를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Animation") bool loop = true;
    // 표본을 동기 마커로 맞추는지다(6.2절). 마커가 없으면 재생 위치로 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Animation", DisplayName = "Allow Marker Based Sync")
    bool markerSync = true;
    // 처음부터 지난 마커의 수까지 맞추는지다.
    ROCKS_PROPERTY(Edit, Category = "Animation", DisplayName = "Should Match Sync Phases")
    bool matchMarkerPhases = false;
    ROCKS_PROPERTY(Edit, Category = "Animation Notifies", DisplayName = "Notify Trigger Mode")
    AnimationBlendEventMode eventMode = AnimationBlendEventMode::HighestWeight;

#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 미리 볼 때 쓰는 SkeletalMesh다. 비어 있으면 같은 스켈레톤의 메시에서 고른다.
    // Animation은 Mesh 모듈을 모르므로 타입을 좁히지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> previewMesh;
    // 가산 블렌드를 더해 보일 바탕 클립이다. 비어 있으면 첫 가산 표본의 기준 클립, 그것도 없으면
    // 참조 pose다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Preview", DisplayName = "Preview Base Pose")
    SoftObjectRef<AnimationClip> previewBaseClip;
    // 축마다 표본의 값을 재는 설정이다. 축보다 적으면 나머지 축은 재지 않는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Analysis") Array<AnimationBlendAnalysis> analysis;
#endif
};

// 새 블렌드에 기본값 축을 axisCount개 넣는다. 에셋을 새로 만드는 쪽이 한 번 부른다.
//
// 오류: axisCount가 0이거나 AnimationBlendMaxAxes보다 크면 InvalidArgument, 축이 이미 있으면
// AlreadyExists, 할당 실패는 그 오류다. 실패하면 blend는 그대로다.
ROCKS_ANIMATION_API Result<void> InitializeAnimationBlend(AnimationBlend& blend,
                                                          uint32 axisCount) noexcept;

// blend의 clips에서 clip의 번호를 돌려준다. 없으면 끝에 더한다.
//
// 오류: null clip InvalidArgument, 풀기·참조 쓰기의 오류(ObjectRegistry::AddReference — clip이
// AnimationClip이 아니면 TypeMismatch), 할당 실패. 실패하면 clips는 그대로다.
ROCKS_ANIMATION_API Result<uint32> AddAnimationBlendClip(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle blend,
                                                         ObjectHandle clip) noexcept;

} // namespace rocks
