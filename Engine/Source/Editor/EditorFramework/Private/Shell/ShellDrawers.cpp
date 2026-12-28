#include "ShellDrawers.h"

#include "../Console/ConsoleInput.h"
#include "../Console/ShellConsole.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Logs/OutputLog.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 내용이 단추를 받지 않을 때 단추 줄과 내용 사이 간격이다(DrawerStyle 단추 간격의 두 배).
constexpr float ShellDrawerHeaderGapScale = 2.0f;
// 배치 단추의 그림과 그 둘레 여백이다(단순 버튼 여백에 더한다 — Inspector 잠금 단추와 같은 크기).
constexpr Vec2 DockButtonIconSize{16.0f, 16.0f};
constexpr Vec4 DockButtonContentPadding{2.0f, 1.0f, 2.0f, 1.0f};
constexpr ui::VectorImageKey DockInLayoutIcon =
    ui::VectorImageKey::FromPath("Toolbar/DockInLayout");
constexpr ui::VectorImageKey FocusOnDockedIcon =
    ui::VectorImageKey::FromPath("Toolbar/FocusOnDocked");

constexpr TextLiteral OutputLogDrawerText = Loc("Shell.Drawer.OutputLog", "Output Log");
constexpr TextLiteral OutputLogDrawerToolTipText =
    Loc("Shell.Drawer.OutputLogToolTip",
        "Opens the Output Log above the status bar. It closes when you click elsewhere.");
constexpr TextLiteral OutputLogConsoleKeyText =
    Loc("Shell.Drawer.OutputLogConsoleKey",
        "{Key} moves to the console command box, then opens the Output Log, then closes it.",
        {.note = "Extra tooltip line. Key is a keyboard shortcut such as ~."});
constexpr TextLiteral OutputLogToggleKeyText =
    Loc("Shell.Drawer.OutputLogToggleKey", "{Key} opens and closes only the Output Log.",
        {.note = "Extra tooltip line. Key is a keyboard shortcut such as Alt+~."});
constexpr TextLiteral ToolTipLinesText = Invariant("{Text}\n{Line}");
constexpr TextLiteral DockInLayoutText = Loc("Shell.Drawer.DockInLayout", "Dock in Layout");
constexpr TextLiteral DockInLayoutToolTipText =
    Loc("Shell.Drawer.DockInLayoutToolTip",
        "Opens this panel in the layout. The drawer stays available.");
constexpr TextLiteral FocusOnDockedText = Loc("Shell.Drawer.FocusOnDocked", "Focus On Docked");
constexpr TextLiteral FocusOnDockedToolTipText =
    Loc("Shell.Drawer.FocusOnDockedToolTip",
        "Closes the drawer and shows the panel that is already open in the layout.");

} // namespace

ShellDrawers::ShellDrawers(Allocator& allocator, SharedPtr<ui::DrawerBar> bar,
                           PanelRegistry& panels, ShellAssetBrowsing* browsing,
                           SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), bar_(Move(bar)), panels_(panels), browsing_(browsing),
      shaper_(Move(shaper)), entries_(allocator) {
}

ShellDrawers::~ShellDrawers() noexcept {
    if (bindings_ != nullptr) {
        bindings_->RemoveOnChanged(bindingsChanged_);
    }

    if (app_ != nullptr && commands_) {
        app_->RemoveWindowCommands(*commands_);
    }

    // 서랍 내용과 함수(이 객체·모듈 코드를 가리킨다)를 놓는다.
    while (!entries_.IsEmpty()) {
        RemovePanelDrawer(entries_[entries_.Size() - 1]->id.View());
    }
}

Result<void> ShellDrawers::AddOutputLog(StringView panel, ShellConsole* console) noexcept {
    console_ = console != nullptr && console->IsAvailable() ? console : nullptr;
    outputLog_ = PanelDrawer{.id = OutputLogDrawerId,
                             .buttonText = OutputLogDrawerText,
                             .toolTip = OutputLogDrawerToolTipText,
                             .icon = ui::icons::OutputLog,
                             .focus = {},
                             .order = PanelDrawerOrderOutputLog,
                             .revealsAssets = false};
    return AddPanelDrawer(panel, outputLog_);
}

Result<void> ShellDrawers::AddPanelDrawer(StringView panel, PanelDrawer& drawer) noexcept {
    if (drawer.id.IsEmpty() || drawer.buttonText.IsEmpty() || panel.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(drawer.id) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto named = entry.id.TryAssign(drawer.id); !named) {
        return named;
    }

    if (auto named = entry.panel.TryAssign(panel); !named) {
        return named;
    }

    entry.source = &drawer;
    if (auto stored = entries_.TryPushBack(Move(made.Value())); !stored) {
        return stored;
    }

    Entry* target = &entry;
    ShellDrawers* self = this;
    ui::DrawerDesc desc{
        .id = entry.id.View(),
        .buttonText = drawer.buttonText.Clone(),
        .toolTip = drawer.toolTip.Clone(),
        .icon = drawer.icon,
        .makeContent = ui::DrawerContentFactory::CreateLambda(
            [self, target]() noexcept { return self->MakeContent(*target); }),
        // 초점은 패널 내용 기준이다(머리 줄 아래 — 정보가 고른 요소, 고르지 않으면 null이라 서랍
        // 몸체가 받는다).
        .focus = ui::DrawerFocusTarget::CreateLambda(
            [target](const SharedPtr<ui::Element>&) noexcept -> SharedPtr<ui::Element> {
                const SharedPtr<ui::Element> content = target->content.Lock();
                if (!content || !target->source->focus.IsBound()) {
                    return SharedPtr<ui::Element>();
                }

                return target->source->focus.Execute(content);
            }),
        .onOpened = {},
        .onDismissed = {},
        .order = drawer.order};
    if (&drawer == &outputLog_ && console_ != nullptr) {
        desc.makeBarContent = ui::DrawerContentFactory::CreateLambda(
            [self]() noexcept { return self->MakeConsoleInput(*self->console_); });
    }

    if (auto registered = bar_->Register(Move(desc)); !registered) {
        (void)entries_.TryPopBack();
        return registered;
    }

    if (drawer.revealsAssets) {
        if (assets_ != nullptr) {
            Log::Warning(LogEditorFramework,
                         "Drawer '{Drawer}' also reveals assets; '{Current}' keeps that role",
                         drawer.id, assets_->id.View());
        } else {
            // Content Drawer 토글 대상이다. 대체 보이기는 찾아가기가 있을 때만(주 창) 건다
            // (MaterialEditor 5.7절 ME1b3a 세부 2 — 에셋 편집기 창은 걸지 않는다).
            assets_ = target;
            if (browsing_ != nullptr) {
                browsing_->SetFallbackRevealer(
                    ShellAssetBrowsing::FallbackRevealer::CreateLambda([self]() noexcept {
                        return self->assets_ != nullptr
                                   ? self->Reveal(self->assets_->id.View())
                                   : Result<void>::Failure(ErrorCode::NotFound);
                    }));
            }
        }
    }

    return Result<void>::Success();
}

void ShellDrawers::RemovePanelDrawer(StringView drawer) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = *entries_[at];
        if (entry.id.View() != drawer) {
            continue;
        }

        if (assets_ == &entry) {
            assets_ = nullptr;
            if (browsing_ != nullptr) {
                browsing_->SetFallbackRevealer({});
            }
        }

        // 서랍이 내용(모듈 코드)과 함수를 놓은 뒤 항목을 뺀다.
        if (entry.source == &outputLog_) {
            consoleInput_.Reset();
        }

        if (auto removed = bar_->Unregister(drawer); !removed) {
            Log::Warning(LogEditorFramework, "Drawer '{Drawer}' could not be removed ({Error})",
                         drawer, ErrorCodeName(removed.Error()));
        }

        (void)entries_.TryRemoveAt(at);
        return;
    }
}

Result<void> ShellDrawers::Reveal(StringView drawer) noexcept {
    // 가려진 서랍은 초점을 받지 못하므로 먼저 앞으로 낸다.
    areaRevealer_.ExecuteIfBound();
    return bar_->Open(drawer);
}

Result<void> ShellDrawers::Toggle(StringView drawer) noexcept {
    return bar_->Toggle(drawer);
}

Result<void> ShellDrawers::ToggleAssets() noexcept {
    if (assets_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return bar_->Toggle(assets_->id.View());
}

Result<SharedPtr<ui::Element>> ShellDrawers::MakeConsoleInput(ShellConsole& console) noexcept {
    auto input = SharedPtr<ConsoleInput>::TryMake(allocator_, allocator_);
    if (!input) {
        return Result<SharedPtr<ui::Element>>::Failure(input.Error());
    }

    if (auto ready = input.Value()->Initialize(
            {.console = &console,
             .shaper = shaper_,
             .spacing = bar_->Style().buttonSpacing,
             .isConsoleKey =
                 Delegate<bool(const ui::KeyChord&)>::CreateRaw(this, &ShellDrawers::IsConsoleKey),
             .onConsoleKey = Delegate<void()>::CreateRaw(this, &ShellDrawers::RunConsoleCommand)});
        !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    consoleInput_ = Move(input.Value());
    return Result<SharedPtr<ui::Element>>::Success(consoleInput_);
}

bool ShellDrawers::IsConsoleKey(const ui::KeyChord& chord) const noexcept {
    if (!commands_) {
        return false;
    }

    const ui::CommandInfo* command = commands_->Definitions().Find(MainFrameConsoleCommand);
    if (command == nullptr) {
        return false;
    }

    const ui::CommandChords chords = commands_->Bindings().Chords(*command);
    return (chords.primary.IsValid() && chords.primary == chord) ||
           (chords.secondary.IsValid() && chords.secondary == chord);
}

void ShellDrawers::RunConsoleCommand() noexcept {
    if (auto cycled = CycleConsole(); !cycled) {
        Log::Warning(LogEditorFramework, "The console command box could not open ({Error})",
                     ErrorCodeName(cycled.Error()));
    }
}

Result<void> ShellDrawers::CycleConsole() noexcept {
    if (!consoleInput_) {
        return Toggle(OutputLogDrawerId);
    }

    if (bar_->IsOpen(OutputLogDrawerId)) {
        (void)bar_->Dismiss();
        return Result<void>::Success();
    }

    if (!consoleInput_->HasInputFocus()) {
        return consoleInput_->FocusInput(true);
    }

    // 콘솔 전 요소로 먼저 돌아간다 — 서랍이 어떻게 닫히든(~·Esc·Alt+~) 그 요소로 초점이 간다.
    consoleInput_->RestoreFocus();
    return bar_->Open(OutputLogDrawerId);
}

Result<void> ShellDrawers::DockInLayout(StringView drawer) noexcept {
    const Entry* entry = Find(drawer);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool wasOpen = panels_.IsOpen(entry->panel.View());
    if (auto opened = panels_.OpenWithAttention(entry->panel.View()); !opened) {
        Log::Warning(LogEditorFramework,
                     "Drawer '{Drawer}' could not open panel '{Panel}' in the layout ({Error})",
                     drawer, entry->panel.View(), ErrorCodeName(opened.Error()));
        return opened;
    }

    if (!wasOpen && entry->source == &outputLog_) {
        const SharedPtr<ui::Element> drawn = entry->content.Lock();
        const SharedPtr<ui::Element> docked = panels_.Content(entry->panel.View());
        const auto* from = drawn ? ui::ElementCast<ui::OutputLog>(drawn.Get()) : nullptr;
        auto* to = docked ? ui::ElementCast<ui::OutputLog>(docked.Get()) : nullptr;
        if (from != nullptr && to != nullptr) {
            if (auto copied = to->CopyFiltersFrom(*from); !copied) {
                Log::Warning(LogEditorFramework,
                             "The Output Log filters could not be copied to the docked panel "
                             "({Error})",
                             ErrorCodeName(copied.Error()));
            }
        }
    }

    (void)bar_->Dismiss();
    return Result<void>::Success();
}

Result<void> ShellDrawers::AttachCommands(ui::Application& app, const ui::CommandSet& mainFrame,
                                          ui::BindingManager& bindings,
                                          const SharedPtr<ui::Element>& scope) noexcept {
    if (commands_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, mainFrame, bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    ShellDrawers* self = this;
    auto mapped = list.Value()->Map(
        MainFrameContentDrawerCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
             if (auto toggled = self->ToggleAssets(); !toggled) {
                 Log::Warning(LogEditorFramework, "The Content Drawer could not open ({Error})",
                              ErrorCodeName(toggled.Error()));
             }
         })});
    if (mapped) {
        mapped = list.Value()->Map(
            MainFrameOutputLogDrawerCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                 if (auto toggled = self->Toggle(OutputLogDrawerId); !toggled) {
                     Log::Warning(LogEditorFramework,
                                  "The Output Log drawer could not open ({Error})",
                                  ErrorCodeName(toggled.Error()));
                 }
             })});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            MainFrameConsoleCommand,
            {.execute = Delegate<void()>::CreateRaw(this, &ShellDrawers::RunConsoleCommand)});
    }

    if (!mapped) {
        return mapped;
    }

    if (auto attached = app.AddWindowCommands(list.Value(), scope); !attached) {
        return attached;
    }

    commands_ = Move(list.Value());
    app_ = &app;
    UpdateOutputLogToolTip();
    auto observed = bindings.AddOnChanged(
        ui::BindingManager::ChangedHandler::CreateRaw(this, &ShellDrawers::UpdateOutputLogToolTip));
    if (!observed) {
        Log::Warning(LogEditorFramework,
                     "The Output Log button cannot follow shortcut changes ({Error})",
                     ErrorCodeName(observed.Error()));
        return Result<void>::Success();
    }

    bindings_ = &bindings;
    bindingsChanged_ = observed.Value();
    return Result<void>::Success();
}

void ShellDrawers::UpdateOutputLogToolTip() noexcept {
    ui::Button* button = bar_->FindButton(OutputLogDrawerId);
    if (button == nullptr || !commands_) {
        return;
    }

    Text toolTip = OutputLogDrawerToolTipText;
    const auto addKey = [&](const ui::CommandInfo* command, const Text& line) noexcept {
        const ui::KeyChord chord =
            command != nullptr ? commands_->Bindings().Chords(*command).primary : ui::KeyChord{};
        auto key =
            chord.IsValid() ? ui::KeyChordText(chord) : Result<Text>::Failure(ErrorCode::NotFound);
        if (key) {
            // 단축키를 뺀 명령은 줄을 두지 않는다.
            toolTip = Text::Format(ToolTipLinesText,
                                   {{"Text", Move(toolTip)},
                                    {"Line", Text::Format(line, {{"Key", Move(key.Value())}})}});
        }
    };
    if (consoleInput_) {
        addKey(commands_->Definitions().Find(MainFrameConsoleCommand), OutputLogConsoleKeyText);
    }

    addKey(commands_->Definitions().Find(MainFrameOutputLogDrawerCommand), OutputLogToggleKeyText);
    if (auto set = ui::SetTextToolTip(*button, allocator_, shaper_, toolTip); !set) {
        Log::Warning(LogEditorFramework,
                     "The Output Log button tooltip could not be updated ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void ShellDrawers::ReleaseContents() noexcept {
    bar_->ReleaseContents();
}

StringView ShellDrawers::AssetsDrawer() const noexcept {
    return assets_ != nullptr ? assets_->id.View() : StringView();
}

SharedPtr<ui::Element> ShellDrawers::PanelContent(StringView drawer) const noexcept {
    const Entry* entry = Find(drawer);
    return entry != nullptr ? entry->content.Lock() : SharedPtr<ui::Element>();
}

SharedPtr<ui::Element> ShellDrawers::DockButton(StringView drawer) const noexcept {
    const Entry* entry = Find(drawer);
    if (entry == nullptr) {
        return SharedPtr<ui::Element>();
    }

    const SharedPtr<ui::Element> focusDocked = entry->focusDocked.Lock();
    return focusDocked && panels_.IsOpen(entry->panel.View()) ? focusDocked : entry->dock.Lock();
}

ShellDrawers::Entry* ShellDrawers::Find(StringView drawer) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == drawer) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<SharedPtr<ui::Element>> ShellDrawers::MakeContent(Entry& entry) noexcept {
    auto dock = MakeDockBar(entry);
    if (!dock) {
        return dock;
    }

    // 서랍 전용 패널 내용이다(독 탭과 별개 — 앞에 내기는 이 서랍 열기).
    auto content =
        panels_.MakeContent(entry.panel.View(), allocator_, this, entry.id.View(), dock.Value());
    if (!content) {
        return content;
    }

    // 내용이 단추를 자기 도구 줄에 넣었다(UE Content Browser·Output Log 서랍과 같은 자리).
    if (dock.Value()->Parent() != nullptr) {
        entry.content = WeakPtr<ui::Element>(content.Value());
        return content;
    }

    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    Result<void> added = column.Value()->TryAddSlot(
        dock.Value(), ui::StackSlot{.alignment = ui::StackAlignment::End});
    if (added) {
        const float gap = bar_->Style().buttonSpacing * ShellDrawerHeaderGapScale;
        added = column.Value()->TryAddSlot(
            content.Value(),
            ui::StackSlot{.rule = ui::StackSizeRule::Fill, .weight = 1.0f, .before = gap});
    }

    if (!added) {
        return Result<SharedPtr<ui::Element>>::Failure(added.Error());
    }

    entry.content = WeakPtr<ui::Element>(content.Value());
    return Result<SharedPtr<ui::Element>>::Success(column.Value());
}

Result<SharedPtr<ui::Button>> ShellDrawers::MakeDockButton(const Entry& entry,
                                                           ui::VectorImageKey icon,
                                                           const Text& name,
                                                           const Text& description) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!image || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(!image ? image.Error() : button.Error());
    }

    image.Value()->SetDesiredSize(DockButtonIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);

    ShellDrawers* self = this;
    const Entry* target = &entry;
    Result<void> built = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, DockButtonIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct(
            {.content = image.Value(),
             .contentPadding = DockButtonContentPadding,
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda(
                 [self, target]() noexcept { (void)self->DockInLayout(target->id.View()); }),
             .focusable = false});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built =
            ui::SetTextToolTip(*button.Value(), allocator_, shaper_,
                               ToolTipLinesText.Format({{"Text", name}, {"Line", description}}));
    }

    return built ? Move(button) : Result<SharedPtr<ui::Button>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> ShellDrawers::MakeDockBar(Entry& entry) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto dock = MakeDockButton(entry, DockInLayoutIcon, DockInLayoutText, DockInLayoutToolTipText);
    if (!row || !dock) {
        return Result<SharedPtr<ui::Element>>::Failure(!row ? row.Error() : dock.Error());
    }

    const auto place = [&row](const SharedPtr<ui::Button>& button) noexcept {
        return row.Value()->TryAddSlot(button, {.alignment = ui::StackAlignment::Center});
    };
    Result<void> built = place(dock.Value());
    if (built && entry.source == &outputLog_) {
        auto focus =
            MakeDockButton(entry, FocusOnDockedIcon, FocusOnDockedText, FocusOnDockedToolTipText);
        built = focus ? place(focus.Value()) : Result<void>::Failure(focus.Error());
        // 두 단추는 자리를 나눠 쓴다. 다른 창에서 패널을 여닫아도 다음 프레임에 따라간다.
        const auto showWhen = [this, target = &entry](bool docked) noexcept {
            return Delegate<ui::Visibility()>::CreateLambda([this, target, docked]() noexcept {
                return panels_.IsOpen(target->panel.View()) == docked ? ui::Visibility::Visible
                                                                      : ui::Visibility::Collapsed;
            });
        };
        if (built) {
            built = dock.Value()->BindVisibility(showWhen(false));
        }

        if (built) {
            built = focus.Value()->BindVisibility(showWhen(true));
        }

        if (built) {
            entry.focusDocked = WeakPtr<ui::Element>(focus.Value());
        }
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    entry.dock = WeakPtr<ui::Element>(dock.Value());
    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

} // namespace rocks::editor
