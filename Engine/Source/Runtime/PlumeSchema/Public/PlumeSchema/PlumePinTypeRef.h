#pragma once

#include <Plume/PlumeTypeId.h>

namespace rocks {

// 스크립트 그래프 핀 타입을 Plume 타입과 정적 표지로 푼 값이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.11.1절). 범위 밖 핀 타입이면 type이 무효(0)다.
struct PlumePinTypeRef {
    PlumeTypeId type;
    bool isStatic = false;

    friend constexpr bool operator==(PlumePinTypeRef, PlumePinTypeRef) noexcept = default;
};

} // namespace rocks
