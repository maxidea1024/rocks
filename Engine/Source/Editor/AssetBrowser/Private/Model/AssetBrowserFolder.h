#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 폴더 번호가 없음을 뜻한다(뿌리의 부모·고른 폴더 없음).
inline constexpr uint32 AssetBrowserNoFolder = ~uint32{0};

// Asset Browser 폴더 트리의 폴더 하나다(Docs/Design/RocksStrata 22.5절): 마운트 뿌리 또는 에셋이
// 있는 논리 디렉터리다. 번호는 모델 Rebuild 사이에서만 유효하다(다시 만들면 경로로 다시 찾는다).
struct AssetBrowserFolder {
    explicit AssetBrowserFolder(Allocator& allocator) noexcept
        : path(allocator), key(allocator), children(allocator) {
    }

    // 논리 경로("/Game/Props")다.
    String path;
    // 비교 키("game/props" — LogicalPath::Key 꼴)다.
    String key;
    // 표시 이름 byte 범위(path 안 마지막 구성 요소)의 시작이다.
    usize nameOffset = 0;
    uint32 parent = AssetBrowserNoFolder;
    // 자식 폴더 번호다(비교 키 byte 순).
    Array<uint32> children;

    StringView Name() const noexcept {
        return path.View().SliceBytes(nameOffset, path.ByteCount() - nameOffset);
    }
};

} // namespace rocks::editor
