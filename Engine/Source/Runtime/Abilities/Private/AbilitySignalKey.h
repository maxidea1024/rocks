#pragma once

#include "AbilitySignal.h"

#include <Core/Text/Name.h>

namespace rocks {

class AbilityTask;

namespace detail {

// task가 듣는 일이다. state와 task는 EndState일 때만 정해진다.
struct AbilitySignalKey {
    AbilitySignal signal = AbilitySignal::InputPressed;
    Name state{};
    const AbilityTask* task = nullptr;
};

} // namespace detail
} // namespace rocks
