#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetReplication/NetLevelPlace.h>
#include <NetReplication/NetServerReplication.h>
#include <World/PlacedNetActors.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetReplicatedTypes;

// 레벨에 놓인 Actor의 구성을 두 쪽이 같은 방법으로 읽는다(Docs/Design/GameNetworking 6.50절).
// 클래스가 아니라 저장된 것을 따른다.

// 상대에게 알리는 레벨이다. 두 쪽이 같은 방법으로 읽는다.
struct NetLevelFacts {
    Guid key{};
    uint64 rosterHash = 0;
    // 인스턴스로 올린 레벨이면 place가 그 자리다.
    bool placed = false;
    // 모든 연결이 올리는 월드의 주 Level이다(World::MainLevel).
    bool persistent = false;
    NetLevelPlace place{};
};

// AdoptionFinished 뒤에 부른다.
ROCKS_NETGAME_API NetLevelFacts ReadNetLevel(const World& world, ObjectHandle level) noexcept;

// 명단의 차례와 구성의 해시다. AdoptionFinished 뒤에 부른다. 두 쪽의 레벨 내용이 같으면 같다.
ROCKS_NETGAME_API uint64 HashNetRoster(const World& world, ObjectHandle level) noexcept;

// 실행 중에 복제를 켠 actor의 구성이다. type은 actor의 타입이다.
uint64 HashNetPlacedParts(const World& world, ObjectHandle actor, TypeId type) noexcept;

// saved(World::SavedNetParts)의 기본 부분이다. prefab으로 만든 것도 이것으로 읽는다. 맨 앞은
// NetTransform의 자리이고 객체는 부르는 쪽이 채운다. 나머지는 자기 복제 필드가 있는 저장된
// component이고 배치 번호 순이다. 이미 없앤 것은 객체가 null이다. actor는 지금의 Actor다. 없으면
// 모두 null이다. 오류: OutOfMemory.
Result<void> ReadNetPlacedParts(World& world, const NetReplicatedTypes& types, ObjectHandle actor,
                                Span<const PlacedNetPart> saved,
                                Array<NetBasePart>& parts) noexcept;

// 자리 번호를 줄 수 없는 component가 있는지다. 참이면 actor를 복제할 수 없다.
bool HasTooManyPlacedParts(World& world, ObjectHandle actor) noexcept;

} // namespace rocks::net
