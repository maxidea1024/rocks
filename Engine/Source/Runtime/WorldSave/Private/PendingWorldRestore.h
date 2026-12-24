#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>

namespace rocks::world_save {

// Restore가 맡아 둔 저장이다. 처음 여는 World가 가져간다.
struct PendingWorldRestore {
    // 맵 하나의 상태다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : bytes(allocator) {
        }

        // 주 레벨의 에셋 ID다.
        Guid level;
        Array<uint8> bytes;
    };

    explicit PendingWorldRestore(Allocator& allocator) noexcept
        : entries(allocator), prefabs(allocator) {
    }

    const Entry* Find(const Guid& level) const noexcept {
        for (const Entry& entry : entries) {
            if (entry.level == level) {
                return &entry;
            }
        }

        return nullptr;
    }

    Array<Entry> entries;
    // 게임이 만들었던 prefab이다. World가 넘겨받을 때까지 상주시킨다.
    Array<AssetLease> prefabs;
};

} // namespace rocks::world_save
