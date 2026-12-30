#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Curves/CurveDetailsPanel.h"
#include "../Private/Curves/CurveInfoCommands.h"
#include "../Private/Skeleton/SkeletonCommands.h"
#include "../Private/Curves/CurveInfoList.h"
#include "../Private/Curves/CurveInfoPanel.h"
#include "../Private/Curves/CurveInfoRow.h"
#include "../Private/Curves/CurveNameEntry.h"
#include "../Private/Curves/MeshCurveTools.h"
#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "../Private/Skeleton/SkeletonBonePicker.h"
#include "../Private/Skeleton/SkeletonBonePickerRow.h"
#include "../Private/Skeleton/SkeletonDetailsPanel.h"
#include "../Private/Skeleton/SkeletonDetailsTab.h"
#include "GenericCommandsTestSupport.h"
#include "MeshImportFlowTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Anim Curves 탭과 커브 Details의 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.11절 MX9g2).
namespace curve_info_test {

using namespace mesh_skeleton_test;
using editor::CurveDetailsPanel;
using editor::CurveInfoEdits;
using editor::CurveInfoField;
using editor::CurveInfoFlag;
using editor::CurveInfoItem;
using editor::CurveInfoList;
using editor::CurveInfoRow;
using editor::CurveInfoRows;
using editor::CurveInfoState;
using editor::MeshCurveTools;
using editor::MeshSkeletonTools;
using mesh_import_flow_test::RecordingWindow;

inline constexpr Vec2 CurveWindow{1000, 600};

// 커브 하나의 원본 값이다.
struct CurveSpec {
    StringView name;
    bool morph = false;
    bool material = false;
    uint8 maxLod = 255;
    StringView bone{};
};

// 저장 차례는 이름 차례와 다르다. "smile"은 겹친 이름이라 보이지 않는다.
inline constexpr CurveSpec StoredCurves[] = {
    {.name = "Smile", .morph = true, .maxLod = 2, .bone = "hand"},
    {.name = "Blink", .morph = true, .material = true},
    {.name = "smile", .material = true},
    {.name = "Glow", .material = true, .bone = "Missing"},
    {.name = "Speed"},
};

// 커브가 있는 Body 메시의 상태와 편집이다.
struct CurveScene {
    CurveScene() noexcept : window(assets.scene.allocator, "Curves") {
        ready = assets.ready &&
                assets.Change<SkeletalMesh>(assets.scene.body, [this](SkeletalMesh& mesh) noexcept {
                    bool added = true;
                    for (const CurveSpec& spec : StoredCurves) {
                        SkeletonCurveInfo curve(mesh.curves.GetAllocator());
                        curve.name = Of(spec.name);
                        curve.isMorphTarget = spec.morph;
                        curve.isMaterial = spec.material;
                        curve.maxLod = spec.maxLod;
                        added = added &&
                                (spec.bone.IsEmpty() ||
                                 curve.linkedBones.TryPushBack(Of(spec.bone)).IsOk()) &&
                                mesh.curves.TryPushBack(Move(curve)).IsOk();
                    }

                    return added;
                });
    }

    Name Of(StringView name) noexcept {
        return assets.scene.Intern(name);
    }

    usize Records() noexcept {
        return assets.scene.bodyDoc->History().UndoCount();
    }

    MeshCurveTools::StartArgs ToolArgs(const editor::EditorCommands* commands) noexcept {
        Scene& scene = assets.scene;
        return {.document = scene.bodyDoc,
                .owner = scene.body,
                .shaper = scene.shaper,
                .packages = &scene.assets.session.Packages(),
                .commands = commands,
                .window = &window,
                .platform = {.readClipboardText = &ReadTestClipboard,
                             .writeClipboardText = &WriteTestClipboard}};
    }

    // 에셋에 저장된 커브의 수다(겹친 것까지).
    usize Stored() noexcept {
        usize count = 0;
        CHECK(assets.Change<SkeletalMesh>(assets.scene.body, [&count](SkeletalMesh& mesh) noexcept {
            count = mesh.curves.Size();
            return true;
        }));
        return count;
    }

    SkeletonScene assets;
    RecordingWindow window;
    bool ready = false;
};

// 상태의 커브 이름을 공백으로 이은 글이다.
inline bool ListsCurves(const CurveInfoState& state, StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    for (const CurveInfoItem& item : state.Curves()) {
        CHECK((text.IsEmpty() || text.TryAppend(" ")) && text.TryAppend(item.text.View()));
    }

    return text.View() == expected;
}

// 상태가 고른 이름을 고른 차례로 이은 글이다.
inline bool PicksCurves(const CurveInfoState& state, StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    for (const Name name : state.Selected()) {
        const CurveInfoItem* const item = state.Find(name);
        CHECK(item != nullptr && (text.IsEmpty() || text.TryAppend(" ")) &&
              text.TryAppend(item->text.View()));
    }

    return text.View() == expected;
}

// 왼쪽에 Anim Curves 탭, 오른쪽에 Details 탭을 놓은 창이다. findsUses면 커브를 쓰는 곳을 찾는 길을
// 잇고, 부른 이름을 uses에 적는다.
struct CurveBench {
    explicit CurveBench(bool findsUses = false) noexcept
        : generic(curves.assets.scene.allocator), meshSet(curves.assets.scene.allocator),
          uses(curves.assets.scene.allocator), app(curves.assets.scene.allocator),
          tools(curves.assets.scene.allocator), skeleton(curves.assets.scene.allocator) {
        Scene& scene = curves.assets.scene;
        app.SetClock(clock.Function());
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto columns = SharedPtr<ui::StackPanel>::TryMake(scene.allocator, scene.allocator,
                                                          ui::StackDirection::Horizontal);
        MeshCurveTools::StartArgs args = curves.ToolArgs(&generic.commands);
        if (findsUses) {
            args.findUses = Delegate<void(Name)>::CreateLambda(
                [this](Name curve) noexcept { CHECK(uses.TryPushBack(curve)); });
        }

        if (!curves.ready || !generic.ready || (findsUses && !AddMeshCommands()) || !root ||
            !columns || !TestClipboard().TryAssign("") || !tools.Start(Move(args)) ||
            !skeleton.Start({.document = scene.bodyDoc,
                             .mesh = scene.body,
                             .shaper = scene.shaper,
                             .packages = &scene.assets.session.Packages(),
                             .commands = &generic.commands,
                             .window = &curves.window,
                             .curves = tools.State(),
                             .curveEdits = tools.Edits(),
                             .platform = {.readClipboardText = &ReadTestClipboard,
                                          .writeClipboardText = &WriteTestClipboard}})) {
            return;
        }

        auto list = tools.Tab()->Content();
        auto details = skeleton.DetailsTab()->Content();
        ready =
            list && details &&
            columns.Value()->TryAddSlot(list.Value(), {.rule = ui::StackSizeRule::Fill}).IsOk() &&
            columns.Value()
                ->TryAddSlot(details.Value(), {.rule = ui::StackSizeRule::Fill})
                .IsOk() &&
            root.Value()->TryAddChild(columns.Value()).IsOk();
        if (ready) {
            app.SetRoot(root.Value());
            Frames();
        }
    }

    ~CurveBench() noexcept {
        app.SetRoot({});
        skeleton.Release();
        tools.Release();
        app.Shutdown();
    }

    bool AddMeshCommands() noexcept {
        if (!editor::DefineSkeletonCommands(meshSet, Loc("Test.Category", "Test")) ||
            !editor::DefineCurveInfoCommands(meshSet, Loc("Test.Category", "Test"))) {
            return false;
        }

        auto registered =
            generic.commands.RegisterSet(editor::SkeletalMeshEditorCommandSetName, meshSet);
        if (registered) {
            meshToken = Move(registered.Value());
        }

        return registered.IsOk();
    }

    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(CurveWindow, {}), SectionTestDpi));
        }
    }

    CurveInfoState& State() noexcept {
        return *tools.State();
    }

    editor::CurveInfoPanel& Panel() noexcept {
        return *tools.Tab()->Panel();
    }

    CurveInfoList& List() noexcept {
        return *Panel().List();
    }

    CurveInfoRow* Row(StringView name) noexcept {
        return List().FindRow(curves.Of(name));
    }

    const CurveInfoItem& Curve(StringView name) noexcept {
        const CurveInfoItem* const item = State().Find(curves.Of(name));
        CHECK(item != nullptr);
        return *item;
    }

    editor::SkeletonDetailsTab& Details() noexcept {
        return *skeleton.DetailsTab();
    }

    CurveInfoRows& Rows() noexcept {
        return *Details().CurvePanel()->Rows();
    }

    ui::PropertyGridItem Describe(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Rows().Describe(key, item));
        return item;
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void ClickAt(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer({.type = type, .position = at, .button = button}));
        }

        Frames();
    }

    void Click(const ui::Element& element,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        ClickAt(CenterOf(element), button);
    }

    // 행의 Max LOD 칸을 누른다. 이름 칸을 두 번 누르면 이름 바꾸기가 되므로 고를 때 쓴다.
    bool ClickRow(StringView name, input::MouseButton button = input::MouseButton::Left,
                  input::Key held = input::Key::None) noexcept {
        const CurveInfoRow* const row = Row(name);
        if (row == nullptr) {
            return false;
        }

        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        }

        Click(*row->MaxLod(), button);
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
        }

        return true;
    }

    void Key(input::Key key, input::Key held = input::Key::None) noexcept {
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        }

        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(key)));
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(key)));
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
        }

        Frames();
    }

    void Type(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(SectionTestUser,
                               input::InputEvent::Text(static_cast<uint32>(letter))));
        }

        Frames();
    }

    static ui::MenuRow* Entry(ui::MenuAnchor& menu, StringView label) noexcept {
        return menu.MenuContentRef()
                   ? FindPart<ui::MenuRow>(menu.MenuContentRef().Get(),
                                           [label](const ui::MenuRow& row) noexcept {
                                               return row.LabelText() == label;
                                           })
                   : nullptr;
    }

    // 열린 문맥 메뉴의 항목을 부른다. 꺼져 있으면 거짓이다.
    bool Choose(ui::MenuAnchor& menu, StringView label) noexcept {
        ui::MenuRow* const row = Entry(menu, label);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        Frames();
        return true;
    }

    // 열린 메뉴의 새 이름 칸이다(없으면 null).
    static ui::EditableText* NewName(ui::MenuAnchor& menu) noexcept {
        auto* const entry = menu.MenuContentRef()
                                ? FindPart<editor::CurveNameEntry>(
                                      menu.MenuContentRef().Get(),
                                      [](const editor::CurveNameEntry&) noexcept { return true; })
                                : nullptr;
        return entry != nullptr ? &entry->Box()->Editor() : nullptr;
    }

    CurveScene curves;
    mesh_editor_window_test::GenericCommands generic;
    ui::CommandSet meshSet;
    editor::CommandSetToken meshToken;
    Array<Name> uses;
    ui::ManualClock clock;
    ui::Application app;
    MeshCurveTools tools;
    MeshSkeletonTools skeleton;
    bool ready = false;
};

} // namespace curve_info_test

#endif
