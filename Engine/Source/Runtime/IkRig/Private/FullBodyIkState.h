#pragma once

#include "FullBodyIkBody.h"
#include "FullBodyIkPin.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 전신 풀이 한 번이 쓰는 배열이다. 내용은 부르는 사이에 이어지지 않는다.
struct FullBodyIkState {
    // 막대마다 하나다.
    Span<FullBodyIkBody> bodies;
    // 목표마다 하나다.
    Span<FullBodyIkPin> pins;
    // 목표들이 있던 자리와 갈 자리다. 목표의 수와 길이가 같다.
    Span<Vec3d> points;
    Span<Vec3d> movedPoints;
    // 노드마다 하나다. 풀기 전의 자리와 회전을 받아 푼 것으로 바꾼다.
    Span<Vec3d> positions;
    Span<Quatd> rotations;
    // 노드마다 하나다. 켜진 목표로 가는 길에 있어 푼 것이면 참이다.
    Span<bool> isMoved;
};

} // namespace rocks
