#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

// 부르는 노드가 값 핀으로 주는 파라미터다.
struct AnimationCallValue {
    Name name;
    AnimationValueType type = AnimationValueType::Float;
};

// 부르는 노드의 실행용 설정이다(Docs/Design/AnimationGraph 19.2절).
struct AnimationCallSettings {
    // 비어 있지 않고 그래프에서 하나뿐이다.
    Name name;
    // AnimationGraphData::graphs의 번호다.
    uint32 graph = 0;
    // pose 입력마다의 이름이다. 겹치지 않는다.
    Span<const Name> inputs;
    // 값 입력마다의 파라미터다. 겹치지 않는다.
    Span<const AnimationCallValue> parameters;
    // Layer 노드다. 아래와 함께 Layer에만 뜻이 있다. 실행 중에 그래프를 바꿀 수 있다.
    bool isLayer = false;
    // 바꿀 때 부탁하는 관성의 시간(초)과 본별 블렌드 프로필이다. 0이면 바로 바뀐다.
    float blendDuration = 0.0f;
    Name blendProfile;
};

} // namespace rocks
