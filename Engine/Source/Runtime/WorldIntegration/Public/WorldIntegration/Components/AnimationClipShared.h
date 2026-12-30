#pragma once

#include <AnimationRuntime/AnimationClipData.h>
#include <EngineAssets/ComponentAssetLoader.h>

namespace rocks {

// 단일 클립 재생이 읽는 클립 객체 하나의 공유 사본이다(Docs/Design/EngineRuntime 38.10절 CM7e1 —
// 33.5절 공유 값). 내용은 AnimationClipData다. 로드 통지가 ReadAnimationClipData로 만들고 그 뒤
// 바꾸지 않는다. 여러 SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 만든 뒤 읽기만 한다.
struct AnimationClipShared final : ComponentAssetShared, AnimationClipData {
    explicit AnimationClipShared(Allocator& allocator) noexcept : AnimationClipData(allocator) {
    }
};

} // namespace rocks
