#include "ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Brush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuContext.h>

namespace rocks::editor {

namespace {

// 셸이 쓰는 모듈 이름(패널 소유자)이다.
constexpr StringView ShellModuleName = "EditorFramework";
// 상태 표시줄 안쪽 여백(왼·위·오른·아래, 논리 픽셀)이다.
constexpr Vec4 StatusBarPadding{8, 3, 8, 3};
// 빈 패널 안내 글자 여백이다.
constexpr Vec4 PanelHintPadding{12, 12, 12, 12};

// 셸 문자열이다(영어 원문 — 지역화는 ST3c, 16.8절).
constexpr StringView ReadyStatus = "Ready";
constexpr StringView LogPanelName = "Output Log";
constexpr StringView LogPanelHint = "Log output will appear here.";
constexpr StringView PartsPanelName = "Tool Parts";
constexpr StringView PartsPanelHint = "The tool parts gallery will appear here.";
constexpr StringView FileMenu = "File";
constexpr StringView EditMenu = "Edit";
constexpr StringView WindowMenu = "Window";
constexpr StringView HelpMenu = "Help";

Result<SharedPtr<ui::Frame>> MakeFramedLabel(Allocator& allocator,
                                             const PanelLabelFactory& makeLabel, StringView text,
                                             const ui::Brush& brush, Vec4 padding) noexcept {
    auto label = makeLabel.Execute(text, ui::FontStyle{});
    if (!label) {
        return Result<SharedPtr<ui::Frame>>::Failure(label.Error());
    }

    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return frame;
    }

    if (auto built = frame.Value()->Construct(
            {.content = label.Value(), .brush = brush, .padding = padding});
        !built) {
        return Result<SharedPtr<ui::Frame>>::Failure(built.Error());
    }

    return frame;
}

ui::Brush NoBrush() noexcept {
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    return none;
}

// 빈 패널 내용을 만드는 함수다(안내 글자 하나).
PanelContentFactory HintPanel(const PanelLabelFactory& makeLabel, StringView hint) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    return PanelContentFactory::CreateLambda(
        [labels, hint](Allocator& allocator) noexcept -> Result<SharedPtr<ui::Element>> {
            auto frame = MakeFramedLabel(allocator, *labels, hint, NoBrush(), PanelHintPadding);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(frame.Value());
        });
}

} // namespace

Result<ShellContent> BuildShellContent(Allocator& allocator,
                                       const PanelLabelFactory& makeLabel) noexcept {
    ShellContent content;
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    if (!area) {
        return Result<ShellContent>::Failure(area.Error());
    }

    const ui::Brush statusBrush =
        ui::Brush::RoundedBox(ui::DefaultThemeColors().Get(ui::ThemeSlot::Header), 0);
    auto status = MakeFramedLabel(allocator, makeLabel, ReadyStatus, statusBrush, StatusBarPadding);
    if (!status) {
        return Result<ShellContent>::Failure(status.Error());
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<ShellContent>::Failure(stack.Error());
    }

    auto added = stack.Value()->TryAddSlot(area.Value(), ui::Fill(1));
    if (added) {
        added = stack.Value()->TryAddSlot(status.Value(), ui::Auto);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    content.area = area.Value();
    content.statusBar = status.Value();
    content.root = stack.Value();
    return Result<ShellContent>::Success(Move(content));
}

Result<void> RegisterShellPanels(PanelRegistry& panels,
                                 const PanelLabelFactory& makeLabel) noexcept {
    PanelDesc descs[] = {{.id = LogPanelId,
                          .displayName = LogPanelName,
                          .owner = ShellModuleName,
                          .makeContent = HintPanel(makeLabel, LogPanelHint)},
                         {.id = PartsPanelId,
                          .displayName = PartsPanelName,
                          .owner = ShellModuleName,
                          .makeContent = HintPanel(makeLabel, PartsPanelHint)}};
    for (PanelDesc& desc : descs) {
        const StringView id = desc.id;
        if (auto registered = panels.Register(Move(desc)); !registered) {
            Log::Error(LogEditorFramework,
                       "Shell panel '{Panel}' could not be registered ({Error})", id,
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto opened = panels.Open(id); !opened) {
            Log::Error(LogEditorFramework, "Shell panel '{Panel}' could not be opened ({Error})",
                       id, ErrorCodeName(opened.Error()));
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::MenuBar>> BuildShellMenu(Allocator& allocator, ui::Application& app,
                                              platform::Window& window, PanelRegistry& panels,
                                              const PanelLabelFactory& makeLabel) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator, allocator, app,
        ui::MenuLabelFactory::CreateLambda(
            [labels](StringView text, const ui::FontStyle& font) noexcept {
                return labels->Execute(text, font);
            }));
    if (!context) {
        return Result<SharedPtr<ui::MenuBar>>::Failure(context.Error());
    }

    auto bar = SharedPtr<ui::MenuBar>::TryMake(allocator, allocator, context.Value());
    if (!bar) {
        return bar;
    }

    platform::Window* owner = &window;
    PanelRegistry* registry = &panels;
    auto added = bar.Value()->AddMenu(
        FileMenu,
        ui::MenuFill::CreateLambda([owner](ui::MenuBuilder& menu) noexcept -> Result<void> {
            menu.AddEntry("Exit",
                          {.execute = Delegate<void()>::CreateLambda(
                               [owner]() noexcept { owner->RequestClose(); }),
                           .toolTip = "Closes Rocks Strata"},
                          {.key = input::Key::F4, .alt = true});
            return Result<void>::Success();
        }));
    if (added) {
        // Transaction 연결(ST4) 전이라 비활성이다.
        added = bar.Value()->AddMenu(
            EditMenu,
            ui::MenuFill::CreateLambda([](ui::MenuBuilder& menu) noexcept -> Result<void> {
                const auto disabled = []() noexcept {
                    return Delegate<bool()>::CreateLambda([]() noexcept { return false; });
                };
                menu.AddEntry("Undo", {.canExecute = disabled()});
                menu.AddEntry("Redo", {.canExecute = disabled()});
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->AddMenu(
            WindowMenu,
            ui::MenuFill::CreateLambda([registry](ui::MenuBuilder& menu) noexcept -> Result<void> {
                for (usize index = 0; index < registry->Count(); ++index) {
                    const StringView id = registry->IdAt(index);
                    menu.AddEntry(
                        registry->DisplayNameAt(index),
                        {.execute = Delegate<void()>::CreateLambda([registry, id]() noexcept {
                             if (auto opened = registry->Open(id); !opened) {
                                 Log::Warning(LogEditorFramework,
                                              "Panel '{Panel}' could not be opened ({Error})", id,
                                              ErrorCodeName(opened.Error()));
                             }
                         })});
                }

                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->AddMenu(
            HelpMenu,
            ui::MenuFill::CreateLambda([](ui::MenuBuilder& menu) noexcept -> Result<void> {
                menu.AddEntry("About Rocks Strata",
                              {.execute = Delegate<void()>::CreateLambda([]() noexcept {
                                   Log::Info(LogEditorFramework, "Rocks Strata (editor shell)");
                               })});
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->RegisterAccelerators();
    }

    if (!added) {
        return Result<SharedPtr<ui::MenuBar>>::Failure(added.Error());
    }

    return bar;
}

} // namespace rocks::editor
