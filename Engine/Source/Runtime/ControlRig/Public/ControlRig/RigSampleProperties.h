#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 지난 값을 기억하는 노드의 속성이다: Average Over Time, Value Over Time(Docs/Design/ControlRig
// 14.3절). 메모리의 크기를 정하므로 핀이 아니다.
ROCKS_STRUCT()
struct RigSampleProperties {
    ROCKS_GENERATED_BODY()

    static constexpr int32 MinSamples = 2;
    static constexpr int32 MaxSamples = 512;

    // 이만큼의 지난 시간을 기억한다(초). 핀에 더 큰 값을 줘도 여기까지다.
    ROCKS_PROPERTY(Edit, Category = "History", DisplayName = "Maximum Seconds", Min = 0.01)
    float maximumSeconds = 1.0f;
    // 그 시간을 나누는 수다. 크면 정확하고 메모리를 더 쓴다.
    ROCKS_PROPERTY(Edit, Category = "History", Min = 2, Max = 512)
    int32 samples = 64;
};

} // namespace rocks
