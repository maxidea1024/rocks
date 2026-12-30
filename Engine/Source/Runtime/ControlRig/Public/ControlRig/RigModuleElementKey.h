#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>
#include <Core/Hash/TypeHash.h>

namespace rocks {

// 조립 rig의 모듈 안에서 요소를 부르는 이름이다(Docs/Design/ControlRig 18.3절). key.name은 모듈의
// 이름을 뗀 짧은 이름이다. 예: 모듈 arm_l의 요소 arm_l/hand면 hand다.
struct RigModuleElementKey {
    // RigHierarchy의 모듈 번호다.
    uint32 module = 0;
    RigElementKey key;

    friend bool operator==(const RigModuleElementKey&,
                           const RigModuleElementKey&) noexcept = default;
};

template <>
struct Hash<RigModuleElementKey> {
    uint64 operator()(const RigModuleElementKey& value) const noexcept {
        return HashCombine(Hash<RigElementKey>{}(value.key), static_cast<uint64>(value.module));
    }
};

} // namespace rocks
