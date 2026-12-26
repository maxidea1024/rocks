#pragma once

#include <Core/Text/Name.h>
#include <Tags/TagId.h>

namespace rocks {

// CallerMagnitude의 실행 값이다(Docs/Design/Abilities 3.4절).
struct CallerMagnitudeTemplate {
    // 0이면 name으로 찾는다.
    tags::TagId tag{};
    Name name{};
    bool optional = false;
    float fallback = 0.0f;
};

} // namespace rocks
