#pragma once

#include "NetPlacementSource.h"

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

// FindNetPlace가 위로 가며 묻는 것이다.
class NetPlaceRules {
public:
    // at을 받는 쪽에 가리키는 법이다. found가 거짓이면 더 위로 간다. link는 at에 바로 붙은 것이다.
    virtual NetAttachment NameOf(ObjectHandle at, ObjectHandle link) noexcept = 0;
    // link가 붙은 socket의 이름을 정한다. 보낼 수 없으면 거짓이고 더 위로 간다. 오류: OutOfMemory.
    virtual Result<bool> FindSocket(ObjectHandle link, Name& socket) noexcept = 0;

protected:
    ~NetPlaceRules() = default;
};

// 받는 쪽도 아는 것 가운데 가장 가까운 조상과, 거기서 본 자리다.
struct NetFoundPlace {
    // found가 거짓이면 아래는 뜻이 없다. 월드 값으로 보낸다.
    NetAttachment attachment{};
    ObjectHandle at{};
    // at에 바로 붙은 것이다. 찾기 시작한 component가 아니면 사이에 받는 쪽이 모르는 것이 있다.
    ObjectHandle link{};
    Name socket{};
    // at의 socket에서 본 자리다.
    Transform place{};
};

// component에서 부모 쪽으로 가며 붙을 곳을 찾는다(Docs/Design/GameNetworking 6.35절). own은
// component의 지금 값이다. 오류: 사이의 component를 읽지 못한 오류, OutOfMemory.
Result<NetFoundPlace> FindNetPlace(World& world, ObjectHandle component,
                                   const NetComponentValues& own, NetPlaceRules& rules) noexcept;

} // namespace rocks::net
