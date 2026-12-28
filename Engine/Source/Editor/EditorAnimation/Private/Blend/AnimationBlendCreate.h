#pragma once

#include "../SkeletonAssetCreate.h"

namespace rocks::editor {

// 새 블렌드의 이름을 지을 때 처음 보이는 이름이다. axisCount는 1이나 2다.
constexpr StringView NewAnimationBlendName(uint32 axisCount) noexcept {
    return axisCount == 1 ? StringView("NewAnimationBlend1D") : StringView("NewAnimationBlend");
}

// 스켈레톤을 고르고 이름을 지은 뒤 블렌드를 만든다(Docs/Design/AnimationBlend 10.2절 — UE
// UBlendSpaceFactoryNew). 흐름과 실패는 BeginSkeletonAssetCreate다. axisCount는 1이나 2다.
//
// 사용 예:
//   .begin = AssetCreationStarter::CreateLambda([services](const AssetCreationStart& start)
//   noexcept {
//       BeginAnimationBlendCreate(services, start, 1);
//   })
void BeginAnimationBlendCreate(const SkeletonAssetCreateServices& services,
                               const AssetCreationStart& start, uint32 axisCount) noexcept;

// skeleton을 쓰고 기본값 축이 axisCount개인 블렌드를 만들어 저장한다. 오류: CreateSkeletonAsset과
// InitializeAnimationBlend의 오류.
Result<AssetId> CreateAnimationBlend(const SkeletonAssetCreateServices& services,
                                     const AssetCreateArgs& args, AssetId skeleton,
                                     uint32 axisCount) noexcept;

} // namespace rocks::editor
