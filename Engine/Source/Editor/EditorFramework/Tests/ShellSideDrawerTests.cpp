#include "../Private/Shell/ShellSideDrawer.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/SideDrawerSettings.generated.h>
#include <EditorBackend/Documents/SideDrawerSettings.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <Localization/Loc.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiCore/CursorService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 창 오른쪽의 옆 칸 시험이다(Docs/Design/RocksStrata 20.13절): 여는 순서, 창을 옮겨도 같은 내용,
// 탭과 오가며 같은 내용, 닫기와 빼기, 창이 닫히면 주 창으로, 저장하고 되살리기, 단추를 받지 않는
// 내용, 명령, 커서 밑의 것 묻기.
using namespace rocks;

namespace shell_side_drawer_tests_file {

using editor::PanelContentFactory;
using editor::PanelContext;
using editor::PanelRegistry;
using editor::ShellExtensions;
using editor::ShellSideDrawer;
using editor::SideDrawerSettings;

namespace {

constexpr StringView LevelId = "Level";
constexpr StringView ChatId = "Chat";
constexpr StringView NotesId = "Notes";
constexpr float ChatWidth = 480;
constexpr float NotesWidth = 400;
constexpr Vec2 WindowSize{1400, 700};
constexpr ContextId SideContext{0x534944455061ull, 1};
constexpr TextLiteral PanelName = Loc("ShellSideDrawerTests.Panel", "Test Panel");
constexpr TextLiteral ButtonName = Loc("ShellSideDrawerTests.Button", "Bake");
constexpr TextLiteral GroupName = Loc("ShellSideDrawerTests.Group", "Lighting");

// 글자를 그리지 않는 셰이퍼다(이 시험은 자리만 본다).
class PlainShaper final : public ui::TextShaper {
public:
    Result<void> Shape(ui::TextLabel& label, const Text&, float size) noexcept override {
        return label.SetShapedText({}, {}, {}, size, false);
    }
};

class WindowProbe final : public ui::CursorService {
public:
    WindowProbe() noexcept = default;

    Result<void> LockPointer(Vec2) noexcept override {
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2) noexcept override {
    }

    bool IsWindowActive() const noexcept override {
        return active;
    }

    bool active = false;
};

// 창 하나다. 내용은 빈 틀이다.
struct TestWindow {
    explicit TestWindow(Allocator& allocator) noexcept : app(allocator) {
    }

    bool Make(Allocator& allocator, const SharedPtr<ui::Element>& content) noexcept {
        auto madeArea = SharedPtr<ui::SideDrawerArea>::TryMake(allocator, allocator);
        auto madeCursor = SharedPtr<WindowProbe>::TryMake(allocator);
        if (!madeArea || !madeCursor) {
            return false;
        }

        area = madeArea.Value();
        cursor = madeCursor.Value();
        app.SetRoot(area);
        return app.SetCursorService(cursor) && area->SetContent(content) && Step();
    }

    bool Step() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(WindowSize, {}), 1));
    }

    ui::Application app;
    SharedPtr<ui::SideDrawerArea> area;
    SharedPtr<WindowProbe> cursor;
};

struct SideScene {
    SideScene() noexcept
        : main(allocator), other(allocator), extensions(allocator), commands(allocator),
          bindings(allocator) {
    }

    ~SideScene() {
        if (side) {
            side->StopSaving();
        }

        extensions.Detach();
        if (panels) {
            panels->SetSideHost(nullptr);
        }
    }

    bool Start(bool addWindows = true) noexcept {
        auto dock = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
        auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        auto plain = SharedPtr<PlainShaper>::TryMake(allocator);
        if (!dock || !frame || !plain ||
            !commands.Add(editor::MainFrameSidePanelCommand, PanelName, PanelName,
                          {.primary = {.key = input::Key::F1, .alt = true}, .secondary = {}}) ||
            !commands.Add(editor::MainFrameExplainCommand, PanelName, PanelName,
                          {.primary = {.key = input::Key::F1}, .secondary = {}}) ||
            !bindings.Register(commands)) {
            return false;
        }

        docks = dock.Value();
        shaper = plain.Value();
        if (!main.Make(allocator, docks) || !other.Make(allocator, frame.Value())) {
            return false;
        }

        Allocator* labels = &allocator;
        SharedPtr<ui::TextShaper> labelShaper = shaper;
        auto registry = UniquePtr<PanelRegistry>::TryMake(
            allocator, allocator, *docks,
            editor::PanelLabelFactory::CreateLambda(
                [labels, labelShaper](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, labelShaper, text, style);
                }),
            editor::PanelServices{.shaper = shaper});
        if (!registry) {
            return false;
        }

        panels = Move(registry.Value());
        auto drawer = UniquePtr<ShellSideDrawer>::TryMake(allocator, allocator, *panels, extensions,
                                                          commands, bindings, shaper);
        if (!drawer) {
            return false;
        }

        side = Move(drawer.Value());
        panels->SetSideHost(side.Get());
        extensions.Attach(*panels);
        if (addWindows &&
            (!side->AddWindow(
                 {.app = &main.app, .area = main.area, .scope = {}, .reveal = {}, .title = {}}) ||
             !side->AddWindow({.app = &other.app,
                               .area = other.area,
                               .scope = {},
                               .reveal = {},
                               .title = {}}))) {
            return false;
        }

        return RegisterPanel(LevelId, 0) && panels->Open(LevelId) &&
               RegisterPanel(ChatId, ChatWidth) && RegisterPanel(NotesId, NotesWidth);
    }

    bool RegisterPanel(StringView id, float width) noexcept {
        return static_cast<bool>(panels->Register(
            {.id = id,
             .displayName = PanelName,
             .owner = "Tests",
             .makeContent = PanelContentFactory::CreateRaw(this, &SideScene::MakeContent),
             .side = {.width = width, .minWidth = 320}}));
    }

    Result<SharedPtr<ui::Element>> MakeContent(const PanelContext& context) noexcept {
        ++made;
        auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
        }

        if (takesButtons && context.barEnd) {
            if (auto added = frame.Value()->TryAddChild(context.barEnd); !added) {
                return Result<SharedPtr<ui::Element>>::Failure(added.Error());
            }
        }

        return Result<SharedPtr<ui::Element>>::Success(frame.Value());
    }

    void Use(TestWindow& window) noexcept {
        main.cursor->active = &window == &main;
        other.cursor->active = &window == &other;
    }

    SystemAllocator allocator;
    TestWindow main;
    TestWindow other;
    ShellExtensions extensions;
    ui::CommandSet commands;
    ui::BindingManager bindings;
    SharedPtr<ui::DockManager> docks;
    SharedPtr<ui::TextShaper> shaper;
    UniquePtr<PanelRegistry> panels;
    UniquePtr<ShellSideDrawer> side;
    uint32 made = 0;
    bool takesButtons = true;
};

// 옆 칸 설정이 든 문맥이다.
struct SettingsScene {
    SettingsScene() noexcept : types(allocator), registration(types, allocator), names(allocator) {
    }

    bool Start() noexcept {
        if (!names.Initialize()) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        auto registry =
            UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types, SideContext, options);
        if (!registry || !generated::EditorBackend::RegisterModuleTypes(registration)) {
            return false;
        }

        objects = Move(registry.Value());
        auto context = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, *objects,
                                                                 config::ConfigContextOptions{});
        if (!context) {
            return false;
        }

        config = Move(context.Value());
        return config->Initialize() && config->RegisterSettings<SideDrawerSettings>() &&
               config->Sync();
    }

    ~SettingsScene() {
        config.Reset();
        if (objects) {
            CHECK(objects->Shutdown(objects->OwnerAccess()));
            objects.Reset();
        }

        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    const SideDrawerSettings& Values() const noexcept {
        return *static_cast<const SideDrawerSettings*>(
            config->FindSettings(GeneratedType<SideDrawerSettings>::Id()));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

TEST(PanelRegistry_SidePanelOpensBesideTheLayout) {
    SideScene scene;
    REQUIRE(scene.Start());
    PanelRegistry& panels = *scene.panels;
    REQUIRE(panels.Open(ChatId));
    // 탭이 아니라 주 창의 옆 칸이고, 열려 있는 패널이다.
    CHECK(!scene.docks->IsOpen(ChatId) && panels.IsOpen(ChatId));
    CHECK(scene.side->OpenArea() == scene.main.area.Get());
    const SharedPtr<ui::Element> chat = panels.Content(ChatId);
    REQUIRE(chat);
    CHECK(scene.main.area->Side() == chat && scene.made == 2);
    CHECK(scene.main.area->Width() == ChatWidth);
    // 머리 줄이 내용 위에 있고, 창을 옮기면 함께 간다.
    const SharedPtr<ui::Element> head = scene.main.area->Head();
    REQUIRE(head && scene.main.Step());
    CHECK(head->GetGeometry().size.y > 0);
    CHECK(chat->GetGeometry().size.y == WindowSize.y - head->GetGeometry().size.y);
    // 다시 열어도 새로 만들지 않는다.
    REQUIRE(panels.Open(ChatId));
    CHECK(scene.made == 2);

    // 다른 창을 쓰는 중이면 만든 내용이 그 창으로 간다.
    scene.Use(scene.other);
    CHECK(!panels.IsShownInUsedWindow(ChatId));
    REQUIRE(panels.Open(ChatId));
    CHECK(scene.side->OpenArea() == scene.other.area.Get());
    CHECK(scene.other.area->Side() == chat && !scene.main.area->Side() && scene.made == 2);
    CHECK(scene.other.area->Head() == head && !scene.main.area->Head());
    CHECK(panels.IsShownInUsedWindow(ChatId));

    // 옆 칸은 하나다. 다른 패널을 열면 앞 패널은 닫힌다.
    REQUIRE(panels.Open(NotesId));
    CHECK(panels.IsOpen(NotesId) && !panels.IsOpen(ChatId));
    CHECK(chat->Parent() == nullptr && scene.other.area->Width() == NotesWidth);

    REQUIRE(panels.Close(NotesId));
    CHECK(!panels.IsOpen(NotesId) && !scene.other.area->Side());
    CHECK(panels.Close(NotesId).Error() == ErrorCode::NotFound);

    // 빼거나 모듈이 내려가도 옆 칸이 빈다.
    REQUIRE(panels.Open(NotesId));
    REQUIRE(panels.Unregister(NotesId));
    CHECK(!scene.other.area->Side());
    REQUIRE(panels.Open(ChatId));
    panels.CloseOwner("Tests");
    CHECK(!scene.other.area->Side() && !panels.IsOpen(ChatId));
}

TEST(PanelRegistry_SidePanelWithoutAWindowIsATab) {
    SideScene scene;
    REQUIRE(scene.Start(false));
    REQUIRE(scene.panels->Open(ChatId));
    CHECK(scene.docks->IsOpen(ChatId));
}

TEST(PanelRegistry_SidePanelMovesToATabAndBack) {
    SideScene scene;
    REQUIRE(scene.Start());
    PanelRegistry& panels = *scene.panels;
    CHECK(panels.MoveToTab(ChatId).Error() == ErrorCode::NotFound);
    CHECK(panels.MoveToSide(LevelId).Error() == ErrorCode::Unsupported);
    REQUIRE(panels.Open(ChatId));
    const SharedPtr<ui::Element> chat = panels.Content(ChatId);
    const uint32 made = scene.made;

    // 내용은 그대로 옮겨 간다.
    REQUIRE(panels.MoveToTab(ChatId));
    CHECK(scene.docks->IsOpen(ChatId) && !scene.main.area->Side());
    CHECK(panels.Content(ChatId) == chat && scene.made == made);
    CHECK(chat->Parent() != nullptr);
    // 닫았다 열어도 고른 자리다.
    REQUIRE(panels.Close(ChatId));
    REQUIRE(panels.Open(ChatId));
    CHECK(scene.docks->IsOpen(ChatId) && scene.made == made + 1);

    const SharedPtr<ui::Element> tab = panels.Content(ChatId);
    REQUIRE(panels.MoveToSide(ChatId));
    CHECK(!scene.docks->IsOpen(ChatId) && scene.main.area->Side() == tab);
    CHECK(scene.made == made + 1);
    REQUIRE(panels.Close(ChatId));
    REQUIRE(panels.Open(ChatId));
    CHECK(!scene.docks->IsOpen(ChatId) && scene.main.area->Side());
}

TEST(PanelRegistry_SidePanelButtonsGetARowWhenTheContentIgnoresThem) {
    SideScene scene;
    scene.takesButtons = false;
    REQUIRE(scene.Start());
    PanelRegistry& panels = *scene.panels;
    REQUIRE(panels.Open(ChatId));
    const SharedPtr<ui::Element> chat = panels.Content(ChatId);
    REQUIRE(chat && chat->Parent() != nullptr);
    // 칸에는 단추 줄과 내용을 묶은 것이 들고, 옮길 때도 함께 간다. 옆 칸에서는 줄의 자리가 없다.
    const SharedPtr<ui::Element> column = scene.main.area->Side();
    CHECK(column != chat && chat->Parent() == column.Get() && column->ChildCount() == 2);
    REQUIRE(scene.main.Step());
    CHECK(chat->GetGeometry().size.y == column->GetGeometry().size.y);
    REQUIRE(panels.MoveToTab(ChatId));
    REQUIRE(scene.main.Step());
    CHECK(chat->GetGeometry().size.y < column->GetGeometry().size.y);
    // 옆 칸으로 돌아가면 줄이 접히고, 접혔던 줄은 탭에서 다시 나타난다.
    REQUIRE(panels.MoveToSide(ChatId));
    REQUIRE(scene.main.Step());
    CHECK(chat->GetGeometry().size.y == column->GetGeometry().size.y);
    REQUIRE(panels.MoveToTab(ChatId));
    REQUIRE(scene.main.Step());
    CHECK(chat->GetGeometry().size.y < column->GetGeometry().size.y);
    CHECK(panels.Content(ChatId) == chat && chat->Parent() == column.Get());
    CHECK(scene.docks->IsOpen(ChatId) && column->Parent() != nullptr);
}

TEST(PanelRegistry_SidePanelReturnsToTheMainWindowWhenItsWindowCloses) {
    SideScene scene;
    REQUIRE(scene.Start());
    PanelRegistry& panels = *scene.panels;
    scene.Use(scene.other);
    REQUIRE(panels.Open(ChatId));
    const SharedPtr<ui::Element> chat = panels.Content(ChatId);
    scene.side->RemoveWindow(*scene.other.area);
    CHECK(!scene.other.area->Side() && scene.main.area->Side() == chat);
    CHECK(panels.IsOpen(ChatId));
    // 뺀 창은 더 쓰지 않는다.
    REQUIRE(panels.Close(ChatId));
    REQUIRE(panels.Open(ChatId));
    CHECK(scene.side->OpenArea() == scene.main.area.Get());
    // 주 창까지 빠지면 닫힌다.
    scene.side->RemoveWindow(*scene.main.area);
    CHECK(!panels.IsOpen(ChatId) && !scene.main.area->Side());
}

TEST(PanelRegistry_SidePanelIsRememberedInTheSettings) {
    SettingsScene settings;
    REQUIRE(settings.Start());
    {
        SideScene scene;
        REQUIRE(scene.Start());
        scene.side->AttachSettings(*settings.config);
        scene.side->Restore();
        CHECK(!scene.panels->IsOpen(ChatId));
        REQUIRE(scene.panels->Open(ChatId));
        CHECK(settings.Values().openPanel.View() == ChatId);
        REQUIRE(scene.panels->Open(NotesId));
        REQUIRE(scene.panels->MoveToTab(NotesId));
        CHECK(settings.Values().openPanel.IsEmpty());
        REQUIRE(settings.Values().tabPanels.Size() == 1);
        CHECK(settings.Values().tabPanels[0].View() == NotesId);
        REQUIRE(scene.panels->Open(ChatId));

        // 끌어 바꾼 폭이다.
        REQUIRE(scene.main.Step());
        const SharedPtr<ui::Element> chat = scene.panels->Content(ChatId);
        const Vec2 edge{chat->GetGeometry().render.Apply({}).x - 1, 300};
        REQUIRE(scene.main.app.RoutePointer({ui::PointerEventType::Down, edge}));
        REQUIRE(scene.main.app.RoutePointer({ui::PointerEventType::Move, {edge.x - 60, edge.y}}));
        REQUIRE(scene.main.Step());
        REQUIRE(scene.main.app.RoutePointer({ui::PointerEventType::Up, {edge.x - 60, edge.y}}));
        CHECK(settings.Values().width == ChatWidth + 60);
        // 셸이 끝나며 닫히는 것은 남기지 않는다.
        scene.side->StopSaving();
        REQUIRE(scene.panels->Close(ChatId));
        CHECK(settings.Values().openPanel.View() == ChatId);
    }

    {
        SideScene scene;
        REQUIRE(scene.Start());
        scene.side->AttachSettings(*settings.config);
        scene.Use(scene.other);
        scene.side->Restore();
        // 활성 창과 상관없이 주 창에, 정한 폭으로 연다.
        CHECK(scene.side->OpenArea() == scene.main.area.Get());
        CHECK(scene.main.area->Width() == ChatWidth + 60);
        REQUIRE(scene.panels->Open(NotesId));
        CHECK(scene.docks->IsOpen(NotesId));
        REQUIRE(scene.panels->MoveToSide(NotesId));
        CHECK(settings.Values().tabPanels.IsEmpty());
        CHECK(settings.Values().openPanel.View() == NotesId);
        scene.side->StopSaving();
    }

    // 등록되지 않은 패널은 건너뛰고 기록을 남긴다.
    SideScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.panels->Unregister(NotesId));
    scene.side->AttachSettings(*settings.config);
    scene.side->Restore();
    CHECK(scene.side->OpenPanelId().IsEmpty());
    CHECK(settings.Values().openPanel.View() == NotesId);
}

TEST(ShellSideDrawer_ToggleCommandWorksInTheWindowThatGotTheKey) {
    SideScene scene;
    REQUIRE(scene.Start());
    // 처음에는 처음 등록한 옆 칸 패널을 연다.
    REQUIRE(scene.main.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    CHECK(scene.main.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F1)));
    REQUIRE(scene.main.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    CHECK(scene.main.area->Side() && scene.side->OpenPanelId() == ChatId);
    // 다른 창에서 누르면 그 창으로 옮기고, 다시 누르면 닫는다.
    REQUIRE(scene.side->Toggle(scene.other.app));
    CHECK(scene.other.area->Side() && !scene.main.area->Side());
    REQUIRE(scene.side->Toggle(scene.other.app));
    CHECK(scene.side->OpenPanelId().IsEmpty());
    // 다음에는 마지막에 쓴 패널이다.
    REQUIRE(scene.panels->Open(NotesId));
    REQUIRE(scene.panels->Close(NotesId));
    REQUIRE(scene.side->Toggle(scene.main.app));
    CHECK(scene.side->OpenPanelId() == NotesId);

    ui::Application stranger(scene.allocator);
    CHECK(scene.side->Toggle(stranger).Error() == ErrorCode::NotFound);

    // 확장의 단추도 같다.
    CHECK(scene.extensions.IsPanelShown(NotesId));
    REQUIRE(scene.extensions.TogglePanel(NotesId));
    CHECK(!scene.panels->IsOpen(NotesId) && !scene.extensions.IsPanelShown(NotesId));
    REQUIRE(scene.extensions.TogglePanel(NotesId));
    CHECK(scene.panels->IsOpen(NotesId));
    CHECK(!scene.extensions.IsPanelShown("Missing"));
}

TEST(ShellExtensions_ElementHelpDescribesWhatIsUnderTheCursor) {
    SideScene scene;
    REQUIRE(scene.Start());
    auto group = SharedPtr<ui::Frame>::TryMake(scene.allocator, scene.allocator);
    auto button = SharedPtr<ui::Frame>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(group && button);
    REQUIRE(group.Value()->SetAccessibility(GroupName, {}, ui::AccessibleBehavior::Custom,
                                            ui::AccessibleBehavior::Auto, true));
    REQUIRE(button.Value()->SetAccessibility(ButtonName, {}, ui::AccessibleBehavior::Custom,
                                             ui::AccessibleBehavior::Auto, false));
    REQUIRE(group.Value()->TryAddChild(button.Value()));
    REQUIRE(scene.other.area->SetContent(group.Value()));
    REQUIRE(scene.other.Step());

    struct Asked {
        explicit Asked(Allocator& allocator) noexcept : name(allocator), owner(allocator) {
        }

        String name;
        String owner;
        uint32 count = 0;
    };
    Asked asked(scene.allocator);
    CHECK(!scene.extensions.HasElementHelp());
    CHECK(scene.extensions.RegisterElementHelp({.owner = "Tests"}).Error() ==
          ErrorCode::InvalidArgument);
    auto token = scene.extensions.RegisterElementHelp(
        {.owner = "Tests",
         .explain = Delegate<void(const editor::ElementHelpSubject&)>::CreateLambda(
             [&asked](const editor::ElementHelpSubject& subject) noexcept {
                 ++asked.count;
                 CHECK(asked.name.TryAssign(subject.name));
                 CHECK(asked.owner.TryAssign(subject.owners.IsEmpty() ? StringView()
                                                                      : subject.owners[0]));
             })});
    REQUIRE(token);

    // 커서 밑에 아무것도 없고 초점도 없으면 묻지 않는다.
    REQUIRE(scene.other.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F1)));
    REQUIRE(scene.other.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::F1)));
    CHECK(asked.count == 0);
    REQUIRE(scene.other.app.RoutePointer({ui::PointerEventType::Move, {200, 200}}));
    CHECK(scene.other.app.HoveredElement() == button.Value());
    REQUIRE(scene.other.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F1)));
    REQUIRE(scene.other.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::F1)));
    CHECK(asked.count == 1);
    CHECK(asked.name.View() == "Bake" && asked.owner.View() == "Lighting");

    token.Value().Reset();
    CHECK(!scene.extensions.HasElementHelp());
}

} // namespace shell_side_drawer_tests_file
