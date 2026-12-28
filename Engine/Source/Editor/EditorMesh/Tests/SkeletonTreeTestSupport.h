#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "../Private/Skeleton/SkeletonCommands.h"
#include "../Private/Skeleton/SkeletonTree.h"
#include "../Private/Skeleton/SkeletonTreePanel.h"
#include "../Private/Skeleton/SkeletonTreeRow.h"
#include "GenericCommandsTestSupport.h"
#include "MeshClothPaintWindowTestSupport.h"
#include "MeshImportFlowTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Skeleton Tree 탭의 화면 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.4·17.7절).
namespace mesh_skeleton_tree_test {

using namespace mesh_skeleton_test;
using editor::MeshSkeletonTools;
using editor::SkeletonTree;
using editor::SkeletonTreePanel;
using editor::SkeletonTreeRow;
using mesh_cloth_paint_window_test::PaintRig;
using mesh_cloth_paint_window_test::PaintWindowSettings;
using mesh_editor_window_test::GenericCommands;
using mesh_import_flow_test::RecordingWindow;

// 행의 메뉴와 그 하위 메뉴가 옆에 놓일 폭이다.
constexpr Vec2 TreeWindow{1000, 900};

inline bool IsCollapsed(const ui::Element& element) noexcept {
    return element.GetVisibility() == ui::Visibility::Collapsed;
}

// 탭의 내용을 창에 붙인 자리다. rig가 있으면 그 설정을 고친다. 셸의 Generic 셋과 스킨 메시 편집기
// 셋이 있고 클립보드는 TestClipboard다.
struct TreeBench {
    explicit TreeBench(PaintRig* rig = nullptr) noexcept
        : shell(assets.scene.allocator), sockets(assets.scene.allocator),
          window(assets.scene.allocator, ""), app(assets.scene.allocator),
          tools(assets.scene.allocator) {
        Scene& scene = assets.scene;
        app.SetClock(clock.Function());
        auto registered =
            shell.commands.RegisterSet(editor::SkeletalMeshEditorCommandSetName, sockets);
        if (!assets.ready || !shell.ready || !registered ||
            !editor::DefineSkeletonCommands(sockets, Loc("Test.Category", "Test"))) {
            return;
        }

        token = Move(registered.Value());

        MeshSkeletonTools::StartArgs args{.document = scene.bodyDoc,
                                          .mesh = scene.body,
                                          .shaper = scene.shaper,
                                          .packages = &scene.assets.session.Packages(),
                                          .commands = &shell.commands,
                                          .editCommands = &scene.commands,
                                          .window = &window,
                                          .platform = {.readClipboardText = &ReadTestClipboard,
                                                       .writeClipboardText = &WriteTestClipboard}};
        if (rig != nullptr) {
            auto made = UniquePtr<PaintWindowSettings>::TryMake(scene.allocator, *rig);
            if (!made) {
                return;
            }

            settings = Move(made.Value());
            args.config = settings->config;
            args.services = {.settings = &settings->settings,
                             .inspector = &settings->inspector,
                             .modules = settings->modules};
        }

        // 메뉴 층은 Overlay 뿌리에 붙는다(제품의 창과 같다).
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!root || !tools.Start(Move(args))) {
            return;
        }

        auto content = tools.Tab()->Content();
        ready = content && root.Value()->TryAddChild(content.Value()).IsOk();
        if (ready) {
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~TreeBench() noexcept {
        app.SetRoot({});
        tools.Release();
        app.Shutdown();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(windowSize, {}), SectionTestDpi));
        }
    }

    void Paint() noexcept {
        app.BeginFrame();
        CHECK(app.UpdatePaintCache(ui::Geometry::Root(windowSize, {}), SectionTestDpi));
    }

    SkeletonTreePanel& Panel() noexcept {
        return *tools.Tab()->Panel();
    }

    SkeletonTree& Tree() noexcept {
        return *Panel().Tree();
    }

    SkeletonState& State() noexcept {
        return *tools.State();
    }

    SkeletonTreeRow* Row(SkeletonItemKind kind, StringView name) noexcept {
        const uint32 item = assets.Find(State(), kind, name);
        return item != NoSkeletonItem ? Tree().FindRow(item) : nullptr;
    }

    SkeletonTreeRow* Bone(StringView name) noexcept {
        return Row(SkeletonItemKind::Bone, name);
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Click(const ui::Element& element,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        const Vec2 at = CenterOf(element);
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer({.type = type, .position = at, .button = button}));
        }

        Frames();
    }

    void ClickHeld(const ui::Element& element, input::Key held) noexcept {
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        Click(element);
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
    }

    // held를 누른 채 from을 onto로 끌어 간다. 놓기 전에 over()를 부른다.
    template <class Fn>
    void Drag(const ui::Element& from, const ui::Element& onto, input::Key held,
              Fn&& over) noexcept {
        const Vec2 start = CenterOf(from);
        const Vec2 end = CenterOf(onto);
        const auto send = [this](ui::PointerEventType type, Vec2 at) noexcept {
            CHECK(app.RoutePointer(
                {.type = type, .position = at, .button = input::MouseButton::Left}));
        };
        send(ui::PointerEventType::Down, start);
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        }

        send(ui::PointerEventType::Move, start + Vec2{0.0f, 12.0f});
        // 놓을 자리는 끌기가 시작된 뒤 그린 화면에서 찾는다.
        Paint();
        send(ui::PointerEventType::Move, end);
        over();
        send(ui::PointerEventType::Up, end);
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
        }

        Frames();
    }

    // key를 눌렀다 뗀다. 트리에 초점을 둔 뒤 부른다.
    void Press(input::Key key, input::Key held = input::Key::None,
               input::Key alsoHeld = input::Key::None) noexcept {
        const input::Key keys[] = {held, alsoHeld, key};
        for (const input::Key down : keys) {
            if (down != input::Key::None) {
                CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(down)));
            }
        }

        for (const input::Key up : {key, alsoHeld, held}) {
            if (up != input::Key::None) {
                CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(up)));
            }
        }

        Frames();
    }

    void Type(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(SectionTestUser,
                               input::InputEvent::Text(static_cast<uint32>(letter))));
        }
    }

    // 찾는 칸에 text를 친 것과 같다(늦춘 알림까지 기다린다).
    void Search(StringView text) noexcept {
        ui::EditableText& editor = Panel().Search()->Box()->Editor();
        CHECK(app.SetFocus(SectionTestUser, *Panel().Search()));
        editor.SelectAllText();
        if (text.IsEmpty()) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(input::Key::Backspace)));
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(input::Key::Backspace)));
        }

        Type(text);
        clock.Advance(ui::SearchBoxChangeDelaySeconds * 2.0);
        Frames();
        CHECK(Tree().SearchText() == text);
    }

    // 거르기 메뉴의 항목 text를 부른다. 꺼진 항목이면 거짓이다.
    bool Choose(StringView text) noexcept {
        auto menu = Panel().MakeFilterMenu();
        ui::MenuRow* entry = menu ? Entry(menu.Value().Get(), text) : nullptr;
        const bool enabled = entry != nullptr && entry->IsEnabled();
        if (enabled) {
            entry->Invoke();
            Frames();
        }

        return enabled;
    }

    bool IsChecked(StringView text) noexcept {
        auto menu = Panel().MakeFilterMenu();
        const ui::MenuRow* entry = menu ? Entry(menu.Value().Get(), text) : nullptr;
        return entry != nullptr && entry->IsChecked();
    }

    static ui::MenuRow* Entry(ui::Element* menu, StringView text) noexcept {
        return FindPart<ui::MenuRow>(
            menu, [text](const ui::MenuRow& row) noexcept { return row.LabelText() == text; });
    }

    // 화면의 행 이름을 위에서부터 공백으로 이은 글이다.
    String Shown() noexcept {
        String text(assets.scene.allocator);
        for (usize index = 0; index < Tree().List()->RowCount(); ++index) {
            const auto* row = ui::ElementCast<SkeletonTreeRow>(Tree().List()->ChildAt(index));
            const uint32 item =
                row != nullptr ? Tree().Keys().ItemOf(row->Item().key) : NoSkeletonItem;
            if (item == NoSkeletonItem) {
                continue;
            }

            if (!text.IsEmpty()) {
                CHECK(text.TryAppend(" "));
            }

            CHECK(text.TryAppend(State().Model().TextOf(item)));
        }

        return text;
    }

    bool Shows(StringView names) noexcept {
        return Shown().View() == names;
    }

    SkeletonScene assets;
    GenericCommands shell;
    ui::CommandSet sockets;
    editor::CommandSetToken token;
    RecordingWindow window;
    ui::ManualClock clock;
    ui::Application app;
    UniquePtr<PaintWindowSettings> settings;
    MeshSkeletonTools tools;
    Vec2 windowSize = TreeWindow;
    bool ready = false;
};

} // namespace mesh_skeleton_tree_test

#endif
