#pragma once

#include <Base/Types.h>

namespace streaming_bench {

// 한 변이 sideCells인 정사각형 셀 표에서 셀 고르기 한 번의 시간을 재어 출력한다. 소스는 하나와
// 넷일 때를 잰다. 실패하면 거짓이다.
bool MeasureSelection(rocks::uint32 sideCells) noexcept;

// 소스가 셀 경계를 가운데 두고 왕복할 때, 왕복 한 번에 바뀌는 셀 수를 진폭마다 출력한다. 시간은
// 재지 않으므로 결과가 늘 같다. 실패하면 거짓이다.
bool MeasureBoundaryRoundTrips() noexcept;

} // namespace streaming_bench
