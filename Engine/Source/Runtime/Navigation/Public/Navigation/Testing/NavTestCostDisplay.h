#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시험용 Actor(NavTestActor)가 탐색 단계의 node에 적는 비용이다(UE ENavCostDisplay).
ROCKS_ENUM()
enum class NavTestCostDisplay : uint8 {
    // 지나온 비용과 남은 비용의 합이다. 탐색이 이 값이 작은 node부터 꺼낸다.
    Total,
    // 끝까지 남은 비용의 짐작이다.
    Heuristic,
    // 시작부터 지나온 비용이다.
    Travelled
};

} // namespace rocks
