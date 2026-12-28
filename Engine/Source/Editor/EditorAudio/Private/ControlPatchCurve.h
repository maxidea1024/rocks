#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <ToolElements/Charts/ChartPoint.h>

namespace rocks::editor {

// 곡선의 가로(0에서 1)를 나누는 칸 수다. 창 폭에서 한 칸이 한두 픽셀이다.
inline constexpr usize ControlPatchCurveParts = 256;

// patch 입력 하나의 곡선을 점으로 만든다(Docs/Design/AudioSystem 3.65.4절). x는 버스 값, y는
// 엔진이 섞는 값이고, 둘 다 정규화 값이다. 값은 엔진과 같은 ApplyControlCurve나 custom이 낸다.
//
// - Custom이면 [0, 1] 안의 키 자리도 점이고, 앞 키 값을 지키는 구간(Constant)의 끝은 곧게 선다.
// - 유한하지 않은 값(0에서의 Log)은 NaN이라 선이 끊긴다. 엔진도 그 값에서 입력을 건너뛴다.
//
// out을 비우고 채운다. 오류: 엔진이 받지 않는 kind나 scalar InvalidArgument, 할당 실패. 실패하면
// out은 비어 있다.
//
// 사용 예:
//   Array<ui::ChartPoint> points(allocator);
//   (void)BuildControlPatchCurve(audio::ControlCurveKind::Exp, 2.5f, custom, points);
Result<void> BuildControlPatchCurve(audio::ControlCurveKind kind, float scalar,
                                    const TangentCurve& custom,
                                    Array<ui::ChartPoint>& out) noexcept;

} // namespace rocks::editor
