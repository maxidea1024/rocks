#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 블렌드 표본 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationBlendSampleProperties {
    ROCKS_GENERATED_BODY()

    // AnimationBlend의 id다.
    ROCKS_PROPERTY() Guid blend;
    // AnimationClipSampleProperties와 같다.
    ROCKS_PROPERTY(Edit, Category = "Sample") bool loop = true;
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Advance To Position")
    bool advance = false;
};

} // namespace rocks
