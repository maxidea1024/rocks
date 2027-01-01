#include "ShellSideDrawer.h"

#include "ShellElementHelp.h"
#include "ShellPanelButton.h"
#include "ShellSidePanelHead.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/SideDrawerSettings.generated.h>
#include <EditorBackend/Documents/SideDrawerSettings.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiCore/CursorService.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks::editor {

namespace {

constexpr StringView OpenPanelSetting = "Editor.SideDrawer.openPanel";
constexpr StringView WidthSetting = "Editor.SideDrawer.width";
constexpr StringView TabPanelsSetting = "Editor.SideDrawer.tabPanels";
constexpr ui::VectorImageKey DockAsTabIcon = ui::VectorImageKey::FromPath("Toolbar/DockAsTab");
constexpr ui::VectorImageKey MoveToSideIcon = ui::VectorImageKey::FromPath("Toolbar/MoveToSide");
constexpr ui::VectorImageKey CloseIcon = ui::VectorImageKey::FromPath("Common/Close");

constexpr TextLiteral DockAsTabText = Loc("Shell.SidePanel.DockAsTab", "Dock as Tab");
constexpr TextLiteral DockAsTabToolTipText =
    Loc("Shell.SidePanel.DockAsTabToolTip", "Moves this panel into the layout as a tab.");
constexpr TextLiteral MoveToSideText = Loc("Shell.SidePanel.MoveToSide", "Move to Side Panel");
constexpr TextLiteral MoveToSideToolTipText =
    Loc("Shell.SidePanel.MoveToSideToolTip",
        "Moves this panel next to the layout, at the right side of the window.");
constexpr TextLiteral CloseText = Loc("Shell.SidePanel.Close", "Close");
constexpr TextLiteral CloseToolTipText =
    Loc("Shell.SidePanel.CloseToolTip", "Closes the side panel.");
constexpr TextLiteral CloseKeyToolTipText =
    Loc("Shell.SidePanel.CloseKeyToolTip", "Closes the side panel. {Key} opens it again.",
        {.note = "Key is a keyboard shortcut such as Alt+F1."});

usize IndexOf(const Array<String>& list, StringView id) noexcept {
    for (usize at = 0; at < list.Size(); ++at) {
        if (list[at].View() == id) {
            return at;
        }
    }

    return MaxSize;
}

bool IsActive(const ui::Application& app) noexcept {
    const SharedPtr<ui::CursorService> cursor = app.GetCursorService();
    return cursor && cursor->IsWindowActive();
}

} // namespace

ShellSideDrawer::ShellSideDrawer(Allocator& allocator, PanelRegistry& panels,
                                 ShellExtensions& extensions, const ui::CommandSet& mainFrame,
                                 ui::BindingManager& bindings,
                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), panels_(panels), extensions_(extensions), mainFrame_(mainFrame),
      bindings_(bindings), shaper_(Move(shaper)), writer_(LogEditorFramework, "side panel"),
      windows_(allocator), openId_(allocator), lastId_(allocator), tabPanels_(allocator),
      restoreId_(allocator) {
}

ShellSideDrawer::~ShellSideDrawer() noexcept {
    StopSaving();
    if (!openId_.IsEmpty()) {
        (void)TakeFromSide(openId_.View());
    }

    while (!windows_.IsEmpty()) {
        RemoveWindow(*windows_[windows_.Size() - 1]->desc.area);
    }
}

ShellSideDrawer::Window* ShellSideDrawer::Find(const ui::SideDrawerArea& area) const noexcept {
    for (const UniquePtr<Window>& window : windows_) {
        if (window->desc.area.Get() == &area) {
            return window.Get();
        }
    }

    return nullptr;
}

ShellSideDrawer::Window* ShellSideDrawer::Find(const ui::Application& app) const noexcept {
    for (const UniquePtr<Window>& window : windows_) {
        if (window->desc.app == &app) {
            return window.Get();
        }
    }

    return nullptr;
}

ShellSideDrawer::Window* ShellSideDrawer::Target() const noexcept {
    if (requested_ != nullptr) {
        return requested_;
    }

    if (!restoring_) {
        for (const UniquePtr<Window>& window : windows_) {
            if (IsActive(*window->desc.app)) {
                return window.Get();
            }
        }

        if (lastWindow_ != nullptr) {
            return lastWindow_;
        }
    }

    return windows_.IsEmpty() ? nullptr : windows_[0].Get();
}

Result<SharedPtr<ui::CommandList>> ShellSideDrawer::MakeCommands(ui::Application& app) noexcept {
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, mainFrame_, bindings_);
    if (!list) {
        return list;
    }

    ShellSideDrawer* self = this;
    ui::Application* window = &app;
    Result<void> mapped = list.Value()->Map(
        MainFrameSidePanelCommand,
        {.execute = Delegate<void()>::CreateLambda([self, window]() noexcept {
             if (auto toggled = self->Toggle(*window); !toggled) {
                 Log::Warning(LogEditorFramework, "The side panel could not be toggled ({Error})",
                              ErrorCodeName(toggled.Error()));
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
             return !self->openId_.IsEmpty() || !self->panels_.FirstSidePanel().IsEmpty();
         })});
    if (mapped) {
        mapped = list.Value()->Map(MainFrameExplainCommand,
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [self, window]() noexcept { self->Explain(*window); }),
                                    .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                                        return self->extensions_.HasElementHelp();
                                    })});
    }

    return mapped ? Move(list) : Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
}

Result<void> ShellSideDrawer::AddWindow(ShellSideWindow&& window) noexcept {
    if (window.app == nullptr || !window.area) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(*window.area) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto reserved = windows_.TryReserve(windows_.Size() + 1); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<Window>::TryMake(allocator_);
    auto commands = MakeCommands(*window.app);
    if (!made || !commands) {
        return Result<void>::Failure(!made ? made.Error() : commands.Error());
    }

    if (auto added = window.app->AddWindowCommands(commands.Value(), window.scope); !added) {
        return added;
    }

    window.area->SetOnWidthChanged(
        Delegate<void(float)>::CreateRaw(this, &ShellSideDrawer::KeepWidth));
    made.Value()->desc = Move(window);
    made.Value()->commands = Move(commands.Value());
    // 위에서 자리를 잡았다(실패하지 않는다).
    (void)windows_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

void ShellSideDrawer::RemoveWindow(const ui::SideDrawerArea& area) noexcept {
    Window* window = Find(area);
    if (window == nullptr) {
        return;
    }

    if (openWindow_ == window) {
        // 닫히는 창의 초점은 돌릴 곳이 없다.
        focus_ = {};
        (void)window->desc.area->SetSide({});
        openWindow_ = nullptr;
        Window* primary = windows_[0].Get();
        if (primary == window || !Place(*primary)) {
            Forget();
        }
    }

    if (lastWindow_ == window) {
        lastWindow_ = nullptr;
    }

    if (requested_ == window) {
        requested_ = nullptr;
    }

    window->desc.app->RemoveWindowCommands(*window->commands);
    window->desc.area->SetOnWidthChanged({});
    for (usize at = 0; at < windows_.Size(); ++at) {
        if (windows_[at].Get() == window) {
            (void)windows_.TryRemoveAt(at);
            return;
        }
    }
}

void ShellSideDrawer::AttachSettings(config::ConfigContext& settings) noexcept {
    auto attached = writer_.Attach(settings, platform::PhysicalFileSystem(),
                                   GeneratedType<SideDrawerSettings>::Id());
    if (!attached) {
        return;
    }

    const auto& stored = *static_cast<const SideDrawerSettings*>(attached.Value());
    width_ = math::IsFinite(stored.width) && stored.width > 0 ? stored.width : 0;
    tabPanels_.Clear();
    Result<void> copied = restoreId_.TryAssign(stored.openPanel.View());
    for (const String& id : stored.tabPanels) {
        auto copy = copied ? id.TryClone(allocator_) : Result<String>::Failure(copied.Error());
        copied =
            copy ? tabPanels_.TryPushBack(Move(copy.Value())) : Result<void>::Failure(copy.Error());
    }

    if (!copied) {
        Log::Warning(LogEditorFramework, "The side panel settings could not be read ({Error})",
                     ErrorCodeName(copied.Error()));
    }
}

void ShellSideDrawer::Restore() noexcept {
    const StringView id = restoreId_.View();
    if (id.IsEmpty() || !panels_.IsRegistered(id) || panels_.IsOpen(id) || !PrefersSide(id)) {
        return;
    }

    restoring_ = true;
    if (auto opened = panels_.Open(id); !opened) {
        Log::Warning(LogEditorFramework, "Side panel '{Panel}' could not be opened again ({Error})",
                     id, ErrorCodeName(opened.Error()));
    }

    restoring_ = false;
}

Result<void> ShellSideDrawer::Toggle(const ui::Application& app) noexcept {
    Window* window = Find(app);
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 여닫는 동안 openId_·lastId_가 바뀌므로 등록부의 id로 부른다.
    if (openWindow_ == window) {
        return panels_.Close(openId_.View());
    }

    StringView id = openId_.IsEmpty() ? lastId_.View() : openId_.View();
    if (id.IsEmpty() || !panels_.IsRegistered(id)) {
        id = panels_.FirstSidePanel();
    }

    if (id.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    requested_ = window;
    auto opened = panels_.Open(id);
    requested_ = nullptr;
    return opened;
}

void ShellSideDrawer::Explain(ui::Application& app) noexcept {
    const Window* window = Find(app);
    const Text title =
        window != nullptr && window->desc.title.IsBound() ? window->desc.title.Execute() : Text();
    if (auto asked = ExplainHoveredElement(app, title, extensions_, allocator_); !asked) {
        Log::Warning(LogEditorFramework, "The item under the cursor could not be read ({Error})",
                     ErrorCodeName(asked.Error()));
    }
}

bool ShellSideDrawer::PrefersSide(StringView id) const noexcept {
    return !windows_.IsEmpty() && IndexOf(tabPanels_, id) == MaxSize;
}

void ShellSideDrawer::SetPrefersSide(StringView id, bool prefers) noexcept {
    const usize at = IndexOf(tabPanels_, id);
    if (prefers == (at == MaxSize)) {
        return;
    }

    if (prefers) {
        (void)tabPanels_.TryRemoveAt(at);
    } else {
        String copy(allocator_);
        Result<void> kept = copy.TryAssign(id);
        if (kept) {
            kept = tabPanels_.TryPushBack(Move(copy));
        }

        if (!kept) {
            Log::Warning(LogEditorFramework,
                         "The place of panel '{Panel}' could not be remembered ({Error})", id,
                         ErrorCodeName(kept.Error()));
            return;
        }
    }

    SaveTabPanels();
}

bool ShellSideDrawer::IsOpenInSide(StringView id) const noexcept {
    return !id.IsEmpty() && openId_.View() == id;
}

bool ShellSideDrawer::IsMainWindowInUse() const noexcept {
    return !windows_.IsEmpty() && Target() == windows_[0].Get();
}

bool ShellSideDrawer::IsShownInUsedWindow(StringView id) const noexcept {
    return IsOpenInSide(id) && Target() == openWindow_;
}

ui::SideDrawerArea* ShellSideDrawer::OpenArea() const noexcept {
    return openWindow_ != nullptr ? openWindow_->desc.area.Get() : nullptr;
}

Result<void> ShellSideDrawer::OpenInSide(StringView id, const PanelSidePlace& place,
                                         ui::VectorImageKey icon,
                                         const SharedPtr<ui::TextLabel>& name,
                                         const SharedPtr<ui::Element>& content) noexcept {
    Window* window = Target();
    if (window == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String openId(allocator_);
    String lastId(allocator_);
    Result<void> named = openId.TryAssign(id);
    if (named) {
        named = lastId.TryAssign(id);
    }

    if (!named) {
        return named;
    }

    auto buttons = MakeHeadButtons(id);
    auto head = buttons ? MakeShellSidePanelHead(allocator_, icon, name, buttons.Value())
                        : Result<SharedPtr<ui::Element>>::Failure(buttons.Error());
    if (!head) {
        return Result<void>::Failure(head.Error());
    }

    if (openWindow_ != nullptr) {
        Displace();
    }

    // 앞 패널의 내용은 새 상태를 갖춘 뒤에 놓는다(부서지며 이 객체를 부를 수 있다).
    const SharedPtr<ui::Element> replaced = Move(content_);
    openId_ = Move(openId);
    lastId_ = Move(lastId);
    openPlace_ = place;
    content_ = content;
    head_ = Move(head.Value());
    auto placed = Place(*window);
    if (!placed) {
        Forget();
    } else if (!restoring_) {
        window->desc.reveal.ExecuteIfBound();
        TakeFocus();
    }

    SaveOpenPanel();
    return placed;
}

Result<void> ShellSideDrawer::RevealInSide(StringView id) noexcept {
    if (!IsOpenInSide(id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Window* window = Target();
    if (window != openWindow_) {
        Displace();
        if (auto placed = Place(*window); !placed) {
            Forget();
            SaveOpenPanel();
            return placed;
        }
    }

    window->desc.reveal.ExecuteIfBound();
    TakeFocus();
    return Result<void>::Success();
}

SharedPtr<ui::Element> ShellSideDrawer::TakeFromSide(StringView id) noexcept {
    if (!IsOpenInSide(id)) {
        return {};
    }

    Displace();
    SharedPtr<ui::Element> content = Move(content_);
    Forget();
    SaveOpenPanel();
    return content;
}

Result<void> ShellSideDrawer::Place(Window& window) noexcept {
    ui::SideDrawerArea& area = *window.desc.area;
    area.SetMinWidth(openPlace_.minWidth);
    area.SetWidth(width_ > 0 ? width_ : openPlace_.width);
    auto placed = area.SetSide(content_, head_);
    if (placed) {
        openWindow_ = &window;
        lastWindow_ = &window;
    }

    return placed;
}

void ShellSideDrawer::Displace() noexcept {
    ui::SideDrawerArea& area = *openWindow_->desc.area;
    focus_.Restore(area, *content_, openId_.View());
    (void)area.SetSide({});
    openWindow_ = nullptr;
}

void ShellSideDrawer::TakeFocus() noexcept {
    focus_.Take(*openWindow_->desc.area, content_, openId_.View());
}

void ShellSideDrawer::Forget() noexcept {
    openId_.Clear();
    content_.Reset();
    head_.Reset();
    openWindow_ = nullptr;
}

void ShellSideDrawer::KeepWidth(float width) noexcept {
    width_ = width;
    if (!writer_.IsAttached()) {
        return;
    }

    StringBuilder<32> text(allocator_);
    text.AppendFormat("{}", static_cast<int32>(math::Round(width)));
    // 저장하지 못한 까닭은 writer가 로그로 남긴다(아래 둘도 같다).
    (void)writer_.Write(WidthSetting, text.View());
}

void ShellSideDrawer::SaveOpenPanel() noexcept {
    if (writer_.IsAttached() && !restoring_) {
        (void)writer_.Write(OpenPanelSetting, openId_.View());
    }
}

void ShellSideDrawer::SaveTabPanels() noexcept {
    if (!writer_.IsAttached()) {
        return;
    }

    StringBuilder<256> list(allocator_);
    for (const String& id : tabPanels_) {
        list.Append(list.IsEmpty() ? StringView() : StringView(",")).Append(id.View());
    }

    (void)writer_.Write(TabPanelsSetting, list.View());
}

Delegate<void()>
ShellSideDrawer::Run(StringView id,
                     Result<void> (PanelRegistry::*action)(StringView) noexcept) noexcept {
    PanelRegistry* panels = &panels_;
    return Delegate<void()>::CreateLambda([panels, id, action]() noexcept {
        if (auto moved = (panels->*action)(id); !moved) {
            Log::Warning(LogEditorFramework, "Panel '{Panel}' could not be moved ({Error})", id,
                         ErrorCodeName(moved.Error()));
        }
    });
}

Result<SharedPtr<ui::Element>> ShellSideDrawer::MakeHeadButtons(StringView id) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    Text closeToolTip = CloseToolTipText;
    if (const ui::CommandInfo* command = mainFrame_.Find(MainFrameSidePanelCommand)) {
        const ui::KeyChord chord = bindings_.Chords(*command).primary;
        auto key =
            chord.IsValid() ? ui::KeyChordText(chord) : Result<Text>::Failure(ErrorCode::NotFound);
        if (key) {
            closeToolTip = Text::Format(CloseKeyToolTipText, {{"Key", Move(key.Value())}});
        }
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto detach = MakeShellPanelButton(allocator_, shaper_, DockAsTabIcon, DockAsTabText,
                                       DockAsTabToolTipText, Run(id, &PanelRegistry::MoveToTab));
    auto close = MakeShellPanelButton(allocator_, shaper_, CloseIcon, CloseText, closeToolTip,
                                      Run(id, &PanelRegistry::Close));
    if (!row || !detach || !close) {
        return Made::Failure(!row ? row.Error() : !detach ? detach.Error() : close.Error());
    }

    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    Result<void> built = row.Value()->TryAddSlot(detach.Value(), middle);
    if (built) {
        built = row.Value()->TryAddSlot(close.Value(), middle);
    }

    return built ? Made::Success(Move(row.Value())) : Made::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> ShellSideDrawer::MakeMoveToSideButton(StringView id) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto button = MakeShellPanelButton(allocator_, shaper_, MoveToSideIcon, MoveToSideText,
                                       MoveToSideToolTipText, Run(id, &PanelRegistry::MoveToSide));
    if (!button) {
        return Made::Failure(button.Error());
    }

    const ShellSideDrawer* self = this;
    auto bound = button.Value()->BindVisibility(
        Delegate<ui::Visibility()>::CreateLambda([self, id]() noexcept {
            return self->IsOpenInSide(id) ? ui::Visibility::Collapsed : ui::Visibility::Visible;
        }));
    return bound ? Made::Success(Move(button.Value())) : Made::Failure(bound.Error());
}

} // namespace rocks::editor
