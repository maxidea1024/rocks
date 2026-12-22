#pragma once

#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 무작위·utility 선택이 고를 자식 후보 하나다(Docs/Design/StateTree 10.4절). score는 utility 선택만
// 채운다.
struct StateTreeSelectionCandidate {
    StateTreeStateHandle state;
    float score = 0.0f;
};

} // namespace rocks
