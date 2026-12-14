#pragma once

#include <Base/Types.h>

namespace rocks {

// 내장 연산의 위치(position) 입력 검사 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.12.5절, UE FNiagaraOpInfo::InputTypeValidationFunction — UE 검사 함수마다 하나). 검사에 걸리면
// 컴파일러가 Warning을 남기고 컴파일은 잇는다. numericOutputMode가 Custom인 연산의 출력 타입도 이
// 규칙이 정한다. 아래 p는 position 타입 입력 수다.
enum class PlumeOpPositionRule : uint8 {
    // 검사하지 않는다.
    None,
    // p > 0이면 경고(UE NoPositionTypeCheck — 큰 좌표가 깨지는 연산).
    NoPosition,
    // p > 1이면 경고. p > 0이면 출력은 position이다.
    Add,
    // p > 2이면 경고. p = 1이면 출력은 position, p > 1이면 vec3다.
    Subtract,
    // p > 1이거나 p = 1인데 셋째 입력(C)이 위치가 아니면 경고. p = 1이면 출력은 position이다.
    MultiplyAdd,
    // p > 0인데 p ≠ 2이거나 셋째 입력(C)이 위치면 경고. p = 2면 출력은 position이다.
    Lerp,
    // p가 0도 3도 아니면 경고. p = 3이면 출력은 position이다.
    Clamp,
    // p가 0도 2도 아니면 경고. p = 2면 출력은 position이다.
    Min,
    // Min과 같다(문구만 다르다).
    Max,
    // p가 0도 2도 아니면 경고(비교 연산 — 출력은 bool 고정).
    Compare
};

} // namespace rocks
