#pragma once

#include <AnimationGraph/AnimationLayerResult.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationLayerPlacement.h>

namespace rocks {

// Layer 노드 하나의 지금 상태다(SkeletalMeshComponent::DebugAnimationLayer).
struct AnimationLayerState {
    AnimationLayerPlacement placement = AnimationLayerPlacement::Default;
    // Rejected의 까닭이다. 넣는 중에 오류가 났으면 Accepted이고 error에 그 오류가 있다.
    AnimationLayerStatus status = AnimationLayerStatus::Accepted;
    // Rejected나 LoadFailed의 오류다. 맞지 않은 것뿐이면 None이다.
    ErrorCode error = ErrorCode::None;
    // 맞지 않은 파라미터나 입력이다. 이 컴포넌트가 재생하는 메시의 NamePool 것이다.
    Name name{};
    // 그 자리에서 지금 도는 그래프와 그것의 programHash다. 기본 그래프도 답한다. 돌지 않으면
    // 비어 있다.
    AssetId playing{};
    ContentHash program{};
};

} // namespace rocks
