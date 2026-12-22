#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>

// 저장된 World 상태의 메모리 표현이다(Docs/Design/SaveGame.ko.md 7.2절).
namespace rocks::world_save {

// 객체 하나의 달라진 저장 필드다.
struct SavedObject {
    explicit SavedObject(Allocator& allocator) noexcept : path(allocator), record(allocator) {
    }

    bool Matches(StringView otherPath, TypeId otherType) const noexcept {
        return type == otherType && path.View() == otherPath;
    }

    // Actor에서부터의 이름 경로다. Actor 자신이면 비어 있다.
    String path;
    TypeId type;
    Array<uint8> record;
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

struct SavedWorld {
    explicit SavedWorld(Allocator& allocator) noexcept : actors(allocator), removed(allocator) {
    }

    // World 안 Entity ID가 열쇠다.
    HashMap<Guid, SavedActor> actors;
    // 게임이 파괴한 레벨의 Actor다.
    HashSet<Guid> removed;
};

} // namespace rocks::world_save
