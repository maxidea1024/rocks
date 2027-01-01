#pragma once

#include "AssetBrowserIcons.h"

#include <EditorFramework/Shell/AssetCategory.h>

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 형식을 풀지 못했을 때 쓰는 이름이다(형식 필터의 한 묶음 — 22.5절 ST8a4 5).
inline constexpr StringView UnknownAssetTypeName = "Unknown";

// Asset Browser 형식 칸 하나다(22.5절 ST8a4 5, 33장 STD146–STD149): 대표 타입 id를 형식 등록부에서
// 푼 도구 이름과 종류 등록부에서 찾은 표시 이름·아이콘·색·범주다. 모델이 타입 id마다 한 번 만들고
// (캐시) Rebuild 사이에도 쥔다. 종류 등록부가 바뀌면(Revision) 종류 값만 다시 찾는다.
struct AssetBrowserType {
    explicit AssetBrowserType(Allocator& allocator) noexcept : name(allocator), label(allocator) {
    }

    TypeId id{};
    // 도구 이름(없으면 C++ 이름, 못 풀면 UnknownAssetTypeName)이다. 형식 필터의 키다(언어와
    // 무관).
    String name;
    // 보이는 형식 이름이다(종류 표시 이름, 종류가 없으면 도구 이름, 못 풀면 "Unknown" 현지화 글).
    Text displayName;
    // 형식을 풀지 못한 까닭과 켤 플러그인이다(행의 툴팁 — Docs/Design/BuildTargets 3.15절 BD64).
    // 형식을 풀었거나 어느 플러그인의 것인지 모르면 비어 있다.
    Text unknownReason;
    // displayName을 지금 언어로 푼 글자다(정렬·열 폭 — 보기가 언어가 바뀔 때 다시 푼다).
    String label;
    ui::VectorImageKey icon = UnknownAssetTypeIcon;
    ui::ThemeSlot tint = UnknownAssetTypeTint;
    // AssetCategoryBit의 OR이다(종류가 없으면 Misc — Filters 메뉴 묶음).
    uint32 categories = AssetCategoryBit(AssetCategory::Misc);
    // 종류 등록부에서 종류를 찾았는지다(부모 사슬 포함).
    bool hasKind = false;
    // 지금 색인에서 이 형식인 에셋 수다(Rebuild마다 다시 센다).
    uint32 count = 0;
};

} // namespace rocks::editor
