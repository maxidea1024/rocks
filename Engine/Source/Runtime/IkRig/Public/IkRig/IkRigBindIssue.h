#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <IkRig/IkBindIssue.h>

namespace rocks {

// rig를 메시에 연결하면서 쓰지 못하게 된 것 하나다(Docs/Design/IkRig 5.1절).
struct IkRigBindIssue {
    // 솔버가 아니라 목표의 까닭이다.
    static constexpr uint32 NoSolver = NumericLimits<uint32>::Max();

    IkBindIssue issue = IkBindIssue::None;
    // 문제가 된 본이나 목표의 이름이다. 이름이 없는 까닭이면 비어 있다.
    Name name;
    // 에셋의 솔버 목록에서의 번호다.
    uint32 solver = NoSolver;
    // 솔버가 이 메시에서 쉬는지다. 거짓이면 name의 목표나 본 설정만 쓰지 않는다. 솔버마다 까닭은
    // 하나만 남는다.
    bool isResting = false;
};

} // namespace rocks
