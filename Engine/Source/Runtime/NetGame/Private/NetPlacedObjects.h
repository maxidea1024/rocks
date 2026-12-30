#pragma once

#include <NetReplication/NetPlacedDirectory.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

// World의 레벨에 저장된 Actor와 component의 이름이다(Docs/Design/GameNetworking 6.58절). 서버와
// 클라이언트가 같은 것을 쓴다. 답을 담아 두지 않는다.
class NetPlacedObjects final : public NetPlacedDirectory {
public:
    // world보다 먼저 없앤다.
    explicit NetPlacedObjects(World& world) noexcept;

    // 편입을 끝낸, 명단이 있는 레벨에 저장된 것만 이름이 있다. 파괴를 요청했거나 클라이언트에서
    // 없앤 것은 없다.
    Result<NetPlacedName> Describe(ObjectHandle object) noexcept override;
    Result<NetPlacedLookup> Find(const NetPlacedName& name) noexcept override;
    bool IsEnded(ObjectHandle object) const noexcept override;
    Guid LevelKeyOf(ObjectHandle object) const noexcept override;
    uint64 Revision() const noexcept override;

private:
    // actor가 두 쪽이 함께 갖는 저장된 Actor이고 없어지는 중이 아닌지다.
    bool IsHere(ObjectHandle actor) const noexcept;
    // Actor 자신이나 그 component의 구성이다(NetPlacedName::layout). 그사이 없어졌으면 0이다. 오류:
    // OutOfMemory.
    Result<uint32> LayoutOf(ObjectHandle actor, ObjectHandle object) noexcept;

    World& world_;
};

} // namespace rocks::net
