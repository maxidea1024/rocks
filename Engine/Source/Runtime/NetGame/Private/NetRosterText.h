#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetWorldReceiver;
class NetServerReplication;

// 레벨에 놓인 Actor의 명단을 글로 쓴다(Docs/Design/GameNetworking 6.57절). 서버와 클라이언트의
// 글을 견주면 다른 Actor를 찾는다. 읽기만 하고 게임 코드를 부르지 않는다.

// 줄 끝에 번호를 적을 때 묻는 곳이다. 둘 다 null이면 적지 않는다.
struct NetRosterNumbers {
    const NetServerReplication* server = nullptr;
    const NetWorldReceiver* client = nullptr;
};

// level의 명단이다. 명단의 차례대로 Actor마다 한 줄이고, 그 아래에 복제하는 component가 한 줄씩
// 온다. 오류: out의 것.
Result<void> DescribeNetRoster(World& world, ObjectHandle level, const NetRosterNumbers& numbers,
                               StringBuilderBase& out) noexcept;

// 명단이 있는 모든 레벨의 명단이다. 번호는 적지 않는다.
ROCKS_NETGAME_API Result<void> DescribeNetRosters(World& world, StringBuilderBase& out) noexcept;

// 명단이 있는 레벨 가운데 이름이나 key가 text인 것을 찾는다. 이름은 ASCII 대소문자를 가리지
// 않는다. 오류: OutOfMemory.
Result<void> FindNetLevels(World& world, StringView text, Array<ObjectHandle>& levels) noexcept;

// key가 같은 레벨이다. 없으면 null이다.
ObjectHandle FindNetLevel(World& world, const Guid& key) noexcept;

// 표시 이름이다. 없거나 빌릴 수 없으면 비어 있다. 오류: OutOfMemory.
Result<void> ReadActorLabel(World& world, ObjectHandle actor, String& label) noexcept;

// 명단이 있는 모든 레벨에서, 모르는 타입이라 건너뛴 객체의 수다.
uint32 CountSkippedObjects(World& world) noexcept;

} // namespace rocks::net
