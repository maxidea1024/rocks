#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigModuleData.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// 조립 rig를 만들 때 모듈 rig의 에셋에 적은 요소를 넣는다(Docs/Design/ControlRig 18.4절).
namespace rocks {

// connector가 이은 요소가 모두 계층에 있는지다. 이은 것이 없으면 거짓이다. 자리가 없는 요소(커브,
// 채널)는 이은 것으로 치지 않는다.
bool IsRigConnected(const RigHierarchy& hierarchy, const RigConnections& connections,
                    Name connector) noexcept;

// module의 요소를 전체 이름으로 out에 더한다. 부모로 적은 커넥터는 connections가 이은 요소가 된다.
// 잇지 않은 선택 커넥터에 딸린 요소는 넣지 않는다. 꼭 이어야 하는 커넥터는 이어져 있고, 전체 이름은
// out에 없어야 한다. 오류: OutOfMemory. 그때는 일부만 들어 있다.
Result<void> AddModuleElements(const ControlRigModuleData& module, uint32 moduleIndex,
                               const RigConnections& connections, RigHierarchy& out) noexcept;

} // namespace rocks
