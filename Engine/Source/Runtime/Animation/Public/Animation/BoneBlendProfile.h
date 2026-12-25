#pragma once

#include <Animation/BoneBlendProfileMode.h>
#include <Animation/BoneBlendScale.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본마다 블렌드의 속도나 세기를 다르게 하는 프로필이다(UE UBlendProfile —
// Docs/Design/AnimationComposition 7.3절). 스켈레톤이 갖고(Skeleton::blendProfiles), 컴포지션의
// 블렌드(AnimationCompositionBlend::boneProfile)와 애니메이션 블렌드(AnimationBlend::boneProfile)가
// 이름으로 고른다. 애니메이션 블렌드는 mode를 보지 않는다.
//
// 사용 예(팔을 절반의 시간에 블렌드):
//   BoneBlendProfile fastArm(allocator);
//   fastArm.name = names.TryIntern("FastArm").Value();
//   fastArm.mode = BoneBlendProfileMode::TimeFactor;
//   BoneBlendScale arm;
//   arm.boneName = names.TryIntern("upperarm_r").Value();
//   arm.scale = 0.5f;
//   auto added = fastArm.bones.TryPushBack(arm);
ROCKS_STRUCT()
struct BoneBlendProfile {
    ROCKS_GENERATED_BODY()

    explicit BoneBlendProfile(Allocator& allocator) noexcept : bones(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Blend Profile") Name name;
    ROCKS_PROPERTY(Edit, Category = "Blend Profile")
    BoneBlendProfileMode mode = BoneBlendProfileMode::WeightFactor;
    // 적지 않은 본의 scale은 1이고, BlendMask면 0이다. 같은 본을 두 번 적을 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Blend Profile") Array<BoneBlendScale> bones;
};

} // namespace rocks
