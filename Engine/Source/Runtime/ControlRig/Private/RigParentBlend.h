#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 한 요소가 따르는 부모들을 섞은 것이다. 요소의 local(오프셋을 더한 것)을 base라 할 때 global은
// 다음과 같다. 셋 다 base를 바로 되구할 수 있는 모양이다.
//   이동 = columns × base의 이동 + origin
//   회전 = rotation × (signs로 뒤집은 base의 회전)
//   크기 = scale × base의 크기
struct RigParentBlend {
    // 부모 하나의 세 성분을 모두 따르면 그 부모다. 그때 나머지는 쓰지 않는다.
    uint32 single = NumericLimits<uint32>::Max();
    // 거짓이면 그 성분은 base의 것 그대로다.
    bool followsTranslation = false;
    bool followsRotation = false;
    bool followsScale = false;
    Vec3d columns[3];
    Vec3d origin;
    // 섞기 전의 축의 길이의 평균이다.
    Vec3d reach;
    Quatd rotation;
    // 부모의 크기의 부호다. 거울인 부모와 아닌 부모를 함께 따르면 첫 부모의 것이다.
    Vec3d signs = Vec3d(1.0, 1.0, 1.0);
    Vec3d scale;
};

} // namespace rocks
