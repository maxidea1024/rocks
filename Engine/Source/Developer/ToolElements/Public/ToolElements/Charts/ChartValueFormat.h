#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// 판독 값 하나를 글자로 만드는 함수다(Docs/Design/UiToolkit 30.4절). 값을 out 끝에 붙인다. 단위나
// 환산한 값을 함께 보일 때 쓴다. 실패하면 판독을 보이지 않고 경고를 남긴다. 부르는 쪽은 차트가
// 쥔 동안 잡은 객체를 살려 둔다.
//
// 사용 예(0에서 1을 퍼센트로):
//   chart->Series(0)->readoutFormat = ChartValueFormat::CreateLambda(
//       [](double value, String& out) noexcept {
//           auto added = FormatChartValue(value * 100.0, 0, false, out);
//           return added ? out.TryAppend(" %") : added;
//       });
using ChartValueFormat = Delegate<Result<void>(double, String&)>;

} // namespace rocks::ui
