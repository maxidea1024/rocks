#pragma once

namespace rocks {
class ModuleLoader;
} // namespace rocks

namespace streaming_bench {

// 장애물이 놓인 2,048 m 바닥의 navmesh를 짓고, 묶음 크기마다 셀로 나눠 셀 하나를 올리고 내리는
// 시간을 출력한다. tile 자리를 키운 편입은 따로 적는다. 비교하려고 navigation 데이터가 없는 셀의
// 편입 시간도 잰다. 실패하면 거짓이다.
bool MeasureNavigation(rocks::ModuleLoader& modules) noexcept;

} // namespace streaming_bench
