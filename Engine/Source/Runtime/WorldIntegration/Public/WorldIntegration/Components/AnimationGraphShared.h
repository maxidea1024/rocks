#pragma once

#include <AnimationGraph/AnimationGraphData.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <WorldIntegration/Components/AnimationGraphBindingTable.h>

namespace rocks {

// 애니메이션 그래프 객체 하나의 재생 자료다(Docs/Design/AnimationGraph 15.2절, EngineRuntime 33.5절
// 공유 값). 내용은 AnimationGraphData다. 로드 통지가 ReadAnimationGraphData로 만들고 그 뒤 바꾸지
// 않는다. 여러 SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 자료는 만든 뒤 읽기만 한다.
// bindings는 게임 스레드에서만 쓴다.
struct AnimationGraphShared final : ComponentAssetShared, AnimationGraphData {
    explicit AnimationGraphShared(Allocator& allocator) noexcept
        : AnimationGraphData(allocator), bindings(allocator) {
    }

    // 메시마다 만든 연결이다. 연결은 이 자료를 쥐고, 표는 연결을 약하게만 쥔다.
    mutable AnimationGraphBindingTable bindings;
};

} // namespace rocks
