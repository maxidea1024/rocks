#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

// 리타깃 pose를 맞추거나 바닥에 놓을 때 건너뛴 것이다(Docs/Design/PoseRetarget 7.4절). 창이 Output
// Log에 적는다.
struct RetargetAlignIssue {
    enum class Kind : uint8 {
        // 메시에 없는 본이다.
        MissingBone,
        // 짝지은 사슬에 없는 본이라 상대가 없다.
        UnmappedBone,
        // 사슬의 끝 본이라 앞으로 가는 방향이 없다.
        ChainEnd,
        // side의 사슬이 그 자리에서 길이가 없다.
        NoDirection,
        // 골반의 방향을 정할 척추 사슬의 짝이 없다.
        NoSpine,
        // side의 메시에서 그 본과 자손에 묶인 정점이 없다.
        NoVertices,
        // side의 메시에서 정점을 읽지 못해 아무것도 바꾸지 않았다. bone은 비어 있다.
        NoMeshPoints,
        // rig의 골반이 메시에 없다. bone은 골반이다.
        MissingPelvis,
        // 골반의 아래에 있지 않아, 골반을 옮겨도 움직이지 않는 본이다.
        NotUnderPelvis,
    };

    Kind kind = Kind::MissingBone;
    RetargetSide side = RetargetSide::Target;
    Name bone;
};

} // namespace rocks
