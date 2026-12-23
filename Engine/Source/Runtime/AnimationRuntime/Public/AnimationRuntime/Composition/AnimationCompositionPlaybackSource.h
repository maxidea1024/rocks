#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>

namespace rocks {

// 재생기에 넘기는 컴포지션이다(Docs/Design/AnimationComposition 6.8절). 재생이 끝나고 이벤트를 모두
// 꺼내 갈 때까지 재생기가 함께 쥔다.
struct AnimationCompositionPlaybackSource {
    // 상태 조회, 통지, 로그에 쓰는 에셋이다. 에셋 없이 만든 재생이면 비어 있다.
    AssetId asset;
    SharedPtr<const AnimationCompositionData> data;
    // data와 재생할 메시의 연결이다. root motion과 pose에 쓴다.
    SharedPtr<const AnimationCompositionBinding> binding;
};

} // namespace rocks
