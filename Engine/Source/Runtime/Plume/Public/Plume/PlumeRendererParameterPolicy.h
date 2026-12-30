#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 매개변수 근원을 정하는 규칙이다(Docs/Design/Plume/10-Renderers/
// 10.16-Pu7cLightGather.ko.md 10.16.2절).
enum class PlumeRendererParameterPolicy : uint8 {
    // 속성 binding: 근원(인스턴스 속성·노출 User)에 이름과 binding 타입이 같을 때만 값, 아니면
    // 기본값이다(UE CanBindToHostParameterMap).
    Attribute = 0,
    // 렌더러 enabled binding: 이름이 같은 bool 근원(엔진 값 포함), 없으면 0이다(UE AddZeroed).
    Enabled = 1,
};

} // namespace rocks
