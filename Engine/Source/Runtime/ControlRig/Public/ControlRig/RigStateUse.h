#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드가 프레임을 넘어 갖는 메모리를 어디에 쓰는지다(Docs/Design/ControlRig 4.4절). 노드를 건너뛴
// 프레임이 있었을 때 하는 일이 다르다.
enum class RigStateUse : uint8 {
    // 앞 프레임에서 이어지는 값이다. 건너뛰었으면 처음부터 시작한다. 예: 스프링의 속도.
    Continuous,
    // 건너뛰어도 이어진다. 예: 난수의 차례. 처음부터 다시 뽑으면 늘 같은 수다.
    Kept,
    // 결과를 바꾸지 않는 기억이다. 예: 앞의 입력과 그 결과. 메모리를 얻지 못하면 오류 없이 기억하지
    // 않는다. 노드는 RigNodeContext::Cache로 읽는다.
    Cache
};

} // namespace rocks
