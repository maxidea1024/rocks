#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 섹션 연결 하나를 덮어쓰는 값이다(UE Montage_SetNextSection —
// Docs/Design/AnimationComposition 5.1절).
struct AnimationCompositionLink {
    Name section;
    // section이 끝나면 갈 섹션이다. 비어 있으면 연결을 끊는다.
    Name nextSection;
};

} // namespace rocks
