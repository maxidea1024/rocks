#pragma once

namespace rocks {

// 도구를 쓰는 동안 눌린 것이다. 획 도중에 바뀌면 다음에 찍을 때부터 따른다.
struct FoliageToolInput {
    // 지우거나 뺀다.
    bool isShift = false;
    bool isControl = false;
    // 하나씩 놓는 키(I)다.
    bool placesOne = false;
    // 펜을 누르는 힘(0–1)이다. 마우스는 1이다.
    float pressure = 1.0f;
};

} // namespace rocks
