#pragma once

#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// PoseSkeleton 소켓 표의 한 항목이다(Docs/Design/AnimationRuntime 3.3절 8 — 메시 소켓, 이어서
// 메시에 없는 스켈레톤 소켓).
struct PoseSocket {
    Name name;
    // 붙은 본 번호(PoseSkeleton 본 — 가상 본 가능)다. 본이 없으면 −1이다.
    int32 bone = -1;
    // 본 기준 변환이다(UE USkeletalMeshSocket::GetSocketLocalTransform).
    Transform3f local;
    // 참이면 그 본을 늘 애니메이션한다(평가 목록), 거짓이면 component 변환만 채운다.
    bool forceAlwaysAnimated = true;
};

} // namespace rocks
