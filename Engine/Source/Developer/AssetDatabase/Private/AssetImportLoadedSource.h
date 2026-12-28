#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks {

namespace asset_database_detail {

// 읽은 원본 하나다.
struct LoadedSource {
    explicit LoadedSource(Allocator& allocator) noexcept
        : role(allocator), path(allocator), location(allocator), bytes(allocator) {
    }

    LoadedSource(LoadedSource&&) noexcept = default;
    LoadedSource& operator=(LoadedSource&&) noexcept = default;

    String role;
    String path;
    AssetSourceLocation location;
    Array<uint8> bytes;
    ContentHash digest{};
    // 원본의 byte 수다(하나씩 읽는 임포터에서는 bytes를 쥐지 않는다).
    uint64 size = 0;
    int32 number = NoImportSourceNumber;
    // digest·size를 정했는지다(읽은 적이 있다).
    bool wasRead = false;
};

} // namespace asset_database_detail

} // namespace rocks
