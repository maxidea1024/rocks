#pragma once

#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <EngineAssets/ComponentAssetLoader.h>

namespace rocks {

// 애니메이션 블렌드 객체 하나의 재생 자료다(Docs/Design/AnimationBlend 6.6절, EngineRuntime 33.5절
// 공유 값). 내용은 AnimationBlendData다. 로드 통지가 ReadAnimationBlendData로 만들고 그 뒤 바꾸지
// 않는다. 여러 SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 만든 뒤 읽기만 한다.
struct AnimationBlendShared final : ComponentAssetShared, AnimationBlendData {
    explicit AnimationBlendShared(Allocator& allocator) noexcept : AnimationBlendData(allocator) {
    }
};

} // namespace rocks
