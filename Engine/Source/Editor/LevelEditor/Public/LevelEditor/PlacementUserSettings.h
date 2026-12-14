#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 배치 사용자 설정이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 6·15 — UE
// FPlacementModeModule의 RecentlyPlaced, EditorPerProjectUserSettings). Editor branch의 설정
// struct이고 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 설정
// 화면에는 나오지 않는다(Edit 아님 — UE도 목록을 화면에서 고치지 않는다). LevelEditor 모듈이
// RegisterSettings로 등록하고 PlacementPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "Placement"), DisplayName = "Placement",
             Help = "Recently placed actor types.")
struct PlacementUserSettings {
    ROCKS_GENERATED_BODY()

    explicit PlacementUserSettings(Allocator& allocator) noexcept : recentlyPlaced(allocator) {
    }

    // 최근 배치한 타입 도구 이름이다(앞이 최근 — 상한 PlacementRecentMax, 메뉴는 앞 5개).
    ROCKS_PROPERTY(UserConfig) Array<String> recentlyPlaced;
};

} // namespace rocks::editor
