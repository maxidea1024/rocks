#pragma once

#include "AssetBrowserFolder.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 자산 보기 정렬 열이다(22.5절 ST8a4 4 — 목록 보기 열 머리 Name·Type·Path, UE SAssetView 열).
enum class AssetBrowserSortColumn : uint8 {
    Name,
    Type,
    Path
};

// 자산 보기 방식이다(UE EAssetViewType Tile·List).
enum class AssetBrowserViewMode : uint8 {
    Tiles,
    List
};

// 자산 보기 목록을 모으는 조건이다(모델 Collect — 22.5절 ST8a4 4). 문자열 view는 Collect 호출
// 동안만 빌린다.
struct AssetBrowserQuery {
    // 지금 폴더 번호다(AssetBrowserNoFolder면 가상 뿌리 All).
    uint32 folder = AssetBrowserNoFolder;
    // 이름 부분 일치(ASCII 대소문자 무시)다. 비면 검색하지 않는다.
    StringView search{};
    // 켜진 형식 이름이다(OR — 비면 거르지 않는다).
    Span<const StringView> types{};
    // 허용 형식 칸 번호다(OR — 비면 거르지 않는다, 에셋 선택기 허용 타입 — 33.13절 3).
    Span<const uint32> typeCells{};
    // 참이면 검색이 없어도 폴더 아래 에셋 전부를 폴더 카드 없이 모은다(에셋 선택기).
    bool flat = false;
    // 엔진 소유 마운트(`/Engine`·엔진 플러그인)를 보이는지다(Show Engine Content).
    bool showEngine = true;
    // 플러그인 마운트를 보이는지다(Show Plugin Content — 엔진 플러그인은 둘 다 켜야 보인다).
    bool showPlugins = true;
    AssetBrowserSortColumn sort = AssetBrowserSortColumn::Name;
    bool ascending = true;
};

} // namespace rocks::editor
