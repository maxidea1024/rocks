#pragma once

#include <EditorFramework/Panels/PanelSideHost.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <ToolElements/Drawers/DrawerFocus.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Application;
class BindingManager;
class CommandList;
class CommandSet;
class SideDrawerArea;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
class ShellExtensions;

// 옆 칸이 있는 창 하나다. app과 area는 ShellSideDrawer::RemoveWindow까지 산다.
struct ShellSideWindow {
    ui::Application* app = nullptr;
    SharedPtr<ui::SideDrawerArea> area;
    // 있으면 이 요소가 보일 때만 명령을 듣는다(주 창의 레벨 탭 내용).
    SharedPtr<ui::Element> scope;
    // 옆 칸을 보이기 전에 부른다(주 창이 레벨 탭을 앞으로 낸다). 없어도 된다.
    Delegate<void()> reveal;
    // 창 제목이다(F1 물음에 넣는다). 없어도 된다.
    Delegate<Text()> title;
};

// 창 오른쪽의 옆 칸을 여러 창에 걸쳐 하나로 다룬다(Docs/Design/RocksStrata 20.13절). 열린 내용은
// 하나이고, 창을 옮기면 만든 내용을 그대로 옮긴다. 폭, 열린 패널, 탭으로 바꾼 패널을 사용자 설정에
// 남긴다. 창마다 옆 칸 명령(Alt+F1)과 물음 명령(F1)을 단다. UI 스레드 전용이다.
//
// 사용 예(셸):
//   ShellSideDrawer side(allocator, panels, extensions, mainFrame, bindings, shaper);
//   panels.SetSideHost(&side);
//   (void)side.AddWindow({.app = &app, .area = area});   // 첫 창이 주 창이다
//   side.AttachSettings(settings);
//   side.Restore();
//   ...
//   side.StopSaving();       // 확장을 끊기 전
//
// 수명: 생성자의 인자는 이 객체보다 오래 산다. 소멸자가 창을 모두 떼고 내용을 놓는다. 등록부에서
// 떼는 것(SetSideHost(nullptr))은 부르는 쪽 몫이다.
class ShellSideDrawer final : public PanelSideHost {
public:
    ShellSideDrawer(Allocator& allocator, PanelRegistry& panels, ShellExtensions& extensions,
                    const ui::CommandSet& mainFrame, ui::BindingManager& bindings,
                    SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellSideDrawer() noexcept;
    ShellSideDrawer(const ShellSideDrawer&) = delete;
    ShellSideDrawer& operator=(const ShellSideDrawer&) = delete;

    // 창을 더한다. 처음 더한 창이 주 창이다. 오류: app이나 area가 없으면 InvalidArgument, 같은 area
    // AlreadyExists, 할당과 명령 매핑의 오류.
    Result<void> AddWindow(ShellSideWindow&& window) noexcept;
    // 창을 뺀다(닫히는 창 — 없는 area면 아무것도 하지 않는다). 거기 열린 내용은 주 창으로 간다.
    void RemoveWindow(const ui::SideDrawerArea& area) noexcept;

    // 사용자 설정을 읽고 앞으로의 바뀜을 저장한다. 부르지 않으면 이 실행 동안만 기억한다.
    void AttachSettings(config::ConfigContext& settings) noexcept;
    // 지난 실행에 열려 있던 패널을 주 창에 연다. 초점과 앞 탭은 바꾸지 않는다. 등록되지 않은 패널은
    // 건너뛰고 기록을 남긴다.
    void Restore() noexcept;
    // 이 뒤의 바뀜은 저장하지 않는다(셸이 끝나며 패널이 닫히는 것).
    void StopSaving() noexcept {
        writer_.Detach();
    }

    // app 창의 옆 칸을 닫거나, 마지막에 쓴 패널(없으면 처음 등록된 옆 칸 패널)을 그 창에 연다.
    // 오류: 모르는 창과 옆 칸 패널 없음 NotFound, 패널 열기와 닫기의 오류.
    Result<void> Toggle(const ui::Application& app) noexcept;

    // PanelSideHost다.
    bool PrefersSide(StringView id) const noexcept override;
    void SetPrefersSide(StringView id, bool prefers) noexcept override;
    bool IsOpenInSide(StringView id) const noexcept override;
    bool IsMainWindowInUse() const noexcept override;
    bool IsShownInUsedWindow(StringView id) const noexcept override;
    Result<void> OpenInSide(StringView id, const PanelSidePlace& place, ui::VectorImageKey icon,
                            const SharedPtr<ui::TextLabel>& name,
                            const SharedPtr<ui::Element>& content) noexcept override;
    Result<void> RevealInSide(StringView id) noexcept override;
    SharedPtr<ui::Element> TakeFromSide(StringView id) noexcept override;
    Result<SharedPtr<ui::Element>> MakeMoveToSideButton(StringView id) noexcept override;

    // 열린 패널의 id와 그 칸이다(닫혀 있으면 빈 값·null — 시험·self-test).
    StringView OpenPanelId() const noexcept {
        return openId_.View();
    }

    ui::SideDrawerArea* OpenArea() const noexcept;

    // 옆 칸의 폭이다(사용자가 정하지 않았으면 0).
    float Width() const noexcept {
        return width_;
    }

private:
    struct Window {
        ShellSideWindow desc;
        SharedPtr<ui::CommandList> commands;
    };

    Window* Find(const ui::SideDrawerArea& area) const noexcept;
    Window* Find(const ui::Application& app) const noexcept;
    // 패널을 열 창이다: 부탁받은 창, 활성 창, 마지막에 쓴 창, 주 창 순이다(없으면 null).
    Window* Target() const noexcept;
    Result<SharedPtr<ui::CommandList>> MakeCommands(ui::Application& app) noexcept;
    // 열린 내용을 window에 넣는다. 실패하면 칸은 닫혀 있다.
    Result<void> Place(Window& window) noexcept;
    // 내용을 칸에서 떼고 초점을 돌린다. 내용은 content_에 남는다.
    void Displace() noexcept;
    void TakeFocus() noexcept;
    void Forget() noexcept;
    // 머리 줄의 단추 둘(탭으로 옮기기, 닫기)이다.
    Result<SharedPtr<ui::Element>> MakeHeadButtons(StringView id) noexcept;
    // 등록부에 id를 넘기는 단추의 동작이다. 실패는 로그로 남긴다.
    Delegate<void()> Run(StringView id,
                         Result<void> (PanelRegistry::*action)(StringView) noexcept) noexcept;
    void Explain(ui::Application& app) noexcept;
    void KeepWidth(float width) noexcept;
    void SaveOpenPanel() noexcept;
    void SaveTabPanels() noexcept;

    Allocator& allocator_;
    PanelRegistry& panels_;
    ShellExtensions& extensions_;
    const ui::CommandSet& mainFrame_;
    ui::BindingManager& bindings_;
    SharedPtr<ui::TextShaper> shaper_;
    UserSettingsWriter writer_;
    Array<UniquePtr<Window>> windows_;
    String openId_;
    PanelSidePlace openPlace_;
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::Element> head_;
    Window* openWindow_ = nullptr;
    Window* requested_ = nullptr;
    // 마지막에 옆 칸을 쓴 창과 패널이다.
    Window* lastWindow_ = nullptr;
    String lastId_;
    ui::DrawerFocus focus_;
    float width_ = 0;
    Array<String> tabPanels_;
    // 지난 실행에 열려 있던 패널이다(Restore가 연다).
    String restoreId_;
    bool restoring_ = false;
};

} // namespace rocks::editor
