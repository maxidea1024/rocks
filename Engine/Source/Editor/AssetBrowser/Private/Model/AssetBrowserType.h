#pragma once

#include "AssetTypeIcons.h"

#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 형식을 풀지 못했을 때 보이는 이름이다(형식 필터의 한 묶음 — 22.5절 ST8a4 5).
inline constexpr StringView UnknownAssetTypeName = "Unknown";

// Asset Browser 형식 칸 하나다(22.5절 ST8a4 5): 대표 타입 id를 형식 등록부에서 푼 도구 이름과
// 아이콘이다. 모델이 타입 id마다 한 번 만들고(캐시) Rebuild 사이에도 쥔다.
struct AssetBrowserType {
    explicit AssetBrowserType(Allocator& allocator) noexcept : name(allocator) {
    }

    TypeId id{};
    // 도구 이름(없으면 C++ 이름, 못 풀면 UnknownAssetTypeName)이다.
    String name;
    const AssetTypeIcon* icon = &UnknownAssetTypeIcon;
    // 지금 색인에서 이 형식인 에셋 수다(Rebuild마다 다시 센다 — Filters 메뉴가 0인 형식을 뺀다).
    uint32 count = 0;
};

} // namespace rocks::editor
