#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// static bool 머티리얼 교체 하나다(PlumeStaticSwitchCook). renderer는 Sprite 렌더러이고, material은
// 교환 전에는 쿠킹 값(파생 instance), 교환 뒤에는 편집 값(원래 머티리얼)을 쥔다.
struct PlumeStaticSwitchCookJob {
    ObjectHandle renderer{};
    ObjectHandle material{};
};

} // namespace rocks
