#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 레벨에 놓인 Actor의 저장된 component 가운데 복제하는 것이다(World::PlacedNetParts —
// Docs/Design/EngineRuntime 44.16절). 자기 복제 필드가 있거나 복제 표지(Component::SetReplicated)를
// 켠 채 저장된 것만 든다.
struct PlacedNetPart {
    // 그 뒤에 없어졌으면 더는 유효하지 않은 handle이다.
    ObjectHandle component;
    TypeId type;
    // World::GetPlacedIndex와 같다. 상한을 넘는 자리면 0이다.
    uint16 placedIndex = 0;
    // 복제 표지가 켜져 있다.
    bool replicated = false;
    // 자기 복제 필드가 있다(World::IsReplicatedClass).
    bool ownFields = false;
    // 배치도 복제한다. 루트의 배치는 Actor가 보내므로 루트면 거짓이다.
    bool replicateTransform = false;
};

// 복제가 켜진 채 레벨에 놓인 Actor 하나다(World::PlacedNetActors). 레벨을 올리며 World에 넣을 때,
// 게임의 hook이 돌기 전에 적는다. 그래서 서버와 클라이언트가 같은 레벨에서 같은 것을 얻는다. 그
// 뒤에 게임이 바꾼 것은 여기에 나타나지 않는다.
struct PlacedNetActor {
    // 없어졌으면 null이다. 자리는 남는다.
    ObjectHandle actor;
    // World::GetEntityId와 같다.
    Guid entity;
    TypeId type;
    // World::PlacedNetParts 안의 구간이다.
    uint32 firstPart = 0;
    uint32 partCount = 0;
    // 복제하지 않는 것까지 저장된 모든 component의 수와, 그 타입을 차례대로 넣은 해시다.
    uint32 componentCount = 0;
    uint64 componentTypes = 0;
    // Actor의 위치를 복제한다(ActorReplication::replicateTransform).
    bool replicateTransform = false;
    // 저장 기록에서 값이나 자리를 되살렸다. 클라이언트가 로드한 것과 다르다.
    bool restored = false;
    // 복제를 남기고 끊은 뒤에 없어졌다. 클라이언트의 것은 남아 있어야 한다.
    bool keptOnClients = false;
};

// 명단이 온전한지다(World::GetLevelRosterState).
struct LevelRosterState {
    // 그 Level의 명단을 적었다(World::SetKeepsPlacedNetActors).
    bool kept = false;
    // 명단에 들지 못한 배치의 수다.
    uint32 failedPlacements = 0;
    // 모르는 타입이라 건너뛴 Actor와 component의 수다. 상대도 같은 것을 건너뛰었으면 명단이
    // 같으므로 온전함을 바꾸지 않는다. 명단이 상대와 다를 때 까닭을 찾는 데 쓴다.
    uint32 skippedObjects = 0;
    // 온전하지 않은 첫 까닭이다. 온전하면 None이다.
    ErrorCode error = ErrorCode::None;

    bool IsComplete() const noexcept {
        return kept && error == ErrorCode::None;
    }
};

// level을 내렸다 다시 올리는 일을 맡는 곳이다(World::AddLevelReloader). 자기가 올린 level이면
// 부탁을 적고 참을 돌려준다. 그 안에서 바로 내리지 않는다. 자기 것이 아니면 거짓이다.
using LevelReloader = bool (*)(void* owner, World& world, ObjectHandle level) noexcept;

} // namespace rocks
