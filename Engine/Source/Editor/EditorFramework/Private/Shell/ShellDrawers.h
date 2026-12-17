#pragma once

#include <EditorFramework/Panels/PanelDrawer.h>
#include <EditorFramework/Panels/PanelHost.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

class Application;
class BindingManager;
class DrawerBar;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
class ShellAssetBrowsing;

// 셸 Output Log 서랍 ID다(20.10절 STD163 — UE "OutputLog" 서랍).
inline constexpr StringView OutputLogDrawerId = "OutputLogDrawer";

// 셸 상태 표시줄 서랍이다(Docs/Design/RocksStrata 20.10절 STD161·STD163 — UE SWidgetDrawer를 쓰는
// StatusBarSubsystem). 상태 표시줄 DrawerBar에 패널 서랍을 달고, 처음 열 때 패널 내용 함수로 서랍
// 전용 내용을 만든다(PanelRegistry::MakeContent — host는 이 객체, panel은 서랍 id). 서랍 몸체 위
// 머리 줄에 "Dock in Layout" 단추가 있다. 창 명령 둘(Content Drawer Ctrl+Space — 첫 revealsAssets
// 서랍, Output Log Alt+~)을 맡고, browsing이 있으면(주 창) 에셋 찾아가기 대체(revealsAssets 서랍)도
// 건다. 에셋 편집기 창은 창마다 하나를 browsing 없이 만든다(Docs/Design/MaterialEditor 5.7절
// ME1b3a). 소유 스레드(UI 스레드) 전용이다.
//
// 수명: bar·panels·browsing·AttachCommands의 Application은 이 객체보다 오래 산다. 소멸자가 서랍을
// 모두 떼고(내용을 놓는다) 대체 보이기·창 명령을 뗀다.
class ShellDrawers final : public PanelHost, public PanelDrawerHost {
public:
    ShellDrawers(Allocator& allocator, SharedPtr<ui::DrawerBar> bar, PanelRegistry& panels,
                 ShellAssetBrowsing* browsing, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellDrawers() noexcept;
    ShellDrawers(const ShellDrawers&) = delete;
    ShellDrawers& operator=(const ShellDrawers&) = delete;

    // 셸 Output Log 서랍을 단다(패널 ShellOutputLogPanelId). 오류: AddPanelDrawer의 오류.
    Result<void> AddOutputLog(StringView panel) noexcept;

    // PanelDrawerHost다.
    Result<void> AddPanelDrawer(StringView panel, PanelDrawer& drawer) noexcept override;
    void RemovePanelDrawer(StringView drawer) noexcept override;

    // PanelHost다: drawer 서랍을 연다(이미 열렸으면 그대로).
    Result<void> Reveal(StringView drawer) noexcept override;

    // drawer 서랍을 열고 닫는다(같은 단추를 누른 것과 같다). 오류: 모르는 id NotFound, 열기 오류.
    Result<void> Toggle(StringView drawer) noexcept;
    // 에셋 서랍(revealsAssets)을 열고 닫는다. 오류: 에셋 서랍이 없으면 NotFound.
    Result<void> ToggleAssets() noexcept;

    // drawer의 패널을 배치에 열고(앞으로) 서랍을 닫는다(Dock in Layout — UE와 같이 서랍은 그대로
    // 다시 쓴다). 오류: 모르는 id NotFound, 등록부 Open 오류.
    Result<void> DockInLayout(StringView drawer) noexcept;

    // 주 창 명령 목록을 만들어 app에 단다(Content Drawer·Output Log 서랍 토글). 소멸자가 뗀다.
    // 오류: 할당·매핑 오류, 두 번이면 AlreadyExists.
    Result<void> AttachCommands(ui::Application& app, const ui::CommandSet& mainFrame,
                                const ui::BindingManager& bindings) noexcept;

    // 모든 서랍의 내용을 놓는다(열린 서랍은 바로 닫는다 — 모듈 내리기 전).
    void ReleaseContents() noexcept;

    ui::DrawerBar& Bar() const noexcept {
        return *bar_;
    }

    // 에셋 서랍 ID다(없으면 빈 값).
    StringView AssetsDrawer() const noexcept;
    // drawer 서랍이 만든 패널 내용이다(머리 줄 아래 — 아직 열지 않았으면 null).
    SharedPtr<ui::Element> PanelContent(StringView drawer) const noexcept;
    // drawer 서랍 머리의 Dock in Layout 단추다(아직 열지 않았으면 null).
    SharedPtr<ui::Element> DockButton(StringView drawer) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator), panel(allocator) {
        }

        String id;
        String panel;
        PanelDrawer* source = nullptr;
        // 서랍이 만든 패널 내용·Dock in Layout 단추다(서랍 내용을 놓으면 함께 사라진다).
        WeakPtr<ui::Element> content;
        WeakPtr<ui::Element> dock;
    };

    Entry* Find(StringView drawer) const noexcept;
    // entry 서랍 내용(머리 줄 + 패널 내용)을 만든다.
    Result<SharedPtr<ui::Element>> MakeContent(Entry& entry) noexcept;
    // entry 머리 줄(오른쪽 Dock in Layout 단추)을 만든다.
    Result<SharedPtr<ui::Element>> MakeHeader(Entry& entry) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::DrawerBar> bar_;
    PanelRegistry& panels_;
    ShellAssetBrowsing* browsing_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    Array<UniquePtr<Entry>> entries_;
    // 에셋 찾아가기 대체를 건 서랍이다(없으면 null).
    Entry* assets_ = nullptr;
    // 셸 Output Log 서랍 정보다(AddOutputLog — 이 객체가 쥔다).
    PanelDrawer outputLog_{};
    SharedPtr<ui::CommandList> commands_;
    ui::Application* app_ = nullptr;
};

} // namespace rocks::editor
