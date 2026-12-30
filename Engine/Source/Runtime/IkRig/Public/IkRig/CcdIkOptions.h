#pragma once

#include <Core/Math/MathUtility.h>
#include <IkRig/ChainIkOptions.h>

namespace rocks {

struct CcdIkOptions : ChainIkOptions {
    // 끝에 가까운 관절부터 돌린다. 끝 쪽이 먼저 말린다. 거짓이면 뿌리부터라 몸통이 먼저 돈다.
    bool startsFromTail = true;
    // 관절 하나가 한 번에 도는 각이다(라디안). 작으면 여러 관절이 나눠 돈다.
    double stepLimit = math::Pi<double> / 6.0;
};

} // namespace rocks
