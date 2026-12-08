#pragma once

#include <Core/Text/String.h>

namespace rocks::editor {

// Asset Browser 목록의 에셋 하나다(Docs/Design/RocksStrata 22.5절 — 고른 폴더 바로 아래). 색인 항목
// 포인터를 프레임 너머로 쥐지 않으려고 표시에 쓰는 값을 복사해 둔다.
struct AssetBrowserItem {
    explicit AssetBrowserItem(Allocator& allocator) noexcept : path(allocator) {
    }

    // 논리 경로("/Engine/Materials/M_DefaultSurface")다.
    String path;
    // 표시 이름 byte 범위(path 안 마지막 구성 요소)의 시작이다.
    usize nameOffset = 0;

    StringView Name() const noexcept {
        return path.View().SliceBytes(nameOffset, path.ByteCount() - nameOffset);
    }
};

} // namespace rocks::editor
