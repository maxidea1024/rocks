#pragma once

#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigNodeRegistry.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 조립 rig의 모듈을 고치는 함수들이 함께 받는 것이다(Docs/Design/ControlRig 18.8·18.10절). 모두
// 부르는 동안 살아 있어야 한다.
struct ControlRigModuleEditContext {
    // 조립 rig와 모듈 rig들이 있는 Registry다.
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    // rig의 Name을 발급한 pool이다.
    NamePool& names;
    // 모듈 rig의 프로그램이 쓰는 노드들이다.
    const RigNodeRegistry& nodes = EngineRigNodes();
    // rig를 보이는 메시의 뼈대다. Import Bones로 본을 만드는 rig면 그 본에도 이을 수 있다. 없어도
    // 된다.
    SharedPtr<const ControlRigBones> bones;
};

} // namespace rocks
