#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphNavigator.h>

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphTitleBar;

// GraphTabs의 탭 하나다: 캔버스, 그 이동과 이동 줄. GraphTabs가 만들고 없앤다. 주소는 탭이 사는
// 동안 그대로다.
class ROCKS_GRAPHVIEW_API GraphTab final {
public:
    explicit GraphTab(Allocator& allocator) noexcept;
    ~GraphTab() noexcept;

    GraphTab(const GraphTab&) = delete;
    GraphTab& operator=(const GraphTab&) = delete;

    const SharedPtr<GraphCanvas>& Canvas() const noexcept {
        return canvas_;
    }

    GraphNavigator& Navigator() noexcept {
        return navigator_;
    }

    const SharedPtr<GraphTitleBar>& TitleBar() const noexcept {
        return titleBar_;
    }

    // 도킹 영역에 등록한 id다.
    StringView DockId() const noexcept {
        return dockId_.View();
    }

    // 탭 머리의 글이다(그래프의 이름, 주 그래프면 문서의 이름).
    const SharedPtr<ui::TextLabel>& Label() const noexcept {
        return label_;
    }

private:
    friend class GraphTabs;

    SharedPtr<GraphCanvas> canvas_;
    GraphNavigator navigator_;
    SharedPtr<GraphTitleBar> titleBar_;
    // 이동 줄과 캔버스를 쌓은 것과 탭 머리의 글이다. 도킹 영역의 생성기도 쥔다.
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::TextLabel> label_;
    String dockId_;
    // 보이는 그래프의 이름이다. 주 그래프면 비었다.
    String title_;
    // title_을 읽은 때의 GraphNavigator::Revision이다(0이면 다시 읽는다).
    uint64 named_ = 0;
    // 활성이 된 차례다. 큰 것이 나중이다.
    uint64 activated_ = 0;
    // 통지에서 사라졌다고 들은 그래프다. 다음 갱신이 문서에서 확인한다.
    Guid lost_{};
    // 마지막 갱신 때 화면에 있었는지다.
    bool wasShown_ = false;
};

} // namespace rocks::editor
