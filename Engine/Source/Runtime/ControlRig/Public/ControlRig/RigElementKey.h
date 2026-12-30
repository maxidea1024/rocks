#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKind.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/Name.h>

namespace rocks {

// rig 요소의 이름이다. 종류가 다르면 같은 이름을 함께 쓸 수 있다: 본 hand_r과 컨트롤 hand_r은 다른
// 요소다(UE FRigElementKey).
struct RigElementKey {
    RigElementKind kind = RigElementKind::Bone;
    Name name;

    friend bool operator==(const RigElementKey&, const RigElementKey&) noexcept = default;
};

template <>
struct Hash<RigElementKey> {
    uint64 operator()(const RigElementKey& key) const noexcept {
        return HashCombine(Hash<Name>{}(key.name), static_cast<uint64>(key.kind));
    }
};

} // namespace rocks
