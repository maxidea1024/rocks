#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// static bool 머티리얼 교체 하나다(PlumeStaticSwitchCook). renderer는 Sprite 렌더러이고, material은
// 교환 전에는 쿠킹 값(파생 instance), 교환 뒤에는 편집 값(원래 머티리얼)을 쥔다. exchanged는 지금
// 렌더러가 쿠킹 값을 쥐었는가다(되돌리기가 실패한 job만 다시 되돌린다).
struct PlumeStaticSwitchCookJob {
    ObjectHandle renderer{};
    ObjectHandle material{};
    bool exchanged = false;
};

} // namespace rocks
