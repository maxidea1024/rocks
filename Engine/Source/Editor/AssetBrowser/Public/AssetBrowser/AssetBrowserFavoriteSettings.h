#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 즐겨 찾는 폴더다(Docs/Design/RocksStrata 22.5.2절 — UE UContentBrowserFavoriteProjectSettings).
// 사용자 층에 저장하고 설정 화면에는 나오지 않는다. Asset Browser의 폴더 메뉴가 바꾸고
// AssetBrowserFavorites가 읽고 쓴다. AssetBrowser 모듈이 등록한다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AssetBrowserFavorites"),
             DisplayName = "Asset Browser Favorites",
             Help = "The favorite folders of the Asset Browser.")
struct AssetBrowserFavoriteSettings {
    ROCKS_GENERATED_BODY()

    explicit AssetBrowserFavoriteSettings(Allocator& allocator) noexcept : folders(allocator) {
    }

    // 폴더의 논리 경로다("/Game/Maps"). 더한 차례이고 겹치지 않는다. 지금 없는 폴더도 남는다
    // (플러그인을 끈 동안 지워지지 않게).
    ROCKS_PROPERTY(UserConfig) Array<String> folders;
};

} // namespace rocks::editor
