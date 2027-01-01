#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 창 오른쪽 옆 칸의 상태다(Docs/Design/RocksStrata 20.13절 7). Editor branch의 설정 struct이고 값은
// 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 설정 화면에는 나오지 않는다.
// EditorFramework 모듈이 등록하고 셸이 읽고 쓴다.
//
// 사용 예:
//   SideDrawerSettings settings(allocator);
//   settings.openPanel = String("AgentChat", allocator);
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SideDrawer"), DisplayName = "Side Panel",
             Help = "What the side panel of the window shows.")
struct SideDrawerSettings {
    ROCKS_GENERATED_BODY()

    explicit SideDrawerSettings(Allocator& allocator) noexcept
        : openPanel(allocator), tabPanels(allocator) {
    }

    // 옆 칸에 열려 있는 패널의 ID다(비어 있으면 닫혀 있다).
    ROCKS_PROPERTY(UserConfig) String openPanel;
    // 사용자가 끌어 정한 폭이다(논리 픽셀). 0이면 패널이 정한 폭이다.
    ROCKS_PROPERTY(UserConfig) float width = 0;
    // 사용자가 옆 칸 대신 탭으로 쓰기로 한 패널의 ID다.
    ROCKS_PROPERTY(UserConfig) Array<String> tabPanels;
};

} // namespace rocks::editor
