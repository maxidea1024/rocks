#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

// RigPoseTransfer가 주고받을 것이다. 목록은 Bind하는 동안만 읽는다.
struct RigPoseTransferOptions {
    // rig에 넣을 본과 rig에서 꺼낼 본이다. 비어 있으면 모두다. rig나 메시에 없는 이름은 지나친다.
    Span<const Name> inputBones;
    Span<const Name> outputBones;
    // 거짓이면 rig에 아무 본도 넣지 않는다.
    bool transfersPose = true;
    // 넣기 전에 본의 지금 자세를 Initial로 되돌린다. 거짓이면 넣지 않은 본은 앞의 결과에서
    // 이어진다.
    bool resetsToInitial = true;
};

} // namespace rocks
