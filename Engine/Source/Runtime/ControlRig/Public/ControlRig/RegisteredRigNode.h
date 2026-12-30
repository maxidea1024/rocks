#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeType.h>
#include <Core/Lifetime/ModuleLease.h>

namespace rocks {

// 등록된 노드 종류 하나다. 프로그램이 이것을 복사해 쥐면 노드의 모듈이 내려가지 않는다.
struct RegisteredRigNode {
    uint64 id = 0;
    RigNodeType type;
    ModuleLease lease;
};

} // namespace rocks
