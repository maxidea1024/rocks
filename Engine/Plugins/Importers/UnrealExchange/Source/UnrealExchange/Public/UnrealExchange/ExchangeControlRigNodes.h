#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 적어 두는 옮기지 못한 노드 종류의 최대 수다.
inline constexpr usize ExchangeControlRigMaxMissingTypes = 64;

// Control Rig의 그래프를 얼마나 옮겼는지다(Docs/Design/UnrealExchange 28.5절). 이벤트와 함수에 든
// 노드만 센다. 주석, 재경유, 함수의 경계, 접은 노드는 세지 않는다. 자세와 상관없어 건너뛴 노드는
// 옮긴 것이다.
struct ExchangeControlRigNodes {
    explicit ExchangeControlRigNodes(Allocator& allocator) noexcept : missingTypes(allocator) {
    }

    uint32 count = 0;
    uint32 convertedCount = 0;
    // 이벤트에서 닿는 노드를 옮기지 못해 이벤트를 끊었다. rig는 입력 자세를 그대로 낸다.
    bool isDisabled = false;
    // 옮기지 못한 UE 노드의 타입이다. 종류마다 하나이고 문서를 가리킨다. 부르는 함수가 없어서 빠진
    // 노드의 것은 없다.
    Array<StringView> missingTypes;
};

} // namespace rocks
