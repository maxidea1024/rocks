#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/PlacedNetActors.h>

namespace rocks {

// 원형에 자리가 없는 루트 Actor다. override가 더한 것이다.
inline constexpr uint32 NoPrefabRoot = NumericLimits<uint32>::Max();

// 편입하는 Actor의 component 가운데 원형을 따라 번호를 매긴 것 하나다(PrefabAdoption::parts).
struct PrefabAdoptPart {
    // 배치 번호다(World::GetPlacedIndex). 1부터다.
    uint16 placedIndex = 0;
    // 원형에는 있지만 만들지 않았으면 null이다.
    ObjectHandle component;
};

// 편입하는 Actor 하나의 원형 자리다(PrefabAdoption::actors).
struct PrefabAdoptActor {
    // 원형의 루트 Actor 가운데 몇 번째인지다.
    uint32 root = NoPrefabRoot;
    // 가장 큰 배치 번호다. uint16에 담지 못한 것도 센다.
    uint32 componentCount = 0;
    // parts에서 이 Actor가 차지하는 수다.
    uint32 partCount = 0;
};

// SpawnPrefab 한 번이 만든 것의 출처와 배치 번호다(ActorAdoptOptions::prefabParts). 편입하는 Actor
// 전부가 한 인스턴스다. World는 배치 번호를 받은 대로 적고, 목록에 없는 component는 0으로 둔다.
struct PrefabAdoption {
    AssetId prefab{};
    // 원형의 구조 해시다(PrefabArchetype::NetLayout).
    uint32 layout = 0;
    // 원형의 루트 Actor 수다. 이번에 만드는 것의 수가 아니다.
    uint32 rootCount = 0;
    Guid instance;
    // Entity ID를 한 번 더 유도한 레벨 인스턴스 Guid다. 없으면 비어 있다.
    Guid levelInstance;
    // SpawnPrefabParams::entityFrame을 받았다. instance만으로 Entity ID를 다시 구할 수 없다.
    bool customFrame = false;
    // override가 다른 prefab을 더해, 원형이 prefab 에셋의 것과 다르다. layout은 더한 뒤의 것이다.
    bool layered = false;
    // SpawnPrefabParams::overrides를 받았다.
    bool overridden = false;
    // 편입하는 Actor와 순서와 수가 같다.
    Span<const PrefabAdoptActor> actors;
    // Actor 순서로 잇고, 한 Actor 안에서는 배치 번호가 커진다.
    Span<const PrefabAdoptPart> parts;
    // 원형에는 있지만 이 인스턴스에서 지운 루트 Actor의 번호다. 커지는 순서다. 따로 만들려고 뺀
    // 것은 넣지 않는다.
    Span<const uint32> removedRoots;
};

// SpawnPrefab 한 번이 만든 인스턴스다(PrefabActorOrigin::instance).
struct PrefabInstanceOrigin {
    explicit PrefabInstanceOrigin(Allocator& allocator) noexcept
        : actors(allocator), removedRoots(allocator) {
    }

    AssetId prefab{};
    // 만들 때의 구조 해시다. 그 뒤에 prefab을 다시 구워도 바뀌지 않는다.
    uint32 layout = 0;
    uint32 rootCount = 0;
    Guid instance;
    Guid levelInstance;
    // PrefabAdoption의 같은 이름이다.
    bool customFrame = false;
    bool layered = false;
    bool overridden = false;
    // 스스로 복제하는 Actor를 등록한 적이 있다(World::NotePrefabReplicated).
    bool replicated = false;
    // 함께 만든 Actor다. 없어진 것은 null이고 자리는 남는다.
    Array<ObjectHandle> actors;
    // 만들 때 override가 지운 루트 Actor의 번호다. 만든 뒤에 없앤 것은 넣지 않는다.
    Array<uint32> removedRoots;
};

// prefab으로 만든 Actor 하나의 출처다(World::FindPrefabOrigin).
struct PrefabActorOrigin {
    explicit PrefabActorOrigin(Allocator& allocator) noexcept : removed(allocator) {
    }

    // 이 Actor가 있는 동안 유효하다.
    const PrefabInstanceOrigin* instance = nullptr;
    // 원형의 루트 Actor 가운데 몇 번째인지다. override가 더한 것이면 NoPrefabRoot다.
    uint32 root = NoPrefabRoot;
    // PrefabAdoptActor::componentCount다.
    uint32 componentCount = 0;
    // 복제를 끄고 ActorReplication::createOnClients를 켠 채 만들었고, 그 뒤로 복제를 켠 적이 없다.
    // 복제가 World::EndPrefabCompanion으로 끄기도 한다.
    bool companion = false;
    // 원형에는 있지만 만들지 않은 component의 배치 번호다. 커지는 순서다.
    Array<uint16> removed;
};

namespace detail {

// World가 prefab Actor마다 갖는 것이다. 재생성은 이것을 통째로 새 Actor에 옮긴다.
struct PrefabActorRecord {
    explicit PrefabActorRecord(Allocator& allocator) noexcept
        : origin(allocator), parts(allocator) {
    }

    PrefabActorOrigin origin;
    // 출처를 적지 않는 World면 null이다.
    SharedPtr<PrefabInstanceOrigin> instance;
    // instance->actors에서의 자리다.
    uint32 position = 0;
    // World::SavedNetParts다.
    Array<PlacedNetPart> parts;
};

} // namespace detail

} // namespace rocks
