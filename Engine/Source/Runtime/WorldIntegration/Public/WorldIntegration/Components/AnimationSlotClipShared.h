#pragma once

#include <AnimationRuntime/Composition/AnimationSlotClipData.h>
#include <EngineAssets/ComponentAssetLoader.h>

namespace rocks {

// 슬롯에 재생할 클립 객체 하나의 자료다(Docs/Design/AnimationComposition 6.10절, EngineRuntime
// 33.5절 공유 값). 내용은 AnimationSlotClipData다. 로드 통지가 ReadAnimationSlotClipData로 만들고
// 그 뒤 바꾸지 않는다. 여러 SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 만든 뒤 읽기만 한다.
struct AnimationSlotClipShared final : ComponentAssetShared, AnimationSlotClipData {
    explicit AnimationSlotClipShared(Allocator& allocator) noexcept
        : AnimationSlotClipData(allocator) {
    }
};

} // namespace rocks
