#pragma once

#include "ControlRigModuleDraft.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRigTools/ControlRigConnectorTargets.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 모듈 rig의 커넥터에서 명령이 보는 것이다.
struct ControlRigConnectorInfo {
    // ControlRig::connectors의 번호다.
    uint32 index = 0;
    Name name;
    bool isPrimary = false;
    bool isArray = false;
};

// module(초안의 번호)의 모듈 rig에서 connector를 찾는다. 이름이 비어 있으면 기본 커넥터다. 오류:
// NotFound(커넥터가 없거나 rig를 찾지 못했다), OutOfMemory.
Result<ControlRigConnectorInfo> FindRigConnector(const ControlRigModuleDraft& draft, uint32 module,
                                                 Name connector) noexcept;

// 초안의 rig를 만들 준비를 한다. dataModule은 module의 도는 차례의 번호다. module이 None이면
// 보지 않는다. 오류: NotReady(컴파일하지 않은 rig가 있거나 목록에 오류가 있다), OutOfMemory.
Result<void> BindDraft(const ControlRigModuleDraft& draft, uint32 module,
                       ControlRigInstance& instance, uint32& dataModule) noexcept;

// FindControlRigConnectorTargets와 같고 초안을 본다. connector는 모듈 rig의 커넥터의 번호다.
Result<void> SearchConnectorTargets(const ControlRigModuleDraft& draft, uint32 module,
                                    uint32 connector, ControlRigConnectorTargets& out) noexcept;

// 바탕의 요소에 이은 기본 커넥터가 지금의 차례에서 이어지는지다. 뒤에 도는 모듈이 Import Bones로
// 만드는 본이면 거짓이다. connector는 모듈 rig의 커넥터의 번호다. 오류: NotReady, NotFound,
// CapacityExceeded, OutOfMemory.
Result<bool> AreTargetsBuilt(const ControlRigModuleDraft& draft, uint32 module,
                             uint32 connector) noexcept;

// 기본 커넥터를 이은 모듈의 나머지 커넥터를 저절로 잇고 바꾼 것을 알린다(18.8절). 이미 이은 것은
// DropInvalidTargets처럼 지킨다. 기본 커넥터를 잇지 않았으면 아무 일도 하지 않는다. 오류는
// SearchConnectorTargets와 같다.
Result<void> ConnectAutomatically(ControlRigModuleDraft& draft, uint32 module,
                                  ControlRigModuleDraft::Changes& changes) noexcept;

// 모듈이 이은 것 가운데 후보가 아닌 것을 끊는다. 지금 만들어지지 않는 요소에 이은 것은 되는지 알 수
// 없으므로 둔다. 기본 커넥터가 그러면 모두 끊는다(Detach). 오류는
// SearchConnectorTargets와 같다.
Result<void> DropInvalidTargets(ControlRigModuleDraft& draft, uint32 module,
                                ControlRigModuleDraft::Changes& changes) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
