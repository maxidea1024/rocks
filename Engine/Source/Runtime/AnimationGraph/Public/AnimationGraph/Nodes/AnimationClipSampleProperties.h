#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립 표본 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationClipSampleProperties {
    ROCKS_GENERATED_BODY()

    // AnimationClip의 id다.
    ROCKS_PROPERTY() Guid clip;
    // 참이면 시간이 가까운 쪽으로 간 것으로 본다. advance가 거짓이면 뜻이 없다.
    ROCKS_PROPERTY(Edit, Category = "Sample") bool loop = true;
    // 참이면 지난 시간에서 준 시간까지 지나가며 이벤트와 root motion을 낸다.
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Advance To Time")
    bool advance = false;
};

} // namespace rocks
