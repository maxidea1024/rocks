#pragma once

#include <Abilities/LeveledValueTemplate.h>

namespace rocks {

// LeveledMagnitude의 실행 값이다(Docs/Design/Abilities 3.4절).
struct LeveledMagnitudeTemplate {
    LeveledValueTemplate magnitude{};
};

} // namespace rocks
