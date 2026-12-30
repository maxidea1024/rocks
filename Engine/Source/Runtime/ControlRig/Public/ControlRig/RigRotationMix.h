#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여러 회전을 가중으로 섞는 방법이다(Docs/Design/ControlRig 13.4절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigRotationMix : uint8 {
    // 모두를 한꺼번에 평균한다. 부모의 차례와 상관없다.
    Average = 0,
    // 차례로 하나씩 짧은 쪽을 따라 섞는다. 부모가 셋 이상이면 차례에 따라 조금 다르다.
    Shortest = 1
};

} // namespace rocks
