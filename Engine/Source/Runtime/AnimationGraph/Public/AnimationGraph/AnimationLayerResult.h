#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 레이어를 바꾼 결과다(Docs/Design/AnimationGraph 19.8절).
enum class AnimationLayerStatus : uint8 {
    // 바꿨거나 다음 갱신에 바뀐다. 이미 도는 그래프를 넣은 것도 이것이다.
    Accepted,
    // 그 경로의 Layer 노드가 없다. CallGraph는 바꿀 수 없다.
    NotFound,
    // 그래프가 노드에 없는 입력 pose를 받는다. name이 그 입력이다.
    ExtraInput,
    // 노드가 주는 파라미터가 그래프에 없거나 타입이 다르다. name이 그 파라미터다.
    MissingParameter,
    ParameterType,
    // 스켈레톤이 다르다.
    Skeleton,
    // 그래프나 그것이 부르는 그래프가 이 레이어의 바깥에 있다.
    Recursive,
    // 부르는 깊이가 AnimationMaxCallDepth를, 그래프의 수가 AnimationMaxGraphUnits를 넘는다.
    TooDeep,
    TooMany
};

// 로그에 쓰는 까닭이다. 영어다.
ROCKS_ANIMATIONGRAPH_API const char* AnimationLayerStatusName(AnimationLayerStatus status) noexcept;

struct AnimationLayerResult {
    AnimationLayerStatus status = AnimationLayerStatus::Accepted;
    Name name;

    bool IsAccepted() const noexcept {
        return status == AnimationLayerStatus::Accepted;
    }
};

} // namespace rocks
