#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <EngineAssets/ComponentAssetLoader.h>

namespace rocks {

// 컴포지션 객체 하나의 재생 자료다(Docs/Design/AnimationComposition 6.9절, EngineRuntime 33.5절
// 공유 값). 내용은 AnimationCompositionData다. 로드 통지가 ReadAnimationCompositionData로 만들고 그
// 뒤 바꾸지 않는다. 여러 SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 만든 뒤 읽기만 한다.
struct AnimationCompositionShared final : ComponentAssetShared, AnimationCompositionData {
    explicit AnimationCompositionShared(Allocator& allocator) noexcept
        : AnimationCompositionData(allocator) {
    }
};

} // namespace rocks
