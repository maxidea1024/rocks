#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 조립 rig에 끼울 수 있는지 미리 본 프로젝트의 rig 하나다(Docs/Design/UnrealExchange 28.12절).
// 덤프가 아니라 지금 프로젝트에 있는 에셋의 것이다.
struct ExchangeControlRigModuleRig {
    explicit ExchangeControlRigModuleRig(Allocator& allocator) noexcept
        : lateConnectors(allocator) {
    }

    AssetId id;
    // 거짓이면 열 수 없거나 모듈 rig가 아니거나 계층에 잘못이 있다.
    bool isUsable = false;
    // 가장 긴 요소나 변수의 이름의 bytes다.
    usize longestName = 0;
    // 만들고 난 뒤에 잇는 커넥터다(ControlRigConnector::isAfterConstruction).
    Array<Name> lateConnectors;
};

} // namespace rocks
