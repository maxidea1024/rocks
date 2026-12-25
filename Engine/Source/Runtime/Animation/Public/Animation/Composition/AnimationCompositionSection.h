#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 타임라인을 나눈 이름 있는 부분이다(UE FCompositeSection — Docs/Design/AnimationComposition
// 4.1절). 다음에 놓인 섹션의 시작까지, 마지막 섹션은 컴포지션 끝까지가 범위다.
ROCKS_STRUCT()
struct AnimationCompositionSection {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    // 타임라인 기준 시작 시간(초)이다.
    ROCKS_PROPERTY() float startTime = 0.0f;
    // 이 섹션이 끝나면 갈 섹션이다. 자기 이름이면 반복하고, 비어 있으면 여기서 끝난다.
    ROCKS_PROPERTY() Name nextSection;
};

} // namespace rocks
