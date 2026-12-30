#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

class CollisionQuery;
class ControlRigBones;
class RigAttributeAccess;
class RigConnections;
class RigConnectorCandidates;
class RigDebugOutput;

// 이벤트를 한 번 실행할 때 밖에서 주는 것이다(Docs/Design/ControlRig 4.1절).
struct RigExecuteInput {
    // 이번 실행이 나아가는 시간(초)이다. 0 이상이고 유한해야 한다.
    double deltaSeconds = 0.0;
    // World의 시간(초)이다. World가 멈추면 함께 멈춘다. 유한해야 한다. 되풀이해 만든 결과가 같도록
    // 벽시계를 쓰지 않는다.
    double worldSeconds = 0.0;
    // rig의 원점이 World의 어디인지다. 대개 컴포넌트의 변환이다. 유한하고 회전의 길이가 1이어야
    // 한다.
    Transform3d rigToWorld;
    // 밖에서 부른 실행 하나가 돌 수 있는 명령의 수다. 앞뒤 이벤트와 모듈이 나눠 쓴다. 넘으면 실행을
    // 멈춘다. 잘못 만든 큰 반복이 게임을 멈추지 않게 한다. 이벤트와 반복의 차례마다 그 구간의
    // 길이를 센다.
    uint64 maxInstructions = 1000000;
    // 디버그 노드가 그리는 곳이다. nullptr이면 디버그 노드는 아무 일도 하지 않는다.
    RigDebugOutput* debug = nullptr;
    // rig를 쓰는 메시의 뼈대다. 만들기의 Import Bones가 읽는다. ControlRigInstance가 채운다.
    const ControlRigBones* bones = nullptr;
    // World의 충돌을 묻는 상대다(17장). nullptr이면 충돌을 묻는 노드는 닿지 않았다고 답한다. 부르는
    // 동안만 쓴다.
    const CollisionQuery* collision = nullptr;
    // pose의 애니메이션 속성이다(17.7절). nullptr이면 속성의 노드는 없다고 답하고 쓰지 않는다.
    // bones와 같은 메시의 것이어야 한다. 부르는 동안만 쓴다.
    RigAttributeAccess* attributes = nullptr;
    // 조립 rig의 모듈을 도는 것이면 그 모듈의 번호다(RigHierarchy의 모듈, 18.7절). 아니면
    // RigHierarchy::NoModule이다. ControlRigInstance가 채운다.
    uint32 module = RigHierarchy::NoModule;
    // module의 커넥터가 이은 것이다. 커넥터가 없는 rig면 nullptr이다. 부르는 동안만 쓴다.
    const RigConnections* connections = nullptr;
    // Connect에서 고를 후보다(18.8절). 다른 이벤트에서는 nullptr이다. ControlRigInstance::Connect가
    // 채운다.
    RigConnectorCandidates* candidates = nullptr;
    // 편집기에서 끌고 있는 컨트롤들의 전체 이름이다. 조립 rig에서 Interaction은 이 컨트롤을 가진
    // 모듈만 돈다. 다른 이벤트와 보통 rig는 보지 않는다. 부르는 동안만 쓴다.
    Span<const Name> draggedControls;
};

} // namespace rocks
