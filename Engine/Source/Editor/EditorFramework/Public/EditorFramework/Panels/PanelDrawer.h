#pragma once

#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <ToolElements/Drawers/DrawerDesc.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 패널을 상태 표시줄 서랍으로도 여는 정보다(Docs/Design/RocksStrata 20.10절 STD161·STD163 — UE
// FWidgetDrawerConfig). PanelExtension::drawer에 채우면 셸이 상태 표시줄에 단추를 달고, 처음 열 때
// 패널 내용 함수로 서랍 전용 내용을 만든다(독 탭과 별개 인스턴스). id가 비면 서랍이 없다. 이동
// 전용이다(글이 Text다).
//
// 사용 예(Asset Browser 확장 — UE Content Drawer):
//   .drawer = {.id = "ContentDrawer",
//              .buttonText = Loc("AssetBrowser.Drawer.Name", "Content Drawer"),
//              .icon = ui::icons::BrowseContent,
//              .revealsAssets = true}
struct PanelDrawer {
    // 서랍 고정 ID다(등록을 놓을 때까지 산다 — 모듈 상수, 비면 서랍 없음).
    StringView id{};
    // 단추 글자·툴팁이다(단추 글자가 비면 InvalidArgument).
    Text buttonText{};
    Text toolTip{};
    Optional<ui::VectorImageKey> icon{};
    // 열 때 초점을 줄 요소를 고른다(없으면 몸체 안 첫 초점 가능 요소 — Content Drawer는 검색 칸).
    ui::DrawerFocusTarget focus{};
    // 단추 줄 순서다(작은 것이 왼쪽 — 셸 Output Log는 PanelDrawerOrderOutputLog).
    int32 order = 0;
    // 셸 에셋 찾아가기가 걸린 브라우저가 없을 때 이 서랍을 연다(UE SyncBrowserToAssets가 Content
    // Drawer를 여는 것 — 하나만).
    bool revealsAssets = false;
};

// Content Drawer·Output Log 서랍 단추 순서다(UE 상태 표시줄과 같은 왼쪽부터).
inline constexpr int32 PanelDrawerOrderContent = 0;
inline constexpr int32 PanelDrawerOrderOutputLog = 10;

// 패널 서랍을 다는 곳이다(셸 상태 표시줄 서랍 — ShellExtensions::Attach가 받는다). 소유 스레드에서
// 부른다.
class PanelDrawerHost {
public:
    // panel 패널의 서랍을 단다. drawer는 RemovePanelDrawer까지 산다(확장 등록부가 쥔다). 오류: 빈
    // id·단추 글자 InvalidArgument, 같은 id AlreadyExists, 할당·단추 만들기 오류.
    virtual Result<void> AddPanelDrawer(StringView panel, PanelDrawer& drawer) noexcept = 0;

    // 서랍을 뗀다(열려 있으면 바로 닫고 내용을 놓는다 — 모듈 코드를 더 부르지 않는다). 모르는 id는
    // 무시한다.
    virtual void RemovePanelDrawer(StringView drawer) noexcept = 0;

protected:
    ~PanelDrawerHost() = default;
};

} // namespace rocks::editor
