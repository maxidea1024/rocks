#pragma once

#include <Animation/BoneBlendProfileMode.h>
#include <AnimationTools/SkeletonImportBlendScale.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 스켈레톤 임포트 명세의 본별 블렌드 프로필 하나다(BoneBlendProfile 필드 — 이름은 문자열,
// Docs/Design/UnrealExchange 21.8절). bones는 ImportSkeleton이 끝날 때까지 산다.
//
// 사용 예:
//   const SkeletonImportBlendScale arm[] = {{"upperarm_r", 0.5f}, {"lowerarm_r", 0.5f}};
//   const SkeletonImportBlendProfile profiles[] = {
//       {"FastArm", BoneBlendProfileMode::TimeFactor, arm}};
//   spec.blendProfiles = profiles;
struct SkeletonImportBlendProfile {
    StringView name{};
    BoneBlendProfileMode mode = BoneBlendProfileMode::WeightFactor;
    Span<const SkeletonImportBlendScale> bones{};
};

} // namespace rocks
