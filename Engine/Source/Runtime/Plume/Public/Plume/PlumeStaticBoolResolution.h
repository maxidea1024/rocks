#pragma once

#include <Plume/PlumeStaticBoolStatus.h>

namespace rocks {

// static bool binding 하나를 푼 결과다(PlumeResolveStaticBool). value는 status가 Resolved일 때만
// 뜻이 있다(그 밖에는 거짓).
struct PlumeStaticBoolResolution {
    PlumeStaticBoolStatus status = PlumeStaticBoolStatus::NotWritten;
    bool value = false;
};

} // namespace rocks
