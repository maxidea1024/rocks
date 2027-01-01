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
class Button;
class ConsoleSession;
class DrawerBar;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ConsoleInput;
class PanelRegistry;
class ShellAssetBrowsing;

// 셸 Output Log 서랍 ID다(20.10절 STD163 — UE "OutputLog" 서랍).
inline constexpr StringView OutputLogDrawerId = "OutputLogDrawer";

// 셸 상태 표시줄 서랍이다(Docs/Design/RocksStrata 20.10절 STD161·STD163 — UE SWidgetDrawer를 쓰는
// StatusBarSubsystem). 상태 표시줄 DrawerBar에 패널 서랍을 달고, 처음 열 때 패널 내용 함수로 서랍
// 전용 내용을 만든다(PanelRegistry::MakeContent — host는 이 객체, panel은 서랍 id). 서랍 몸체 위
// 도구 줄 끝에 "Dock in Layout" 단추가 있다. 창 명령 셋(Content Drawer Ctrl+Space — 첫
// revealsAssets 서랍, Output Log Alt+~, 콘솔 `~`)을 맡고, browsing이 있으면(주 창) 에셋 찾아가기
// 대체(revealsAssets 서랍)도 건다. 에셋 편집기 창은 창마다 하나를 browsing 없이
// 만든다(Docs/Design/MaterialEditor 5.7절 ME1b3a). 소유 스레드(UI 스레드) 전용이다.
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

    // 셸 Output Log 서랍을 단다(패널 ShellOutputLogPanelId). console을 쓸 수 있으면 단추 뒤에 콘솔
    // 입력을 둔다(44.4.3 2 — null이거나 IsAvailable이 거짓이면 두지 않는다). console은 이 객체보다
    // 오래 산다. 오류: AddPanelDrawer의 오류.
    Result<void> AddOutputLog(StringView panel, ui::ConsoleSession* console) noexcept;

    // PanelDrawerHost다.
    Result<void> AddPanelDrawer(StringView panel, PanelDrawer& drawer) noexcept override;
    void RemovePanelDrawer(StringView drawer) noexcept override;

    // PanelHost다: drawer 서랍을 연다(이미 열렸으면 그대로).
    Result<void> Reveal(StringView drawer) noexcept override;

    // drawer 서랍을 열고 닫는다(같은 단추를 누른 것과 같다). 오류: 모르는 id NotFound, 열기 오류.
    Result<void> Toggle(StringView drawer) noexcept;
    // 에셋 서랍(revealsAssets)을 열고 닫는다. 오류: 에셋 서랍이 없으면 NotFound.
    Result<void> ToggleAssets() noexcept;

    // 콘솔 키 순환이다(UE UStatusBarSubsystem::ToggleDebugConsole): 입력으로 초점을 옮기고, 입력에
    // 초점이 있으면 Output Log 서랍을 열고, 서랍이 열려 있으면 닫고 초점을 콘솔 전으로 돌린다. 콘솔
    // 입력이 없으면 서랍만 여닫는다. 오류: Output Log 서랍이 없으면 NotFound, 열기·초점 오류.
    Result<void> CycleConsole() noexcept;

    // drawer의 패널을 배치에 열고 그 창을 앞으로 내 탭을 깜빡인 뒤 서랍을 닫는다(Dock in Layout —
    // 서랍은 그대로 다시 쓴다, 44.4.3 3). Output Log 탭이 새로 열렸으면 서랍의 거르기를 넘긴다(이미
    // 열려 있던 탭의 거르기는 바꾸지 않는다). 오류: 모르는 id NotFound, 등록부 Open 오류.
    Result<void> DockInLayout(StringView drawer) noexcept;

    // 주 창 명령 목록을 만들어 app에 단다(Content Drawer·Output Log 서랍 토글). 소멸자가 뗀다.
    // bindings는 이 객체보다 오래 산다. scope가 있으면 그 요소가 보일 때만 듣는다(주 창 — 레벨 탭
    // 내용). 오류: 할당·매핑 오류, 두 번이면 AlreadyExists.
    Result<void> AttachCommands(ui::Application& app, const ui::CommandSet& mainFrame,
                                ui::BindingManager& bindings,
                                const SharedPtr<ui::Element>& scope = {}) noexcept;

    // 서랍을 여는 동작(Reveal)이 먼저 부르는 함수다: 서랍이 든 탭을 앞으로 낸다(주 창 —
    // 43.4.4절 5). 비우면 뗀다.
    void SetAreaRevealer(Delegate<void()>&& revealer) noexcept {
        areaRevealer_ = Move(revealer);
    }

    // 모든 서랍의 내용을 놓는다(열린 서랍은 바로 닫는다 — 모듈 내리기 전).
    void ReleaseContents() noexcept;

    ui::DrawerBar& Bar() const noexcept {
        return *bar_;
    }

    // 상태 표시줄 콘솔 입력이다(없으면 null).
    ConsoleInput* Console() const noexcept {
        return consoleInput_.Get();
    }

    // 에셋 서랍 ID다(없으면 빈 값).
    StringView AssetsDrawer() const noexcept;
    // drawer 서랍이 만든 패널 내용이다(아직 열지 않았으면 null).
    SharedPtr<ui::Element> PanelContent(StringView drawer) const noexcept;
    // drawer 서랍에 지금 보이는 배치 단추다(Dock in Layout, 패널이 이미 열려 있으면 Focus On
    // Docked — 아직 서랍을 열지 않았으면 null).
    SharedPtr<ui::Element> DockButton(StringView drawer) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator), panel(allocator) {
        }

        String id;
        String panel;
        PanelDrawer* source = nullptr;
        // 서랍이 만든 패널 내용과 배치 단추 둘이다(서랍 내용을 놓으면 함께 사라진다). focusDocked는
        // Output Log 서랍에만 있다.
        WeakPtr<ui::Element> content;
        WeakPtr<ui::Element> dock;
        WeakPtr<ui::Element> focusDocked;
    };

    Entry* Find(StringView drawer) const noexcept;
    // 콘솔 입력을 만든다(Output Log 단추 뒤).
    Result<SharedPtr<ui::Element>> MakeConsoleInput(ui::ConsoleSession& console) noexcept;
    // chord가 지금 콘솔 명령 단축키인지다(사용자가 바꾼 키를 따른다 — AttachCommands 전이면 거짓).
    bool IsConsoleKey(const ui::KeyChord& chord) const noexcept;
    void RunConsoleCommand() noexcept;
    // entry 서랍 내용을 만든다. 단추는 내용의 도구 줄 끝에 넣고(PanelContext::barEnd), 내용이 받지
    // 않으면 내용 위에 줄을 하나 둔다(44.4.5절).
    Result<SharedPtr<ui::Element>> MakeContent(Entry& entry) noexcept;
    // entry의 배치 단추를 만든다. Output Log 서랍은 단추가 둘이고, 패널이 열려 있는지에 따라 하나만
    // 보인다("Focus On Docked" — UE SOutputLog::CreateDrawerDockButton).
    Result<SharedPtr<ui::Element>> MakeDockBar(Entry& entry) noexcept;
    // 그림만 있는 단추다. 이름은 툴팁 첫 줄과 접근 이름으로 보인다.
    Result<SharedPtr<ui::Button>> MakeDockButton(const Entry& entry, ui::VectorImageKey icon,
                                                 const Text& name,
                                                 const Text& description) noexcept;
    // Output Log 단추 툴팁의 키 이름을 지금 단축키에 맞춘다.
    void UpdateOutputLogToolTip() noexcept;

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
    // Output Log 서랍이 단추 뒤에 둘 콘솔이다(AddOutputLog — 없으면 null).
    ui::ConsoleSession* console_ = nullptr;
    SharedPtr<ConsoleInput> consoleInput_;
    SharedPtr<ui::CommandList> commands_;
    ui::Application* app_ = nullptr;
    // 단축키 바뀜 구독이다(툴팁의 키 이름).
    ui::BindingManager* bindings_ = nullptr;
    DelegateHandle bindingsChanged_{};
    Delegate<void()> areaRevealer_;
};

} // namespace rocks::editor
