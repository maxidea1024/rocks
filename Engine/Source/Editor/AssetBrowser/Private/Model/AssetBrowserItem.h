#pragma once

#include "AssetBrowserFolder.h"

#include <Base/NumericLimits.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 번호가 없음을 뜻한다(모델 FindItemByKey).
inline constexpr uint32 AssetBrowserNoItem = NumericLimits<uint32>::Max();

// Asset Browser 에셋 하나다(Docs/Design/RocksStrata 22.5절 ST8a4 4 — 색인 항목 하나). 색인 항목
// 포인터를 프레임 너머로 쥐지 않으려고 표시에 쓰는 값을 복사해 둔다. 번호(모델 ItemAt)는 Rebuild
// 사이에서만 유효하고, 키(viewKey)는 다시 만들어도 같은 에셋이면 같다.
struct AssetBrowserItem {
    explicit AssetBrowserItem(Allocator& allocator) noexcept : path(allocator), key(allocator) {
    }

    // 색인의 에셋 id다(이름 짓기 중인 임시 항목은 null).
    AssetId id{};
    // 논리 경로("/Engine/Materials/M_DefaultSurface")와 비교
    // 키("engine/materials/m_defaultsurface")다.
    String path;
    String key;
    // 표시 이름 byte 범위(path 안 마지막 구성 요소)의 시작이다.
    usize nameOffset = 0;
    // 들어 있는 폴더 번호다.
    uint32 folder = AssetBrowserNoFolder;
    // 형식 칸 번호다(모델 Type — 캐시라 Rebuild 사이에도 유지된다).
    uint32 type = 0;
    // 목록 부품 키다(비교 키 해시에 에셋 종류 값을 섞음 + 충돌 순번 — 폴더 키 공간과 겹치지
    // 않는다, 22.5절 4).
    uint64 viewKey = 0;
    // 이름 짓기 중인 새 에셋 임시 항목인지다(33.12절 5 — 색인에 없다, 형식 칸 수에 넣지 않는다).
    bool pending = false;

    StringView Name() const noexcept {
        return path.View().SliceBytes(nameOffset, path.ByteCount() - nameOffset);
    }
};

} // namespace rocks::editor
