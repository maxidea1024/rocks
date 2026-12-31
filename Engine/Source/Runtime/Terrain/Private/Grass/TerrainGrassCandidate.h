#pragma once

#include <Base/Types.h>

namespace rocks {

// 이번 Tick에 놓을 수 있는 구역이다. 가까운 것부터 시작한다.
struct TerrainGrassCandidate {
    double distance = 0.0;
    usize entry = 0;
    usize patch = 0;
    usize section = 0;
    // 앞의 grass가 보인다. 빈 구역이 모두 먼저다: 입력이 매 프레임 바뀌는 구역이 앞에 서면 빈
    // 구역의 차례가 오지 않는다.
    bool hasGrass = false;
    // 제외 상자만 바뀌어 다시 놓는다. 프레임마다 시작하는 수의 상한에 들지 않는다.
    bool refresh = false;
};

} // namespace rocks
