#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 구간을 자를 때 자르는 평면 위에 생긴 선 하나다(컴포넌트 공간 cm). 시작은 삼각형의 둘레를 따라
// 갈 때 남는 쪽을 벗어나는 점, 끝은 다시 들어오는 점이다. 그래서 한 메시에서 나온 선은 모두 속이 찬
// 부분을 같은 쪽에 둔다.
struct SectionSliceEdge {
    Vec3 start;
    Vec3 end;
};

} // namespace rocks
