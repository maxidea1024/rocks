#pragma once

#include "NetPlacedValues.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/TypeSchema.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetReplicatedTypes;

// 서버가 저장된 그대로라고 한 Actor가 이쪽에서도 그대로인지 본다(Docs/Design/GameNetworking 6.57절,
// net.debug.warn_client_write). 이쪽의 OnAwake만 값을 바꿨으면 두 쪽이 달라졌는데 아무것도 오지
// 않는다. 번호에 이은 뒤의 쓰기는 NetClientWriteGuard가 찾는다. 이쪽이 그 앞을 맡는다. 게임
// 스레드에서만 쓴다.
//
// 사용 예:
//   check.Keep(actor);             // ActorNoticeKind::Placed
//   check.OnBound(actor, asSaved); // 번호에 이었다
//   check.Forget(actor);           // 없어지거나 서버가 놓았다
class NetUntouchedCheck {
public:
    NetUntouchedCheck(World& world, NetReplicatedTypes& types) noexcept;

    // actor의 지금 값을 담는다. 메모리가 없으면 이 Actor는 보지 않는다.
    void Keep(ObjectHandle actor) noexcept;
    // 서버의 값을 하나도 쓰기 전에 부른다. asSaved(NetPlacedObject)면 담은 값과 견주어 다른 것을
    // 알린다. 담은 값은 여기까지만 쓴다.
    void OnBound(ObjectHandle actor, bool asSaved) noexcept;
    void Forget(ObjectHandle actor) noexcept;

private:
    // 타입의 필드마다 한 번 알린다. 자리와 component는 field가 AnyField다.
    struct Told {
        TypeId type{};
        uint32 field = 0;
        NetTouch touch = NetTouch::None;

        friend bool operator==(const Told&, const Told&) noexcept = default;
    };

    void Report(const NetPlacedChange& change) noexcept;

    World& world_;
    NetReplicatedTypes& types_;
    HashMap<ObjectHandle, UniquePtr<NetPlacedValues>> kept_;
    Array<Told> told_;
};

} // namespace rocks::net
