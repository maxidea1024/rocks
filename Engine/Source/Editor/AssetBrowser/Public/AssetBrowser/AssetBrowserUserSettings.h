#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 자산 보기 방식이다(UE EAssetViewType Tile·Column).
ROCKS_ENUM()
enum class AssetBrowserViewMode : uint8 {
    Tiles ROCKS_ENUMERATOR(DisplayName = "Tiles") = 0,
    List ROCKS_ENUMERATOR(DisplayName = "List") = 1
};

// 타일 썸네일의 크기 단계다(Docs/Design/RocksStrata 52.4절 11 — UE EThumbnailSize). 픽셀 값은
// AssetBrowser 비공개 AssetTileMetrics다.
ROCKS_ENUM()
enum class AssetThumbnailSize : uint8 {
    // 이름과 형식 글이 없다(툴팁으로 이름을 보인다).
    Tiny ROCKS_ENUMERATOR(DisplayName = "Tiny") = 0,
    Small ROCKS_ENUMERATOR(DisplayName = "Small") = 1,
    Medium ROCKS_ENUMERATOR(DisplayName = "Medium") = 2,
    Large ROCKS_ENUMERATOR(DisplayName = "Large") = 3,
    XLarge ROCKS_ENUMERATOR(DisplayName = "X Large") = 4,
    Huge ROCKS_ENUMERATOR(DisplayName = "Huge") = 5
};

// Asset Browser 사용자 설정이다(Docs/Design/RocksStrata 52.4절 11 — UE FAssetViewInstanceConfig).
// Editor branch의 설정 struct이고 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에
// 저장된다. 설정 화면에는 나오지 않는다(Asset Browser의 Settings 메뉴와 Ctrl+휠이 바꾼다 — UE와
// 같다). AssetBrowser 모듈이 RegisterSettings로 등록하고 AssetBrowserPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AssetBrowser"), DisplayName = "Asset Browser",
             Help = "How the Asset Browser shows assets.")
struct AssetBrowserUserSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(UserConfig) AssetBrowserViewMode viewMode = AssetBrowserViewMode::Tiles;
    ROCKS_PROPERTY(UserConfig) AssetThumbnailSize thumbnailSize = AssetThumbnailSize::Medium;

    // 왼쪽 소스 패널을 보이는지와 폭(px)이다(UE bSourcesExpanded·PathViewBoxWidth 230).
    ROCKS_PROPERTY(UserConfig) bool showSources = true;
    ROCKS_PROPERTY(UserConfig) float sourcesWidth = 230.0f;
    // 소스 패널의 프로젝트 영역을 펼쳤는지다.
    ROCKS_PROPERTY(UserConfig) bool expandProject = true;
    // 소스 패널의 Favorites 영역을 보이는지와 펼쳤는지다(목록은 AssetBrowserFavoriteSettings).
    ROCKS_PROPERTY(UserConfig) bool showFavorites = true;
    ROCKS_PROPERTY(UserConfig) bool expandFavorites = false;
};

} // namespace rocks::editor
