#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>

// Actor 하나의 저장된 상태다(Docs/Design/SaveGame.ko.md 7.2절).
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

} // namespace rocks::world_save
