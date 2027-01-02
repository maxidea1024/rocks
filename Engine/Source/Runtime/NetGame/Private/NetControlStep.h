#pragma once

#include <Base/NumericLimits.h>
#include <Core/Hash/TypeHash.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetSchemaTable.h>

namespace rocks::net {

// 구성에 싣는 입력 타입의 번호다(NetControlMember::input). 표에 없는 타입이면 NotFound다.
inline uint32 NetControlInput(const NetSchemaTable& schemas, TypeId type) noexcept {
    if (type == TypeId{}) {
        return 0;
    }

    const uint32 number = schemas.FindInputNumber(type);
    return number < NumericLimits<uint16>::Max() ? number + 1 : NetSchemaTable::NotFound;
}

// 조종하는 묶음의 구성원이 스텝에서 쓰는 난수의 씨앗이다. 두 쪽이 같은 번호를 쥐므로 같다.
constexpr uint64 NetControlSeed(const NetObjectReference& object) noexcept {
    return HashCombine(MixHash(object.object.value), object.part);
}

} // namespace rocks::net
