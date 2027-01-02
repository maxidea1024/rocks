#pragma once

#include <Core/Hash/TypeHash.h>
#include <NetReplication/NetObjectReference.h>

namespace rocks::net {

// 조종하는 묶음의 구성원이 스텝에서 쓰는 난수의 씨앗이다. 두 쪽이 같은 번호를 쥐므로 같다.
constexpr uint64 NetControlSeed(const NetObjectReference& object) noexcept {
    return HashCombine(MixHash(object.object.value), object.part);
}

} // namespace rocks::net
