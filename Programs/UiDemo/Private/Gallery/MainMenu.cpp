#include "MainMenu.h"

#include "../DemoLog.h"
#include "GalleryWindow.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

// View > Density 라디오 항목이다(42.6절 프리셋).
struct DensityChoice {
    StringView label;
    StyleDensity density;
};

constexpr DensityChoice DensityChoices[] = {{"Compact", StyleDensity::Compact},
                                            {"Default", StyleDensity::Default},
                                            {"Comfortable", StyleDensity::Comfortable}};

} // namespace

Result<void> ApplyGalleryDensity(GalleryContext& context, Application& app,
                                 StyleDensity density) noexcept {
    const SharedPtr<StyleRegistry>& registry = app.GetStyleRegistry();
    if (!registry) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto rebuilt =
        RebuildStandardStyles(context.allocator, *registry, DensityStyleMetrics(density));
    if (rebuilt) {
        context.density = density;
    }

    return rebuilt;
}

namespace {

// 갤러리 메뉴 명령 ID 영역이다.
constexpr uint64 GalleryMenuDomain = 0x47414C4C4D454E55ull;

enum class MenuCommand : uint64 {
    New = 1,
    Open,
    Save,
    SaveAll,
    Exit,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    Preferences,
    Fullscreen,
    Documentation,
    About
};

Guid CommandId(MenuCommand command) noexcept {
    return {GalleryMenuDomain, static_cast<uint64>(command)};
}

// 명령 정의 문구는 Loc이다(Docs/Design/Localization 9.2c절 — 메뉴·단축키 표가 창의 언어를 따른다).
struct CommandSpec {
    MenuCommand command;
    TextLiteral label;
    TextLiteral description;
    KeyChord chord;
};

// 메뉴 항목 아이콘이다(Engine/Content/Ui/Icons/Common).
constexpr VectorImageKey NewIcon = VectorImageKey::FromPath("Common/File");
constexpr VectorImageKey OpenIcon = VectorImageKey::FromPath("Common/FolderOpen");
constexpr VectorImageKey SaveIcon = VectorImageKey::FromPath("Common/Save");
constexpr VectorImageKey UndoIcon = VectorImageKey::FromPath("Common/Undo");
constexpr VectorImageKey RedoIcon = VectorImageKey::FromPath("Common/Redo");
constexpr VectorImageKey CutIcon = VectorImageKey::FromPath("Common/Cut");
constexpr VectorImageKey CopyIcon = VectorImageKey::FromPath("Common/Copy");
constexpr VectorImageKey PasteIcon = VectorImageKey::FromPath("Common/Paste");
constexpr VectorImageKey SettingsIcon = VectorImageKey::FromPath("Common/Settings");
constexpr VectorImageKey InfoIcon = VectorImageKey::FromPath("Common/Info");

// 최근 레벨 견본 수다 — 창 높이를 넘겨 메뉴 스크롤(R9)을 보인다.
constexpr usize RecentLevelCount = 40;

// 데모 명령은 실행을 로그로 남긴다(편집기가 붙으면 실제 동작으로 바뀐다).
Delegate<void()> LogCommand(StringView label) noexcept {
    return Delegate<void()>::CreateLambda(
        [label]() noexcept { Log::Info(LogUiDemo, "Menu command: {Command}", label); });
}

} // namespace

Result<SharedPtr<MenuBar>> BuildMainMenu(GalleryContext& context, Application& app,
                                         CommandSet& definitions, CommandList& commands,
                                         platform::Window& window,
                                         const SharedPtr<DockManager>& area,
                                         const SharedPtr<DockManager>& layoutDock,
                                         Delegate<void()>* openProjectSettings) noexcept {
    Allocator& allocator = context.allocator;
    // 명령 정의(UE UI_COMMAND — 라벨·설명·기본 단축키)다.
    const CommandSpec specs[] = {
        {MenuCommand::New,
         Loc("UiDemo.Menu.NewLevel", "New Level"),
         Loc("UiDemo.Menu.NewLevelToolTip", "Creates a new level"),
         {.key = input::Key::N, .control = true}},
        {MenuCommand::Open,
         Loc("UiDemo.Menu.OpenLevel", "Open Level..."),
         Loc("UiDemo.Menu.OpenLevelToolTip", "Opens a level"),
         {.key = input::Key::O, .control = true}},
        {MenuCommand::Save,
         Loc("UiDemo.Menu.SaveLevel", "Save Current Level"),
         Loc("UiDemo.Menu.SaveLevelToolTip", "Saves the current level"),
         {.key = input::Key::S, .control = true}},
        {MenuCommand::SaveAll,
         Loc("UiDemo.Menu.SaveAll", "Save All"),
         Loc("UiDemo.Menu.SaveAllToolTip", "Saves all unsaved levels and assets"),
         {.key = input::Key::S, .shift = true, .control = true}},
        {MenuCommand::Exit,
         Loc("UiDemo.Menu.Exit", "Exit"),
         Loc("UiDemo.Menu.ExitToolTip", "Closes the gallery"),
         {}},
        {MenuCommand::Undo,
         Loc("UiDemo.Menu.Undo", "Undo"),
         Loc("UiDemo.Menu.UndoToolTip", "Undoes the last action"),
         {.key = input::Key::Z, .control = true}},
        {MenuCommand::Redo,
         Loc("UiDemo.Menu.Redo", "Redo"),
         Loc("UiDemo.Menu.RedoToolTip", "Redoes the last undone action"),
         {.key = input::Key::Y, .control = true}},
        {MenuCommand::Cut,
         Loc("UiDemo.Menu.Cut", "Cut"),
         Loc("UiDemo.Menu.CutToolTip", "Cuts the selection"),
         {.key = input::Key::X, .control = true}},
        {MenuCommand::Copy,
         Loc("UiDemo.Menu.Copy", "Copy"),
         Loc("UiDemo.Menu.CopyToolTip", "Copies the selection"),
         {.key = input::Key::C, .control = true}},
        {MenuCommand::Paste,
         Loc("UiDemo.Menu.Paste", "Paste"),
         Loc("UiDemo.Menu.PasteToolTip", "Pastes the clipboard"),
         {.key = input::Key::V, .control = true}},
        {MenuCommand::Preferences,
         Loc("UiDemo.Menu.Preferences", "Editor Preferences..."),
         Loc("UiDemo.Menu.PreferencesToolTip", "Opens the editor preferences"),
         {}},
        {MenuCommand::Fullscreen,
         Loc("UiDemo.Menu.Fullscreen", "Enable Fullscreen"),
         Loc("UiDemo.Menu.FullscreenToolTip", "Expands the window across the entire monitor"),
         {.key = input::Key::F11, .shift = true}},
        {MenuCommand::Documentation,
         Loc("UiDemo.Menu.Documentation", "Documentation"),
         Loc("UiDemo.Menu.DocumentationToolTip", "Opens the documentation (offline)"),
         {}},
        {MenuCommand::About,
         Loc("UiDemo.Menu.About", "About Rocks UI Gallery"),
         Loc("UiDemo.Menu.AboutToolTip", "Shows information about the gallery"),
         {}}};
    for (const CommandSpec& spec : specs) {
        auto added = definitions.Add(CommandId(spec.command), spec.label, spec.description,
                                     {.primary = spec.chord, .secondary = {}});
        if (!added) {
            return Result<SharedPtr<MenuBar>>::Failure(added.Error());
        }

        CommandAction action;
        switch (spec.command) {
        case MenuCommand::Exit:
            action.execute =
                Delegate<void()>::CreateLambda([&window]() noexcept { window.RequestClose(); });
            break;
        case MenuCommand::Fullscreen:
            action.execute = Delegate<void()>::CreateLambda([&window]() noexcept {
                const bool windowed = window.GetWindowMode() == platform::WindowMode::Windowed;
                (void)window.SetWindowMode(windowed ? platform::WindowMode::WindowedFullscreen
                                                    : platform::WindowMode::Windowed);
            });
            action.isChecked = Delegate<bool()>::CreateLambda([&window]() noexcept {
                return window.GetWindowMode() != platform::WindowMode::Windowed;
            });
            break;
        case MenuCommand::Documentation:
            // 비활성 항목 견본이다(문서가 없는 오프라인 데모).
            action.execute = LogCommand(spec.label.Source());
            action.canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
            break;
        default:
            action.execute = LogCommand(spec.label.Source());
            break;
        }

        auto mapped = commands.Map(CommandId(spec.command), Move(action));
        if (!mapped) {
            return Result<SharedPtr<MenuBar>>::Failure(mapped.Error());
        }
    }

    GalleryContext* target = &context;
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (!shaper) {
        return Result<SharedPtr<MenuBar>>::Failure(shaper.Error());
    }

    auto menuContext = SharedPtr<MenuContext>::TryMake(
        allocator, allocator, app,
        MenuLabelFactory::CreateLambda(
            [target, shaper = shaper.Value()](const Text& text, const FontStyle& font) noexcept {
                return MakeStyledLabel(target->allocator, shaper, text, font);
            }));
    if (!menuContext) {
        return Result<SharedPtr<MenuBar>>::Failure(menuContext.Error());
    }

    auto bar = SharedPtr<MenuBar>::TryMake(allocator, allocator, menuContext.Value());
    if (!bar) {
        return bar;
    }

    CommandList* list = &commands;
    const auto command = [list](MenuBuilder& menu, MenuCommand id, VectorImageKey icon = {},
                                MenuCheckKind check = MenuCheckKind::None) noexcept {
        menu.AddCommand(CommandId(id), *list, check, icon);
    };

    auto added = bar.Value()->AddMenu(
        Text::FromValue("File"),
        MenuFill::CreateLambda([command, list](MenuBuilder& menu) noexcept -> Result<void> {
            menu.BeginSection(Text::FromValue("Level"));
            command(menu, MenuCommand::New, NewIcon);
            command(menu, MenuCommand::Open, OpenIcon);
            // 최근 파일 하위 메뉴(데모 목록 — 창보다 길어 스크롤한다).
            menu.AddSubMenu(
                Text::FromValue("Recent Levels"),
                MenuFill::CreateLambda([](MenuBuilder& recent) noexcept -> Result<void> {
                    constexpr StringView Levels[] = {"Level_00", "Level_01", "Level_02", "Level_03",
                                                     "Level_04", "Level_05", "Level_06", "Level_07",
                                                     "Level_08", "Level_09"};
                    constexpr StringView Areas[] = {"Forest", "Desert", "Harbor", "Castle"};
                    for (usize i = 0; i < RecentLevelCount; ++i) {
                        const StringView name = i < 10 ? Levels[i] : Areas[i % 4];
                        recent.AddEntry(Text::FromValue(name), {.execute = LogCommand(name)});
                    }

                    recent.AddSeparator();
                    recent.AddEntry(
                        Text::FromValue("Clear Recent Levels"),
                        {.execute = LogCommand("Clear Recent Levels"),
                         .toolTip = Text::FromValue("Removes every level from this list")});
                    return Result<void>::Success();
                }));
            menu.BeginSection(Text::FromValue("Save"));
            command(menu, MenuCommand::Save, SaveIcon);
            command(menu, MenuCommand::SaveAll);
            menu.BeginSection();
            // Alt+F4는 OS가 닫으므로 표시만 한다(명령으로 묶으면 닫기 요청이 두 번 간다).
            menu.AddEntry(Text::FromValue("Exit"),
                          {.execute = Delegate<void()>::CreateLambda([list]() noexcept {
                               (void)list->Execute(CommandId(MenuCommand::Exit));
                           }),
                           .toolTip = Text::FromValue("Closes the gallery")},
                          {.key = input::Key::F4, .alt = true});
            return Result<void>::Success();
        }));
    if (added) {
        added = bar.Value()->AddMenu(
            Text::FromValue("Edit"),
            MenuFill::CreateLambda([command](MenuBuilder& menu) noexcept -> Result<void> {
                command(menu, MenuCommand::Undo, UndoIcon);
                command(menu, MenuCommand::Redo, RedoIcon);
                menu.AddSeparator();
                command(menu, MenuCommand::Cut, CutIcon);
                command(menu, MenuCommand::Copy, CopyIcon);
                command(menu, MenuCommand::Paste, PasteIcon);
                menu.AddSeparator();
                command(menu, MenuCommand::Preferences, SettingsIcon);
                return Result<void>::Success();
            }));
    }

    if (added) {
        const DockManager* tabs = area.Get();
        DockManager* activate = area.Get();
        DockManager* layout = layoutDock.Get();
        // 붙잡는 값이 Delegate 내부 저장 한도를 넘으므로 갤러리 allocator에 둔다.
        auto viewFill = MenuFill::TryCreateLambda(
            context.allocator,
            [command, tabs, activate, openProjectSettings, layout, target,
             app = &app](MenuBuilder& menu) noexcept -> Result<void> {
                menu.BeginSection(Text::FromValue("Settings"));
                menu.AddEntry(
                    Text::FromValue("Project Settings..."),
                    {.execute = Delegate<void()>::CreateLambda([openProjectSettings]() noexcept {
                         if (openProjectSettings) {
                             openProjectSettings->ExecuteIfBound();
                         }
                     })});
                // 탭 항목은 그 탭을 앞으로 가져온다(라디오 — 지금 앞에 있는 탭).
                menu.BeginSection(Text::FromValue("Tabs"));
                for (StringView id : GalleryWindow::TopLevelTabs) {
                    menu.AddEntry(Text::FromValue(id),
                                  {.execute = Delegate<void()>::CreateLambda(
                                       [activate, id]() noexcept { (void)activate->OpenTab(id); }),
                                   .isChecked = Delegate<bool()>::CreateLambda(
                                       [tabs, id]() noexcept { return tabs->IsActive(id); }),
                                   .check = MenuCheckKind::Radio});
                }

                menu.BeginSection(Text::FromValue("Layout Demo Panels"));
                constexpr StringView layoutTabs[] = {"Viewport", "Outliner", "Details",
                                                     "Output Log", "Content"};
                for (StringView id : layoutTabs) {
                    menu.AddEntry(Text::FromValue(id),
                                  {.execute = Delegate<void()>::CreateLambda([activate, layout,
                                                                              id]() noexcept {
                                       if (activate->OpenTab(GalleryWindow::LayoutTab) && layout) {
                                           (void)layout->OpenTab(id);
                                       }
                                   })});
                }

                menu.BeginSection(Text::FromValue("Window"));
                command(menu, MenuCommand::Fullscreen, {}, MenuCheckKind::Check);
                // 밀도는 라디오다(42.7절 UWS5 — 모든 창의 여백이 함께 바뀐다).
                menu.BeginSection(Text::FromValue("Density"));
                for (const DensityChoice& choice : DensityChoices) {
                    const StyleDensity density = choice.density;
                    menu.AddEntry(
                        Text::FromValue(choice.label),
                        {.execute = Delegate<void()>::CreateLambda([target, app,
                                                                    density]() noexcept {
                             if (auto applied = ApplyGalleryDensity(*target, *app, density);
                                 !applied) {
                                 Log::Warning(LogUiDemo,
                                              "The gallery density could not be changed: {Error}",
                                              ErrorCodeName(applied.Error()));
                             }
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda(
                             [target, density]() noexcept { return target->density == density; }),
                         .check = MenuCheckKind::Radio});
                }

                return Result<void>::Success();
            });
        if (viewFill) {
            added = bar.Value()->AddMenu(Text::FromValue("View"), Move(viewFill.Value()));
        } else {
            added = Result<void>::Failure(viewFill.Error());
        }
    }

    if (added) {
        added = bar.Value()->AddMenu(
            Text::FromValue("Help"),
            MenuFill::CreateLambda([command](MenuBuilder& menu) noexcept -> Result<void> {
                command(menu, MenuCommand::Documentation);
                menu.AddSeparator();
                command(menu, MenuCommand::About, InfoIcon);
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->RegisterAccelerators();
    }

    if (!added) {
        return Result<SharedPtr<MenuBar>>::Failure(added.Error());
    }

    return bar;
}

} // namespace rocks::ui::gallery
