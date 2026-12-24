#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <ToolElements/Charts/ChartPoint.h>

namespace rocks::editor {

// 한 주기나 AD의 한 구간(attack, decay)을 나누는 점 수다. 창 폭에서 점 하나가 한두 픽셀이라 직각인
// 모양도 곧게 보인다.
inline constexpr usize ControlCurvePartPoints = 256;

// 생성기가 내는 값을 시간(초)에 따른 점으로 만든다(Docs/Design/AudioSystem 3.60c.5절). 값은 엔진과
// 같은 StepControlLfo, StepControlAd가 낸다. 첫 점은 0초이고 마지막 점의 x가 보일 길이다.
//
// - LFO: 두 주기. 주파수가 0이면 1초. seed는 난수 모양의 것이다. 엔진은 모듈레이터의 Key를 쓴다.
// - AD: attack과 decay의 합. 반복하면 두 번. 길이가 0이면 0.1초.
// - bypass: 같은 길이에 값 1인 두 점.
//
// out을 비우고 채운다. 오류: 엔진이 받지 않는 설정 InvalidArgument(bypass여도 같다), 할당 실패.
// 실패하면 out은 비어 있다.
//
// 사용 예:
//   Array<ui::ChartPoint> points(allocator);
//   if (BuildControlCurve(lfo.Values(), lfo.Key(), lfo.bypass, points)) { ... }
Result<void> BuildControlCurve(const audio::ControlLfoSettings& settings, uint64 seed, bool bypass,
                               Array<ui::ChartPoint>& out) noexcept;
Result<void> BuildControlCurve(const audio::ControlAdSettings& settings, bool bypass,
                               Array<ui::ChartPoint>& out) noexcept;

} // namespace rocks::editor
