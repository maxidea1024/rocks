#pragma once

#include <Base/Types.h>
#include <Plume/PlumeRendererParameterState.h>

namespace rocks {

// 렌더러 매개변수 값의 float 성분 수 상한이다(color·vec4).
inline constexpr usize PlumeRendererParameterMaxFloats = 4;

// 렌더러 매개변수 값 하나다(PlumeRendererParameterReader::Read 결과 — Docs/Design/Plume/
// 10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절).
// - floats: float·half 성분(half는 float로 넓힘). float는 [0], position·vec3는 [0..2], color·vec4는
//   [0..3]이다. 나머지는 0이다.
// - integer: 첫 int32 성분(int·bool — bool은 0이 아니면 참, UE FNiagaraBool::GetValue).
// state가 Value가 아니면 floats·integer는 0이다.
//
// 사용 예:
//   if (value.state == PlumeRendererParameterState::Value) { radius = value.floats[0]; }
//
// 수명: 값 타입이다.
struct PlumeRendererParameterValue {
    PlumeRendererParameterState state = PlumeRendererParameterState::Default;
    float floats[PlumeRendererParameterMaxFloats] = {};
    int32 integer = 0;
};

} // namespace rocks
