#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <World/WorldTypes.h>

// 저장된 World 상태의 메모리 표현이다(Docs/Design/SaveGame.ko.md 7.2절).
namespace rocks::world_save {

// 객체 하나의 달라진 저장 필드다.
struct SavedObject {
    explicit SavedObject(Allocator& allocator) noexcept
        : path(allocator), record(allocator), applied(allocator) {
    }

    bool Matches(StringView otherPath, TypeId otherType) const noexcept {
        return type == otherType && path.View() == otherPath;
    }

    // Actor에서부터의 이름 경로다. Actor 자신이면 비어 있다.
    String path;
    TypeId type;
    Array<uint8> record;
    // 레벨이 마지막으로 올라올 때 객체에 실제로 쓴 필드다. 저장하지 않는다.
    Array<Guid> applied;
};

// Actor 하나의 상태다. 담을 것이 있는 Actor만 있다.
struct SavedActor {
    explicit SavedActor(Allocator& allocator) noexcept : objects(allocator) {
    }

    bool IsEmpty() const noexcept {
        return !hasRoot && objects.IsEmpty();
    }

    const SavedObject* Find(StringView path, TypeId type) const noexcept {
        for (const SavedObject& object : objects) {
            if (object.Matches(path, type)) {
                return &object;
            }
        }

        return nullptr;
    }

    // 부모 없는 루트의 World 위치다.
    bool hasRoot = false;
    Transform rootWorld;
    Array<SavedObject> objects;
};

// World를 다시 열어도 같은 레벨을 가리키는 값이다. 영구 레벨이면 기본값 그대로다.
struct SavedLevelKey {
    // 레벨 인스턴스의 Guid다. 인스턴스가 아니면 비어 있다.
    Guid instance;
    AssetId asset;
    // 월드 스트리밍 셀의 번호다. 맵을 다시 쿠킹하면 바뀔 수 있다.
    int32 cell = NoStreamingCell;

    friend bool operator==(const SavedLevelKey&, const SavedLevelKey&) noexcept = default;
};

// 게임이 만든 것의 종류다. 값은 저장 형식의 일부다.
enum class SavedSpawnKind : uint8 {
    Class = 1,
    Prefab = 2
};

// 게임이 만든 Actor(Class)나 prefab 인스턴스(Prefab) 하나다.
struct SavedSpawn {
    explicit SavedSpawn(Allocator& allocator) noexcept : removed(allocator), actors(allocator) {
    }

    SavedLevelKey level;
    SavedSpawnKind kind = SavedSpawnKind::Class;
    // Actor 클래스의 ID이거나 prefab 에셋의 ID다.
    Guid source;
    // Entity ID이거나 인스턴스 Guid다. 같은 값으로 다시 만들면 모든 Entity ID가 같다.
    Guid id;
    // 인스턴스 원점이다. Prefab에만 있다.
    Transform transform;
    // 인스턴스에서 게임이 지운 Actor의 Entity ID다. Prefab에만 있다.
    Array<Guid> removed;
    // 살아 있던 Actor의 상태다. Entity ID가 열쇠다.
    HashMap<Guid, SavedActor> actors;
    // 레벨이 다시 올라올 때까지 prefab을 상주시킨다. 저장하지 않는다.
    AssetLease lease;
    // 이번에 레벨이 올라왔을 때 만들지 못했다. 저장하지 않는다.
    bool failed = false;
};

struct SavedWorld {
    explicit SavedWorld(Allocator& allocator) noexcept
        : actors(allocator), removed(allocator), spawned(allocator) {
    }

    // 레벨이 준 Actor의 상태다. World 안 Entity ID가 열쇠다.
    HashMap<Guid, SavedActor> actors;
    // 게임이 파괴한 레벨의 Actor다. 값은 클라이언트에도 알릴 것이었는지다
    // (World::TellsClientsOfDestroy).
    HashMap<Guid, bool> removed;
    // 지금 World에 없는, 게임이 만들었던 것이다. 레벨이 올라오면 다시 만들고 여기서 뺀다.
    Array<SavedSpawn> spawned;
};

} // namespace rocks::world_save
