#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 매개변수 값 하나를 읽은 결과의 종류다(Docs/Design/Plume/10-Renderers/
// 10.16-Pu7cLightGather.ko.md 10.16.2절).
enum class PlumeRendererParameterState : uint8 {
    // 근원 값을 읽었다(floats·integer가 값이다).
    Value = 0,
    // 0이다(enabled binding의 근원 없음, 또는 근원은 있는데 이번 읽기에 값이 없음 — UE AddZeroed).
    Zero = 1,
    // 근원이 없어 슬롯 기본값을 쓴다(UE GetParameterValueOrDefault).
    Default = 2,
};

} // namespace rocks
