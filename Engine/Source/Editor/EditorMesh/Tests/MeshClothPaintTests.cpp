#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../SettingsEditor/Tests/SettingsSectionTestSupport.h"
#include "../Private/Clothing/ClothingPanel.h"
#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/Clothing/Paint/ClothPaintLayout.h"
#include "../Private/Clothing/Paint/ClothPaintMode.h"
#include "../Private/Clothing/Paint/ClothPaintPanel.h"
#include "../Private/Clothing/Paint/ClothPaintPanelSetup.h"
#include "../Private/Clothing/Paint/ClothPaintViewRange.h"
#include "../Private/Clothing/Paint/ClothPaintViewportTool.h"
#include "../Private/MeshEditorCommands.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "MeshClothTestSupport.h"
#include "MeshEditorWindowTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <EditorMesh/EditorMesh.module.generated.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/ViewDesc.h>
#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>

// 천 칠하기 토글과 설정 칸의 시험이다(Docs/Design/MeshEditor 14.6절 MX6b): 도구별 칸, 값의 저장과
// 다른 창, 실행 취소 키, 안내 글, "Smooth Mesh", 보는 범위, 켜고 끄기와 탭 닫기, 단추 글.
namespace mesh_cloth_paint_tests_file {

using namespace mesh_cloth_test;
using editor::ClothingPanel;
using editor::ClothingState;
using editor::ClothPaintMode;
using editor::ClothPaintPanel;
using editor::ClothPaintPanelSetup;
using editor::ClothPaintSettings;
using editor::ClothPaintTool;
using editor::ClothPaintViewRange;
using editor::ClothPaintViewRangeOf;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;
using settings_section_test::SectionSessions;
using settings_section_test::UserFolder;

namespace {

constexpr Vec2 PaintView{500, 1400};
constexpr StringView RowPrefix = "SettingsSectionObject/";
constexpr StringView RadiusRow = "SettingsSectionObject/Brush/radius";

Result<void> RegisterPaintTypes(ModuleRegistration& registration, const ModuleLease&) noexcept {
    if (auto mesh = generated::EditorMesh::RegisterModuleTypes(registration); !mesh) {
        return mesh;
    }

    return generated::SettingsEditor::RegisterModuleTypes(registration);
}

const ModuleEntry& PaintSettingsEntry() noexcept {
    static constexpr ModuleEntry entry = []() constexpr noexcept {
        ModuleEntry made = ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>(
            "ClothPaintProbe");
        made.registerTypes = &RegisterPaintTypes;
        return made;
    }();
    return entry;
}

constexpr ModuleTableRow PaintSettingsRows[] = {
    {"ClothPaintProbe", &PaintSettingsEntry, nullptr, 0, LoadingPhase::Default},
};

RegistryOptions PaintRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 설정 문맥과 설정 세션이다. 소멸 순서: 세션 → 문맥 → Registry → 등록 → pool → 형식.
struct PaintRig {
    explicit PaintRig(const config::ConfigContextOptions& options) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x434C5054, 1}, PaintRegistryOptions(names)) {
        ready = Make(options);
    }

    ~PaintRig() noexcept {
        sessions = nullptr;
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    bool Make(const config::ConfigContextOptions& options) noexcept {
        if (!names.Initialize() || !generated::EditorMesh::RegisterModuleTypes(registration) ||
            !generated::SettingsEditor::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        if (!made) {
            return false;
        }

        config = Move(made.Value());
        if (!config->Initialize() || !config->RegisterSettings<ClothPaintSettings>() ||
            !config::LoadConfigFiles(*config, platform::PhysicalFileSystem()) || !config->Sync()) {
            return false;
        }

        auto opened = UniquePtr<SectionSessions>::TryMake(
            allocator, allocator, ModuleTable(PaintSettingsRows), "ClothPaintProbe");
        if (!opened) {
            return false;
        }

        sessions = Move(opened.Value());
        return sessions->ready;
    }

    const ClothPaintSettings& Settings() const noexcept {
        return config->Get<ClothPaintSettings>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
    UniquePtr<SectionSessions> sessions;
    bool ready = false;
};

// 천이 있는 Body의 Clothing 패널을 화면에 붙인 자리다. 칠하기 설정은 rig의 설정을 고친다.
struct PaintBench {
    explicit PaintBench(const config::ConfigContextOptions& options = {},
                        bool withSettings = true) noexcept
        : rig(options), editors(scene.allocator), commands(scene.allocator),
          generic(scene.allocator), app(scene.allocator), settings(withSettings) {
        app.SetClock(clock.Function());
        ready = rig.ready && scene.ready && MakeCommands() && AddCloths(scene, true) && MakePanel();
        if (ready) {
            Frames();
        }
    }

    ~PaintBench() noexcept {
        if (panel) {
            panel->Disconnect();
        }

        app.SetRoot({});
        app.Shutdown();
        panel.Reset();
        if (state) {
            state->Release();
        }

        token.Reset();
    }

    // 이름 바꾸기와 지우기는 천·마스크 목록이 찾는 명령이다.
    bool MakeCommands() noexcept {
        if (!editor::RegisterDefaultValueEditors(editors) ||
            !generic.Add(editor::GenericRenameCommand, Invariant("Rename"), Invariant("Rename"),
                         {.primary = {.key = input::Key::F2}, .secondary = {}}) ||
            !generic.Add(editor::GenericDeleteCommand, Invariant("Delete"), Invariant("Delete"),
                         {.primary = {.key = input::Key::Delete}, .secondary = {}}) ||
            !generic.Add(editor::GenericUndoCommand, Invariant("Undo"), Invariant("Undo"),
                         {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}}) ||
            !generic.Add(editor::GenericRedoCommand, Invariant("Redo"), Invariant("Redo"),
                         {.primary = {.key = input::Key::Y, .control = true}, .secondary = {}})) {
            return false;
        }

        auto registered = commands.RegisterSet(editor::GenericCommandSetName, generic);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        return true;
    }

    // 창 하나의 칠하기 설정 칸을 만든다. 모든 칸이 같은 설정 문서를 본다.
    Result<SharedPtr<ClothPaintPanel>> MakePaint() noexcept {
        using PanelResult = Result<SharedPtr<ClothPaintPanel>>;
        ++made;
        if (failMake) {
            return PanelResult::Failure(ErrorCode::OutOfMemory);
        }

        ClothPaintPanelSetup setup;
        setup.editors = &editors;
        setup.commands = &commands;
        setup.state = state;
        setup.mode = &mode;
        if (settings) {
            auto editing = rig.sessions->Edit(*rig.config, GeneratedType<ClothPaintSettings>::Id());
            if (!editing) {
                return PanelResult::Failure(editing.Error());
            }

            section = editing.Value().Get();
            setup.editing = Move(editing.Value());
        }

        auto paint = SharedPtr<ClothPaintPanel>::TryMake(scene.allocator, scene.allocator,
                                                         scene.shaper, ui::Platform{});
        if (!paint) {
            return paint;
        }

        auto initialized = paint.Value()->Initialize(Move(setup));
        return initialized ? Move(paint) : PanelResult::Failure(initialized.Error());
    }

    bool MakePanel() noexcept {
        auto madeState = SharedPtr<ClothingState>::TryMake(scene.allocator, scene.allocator);
        auto madePanel = SharedPtr<ClothingPanel>::TryMake(scene.allocator, scene.allocator);
        auto details = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        // 메뉴 층은 Overlay 뿌리에 붙는다(제품의 창과 같다).
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!madeState || !madePanel || !details || !root) {
            return false;
        }

        state = madeState.Value();
        panel = madePanel.Value();
        const bool started =
            state
                ->Start(
                    {.document = scene.bodyDoc, .commands = &scene.commands, .mesh = scene.body})
                .IsOk() &&
            panel
                ->Initialize(
                    {.state = state,
                     .shaper = scene.shaper,
                     .commands = &commands,
                     .details = details.Value(),
                     .paint = &mode,
                     .makePaint = Delegate<Result<SharedPtr<ClothPaintPanel>>()>::CreateRaw(
                         this, &PaintBench::MakePaint)})
                .IsOk() &&
            root.Value()->TryAddChild(panel).IsOk();
        if (started) {
            app.SetRoot(root.Value());
        }

        return started;
    }

    void Frame() noexcept {
        clock.Advance(0.016);
        app.BeginFrame();
        CHECK(app.PrepareLayout(ui::Geometry::Root(PaintView, {}), SectionTestDpi));
    }

    // 다시 짓기와 새 행 배치가 끝날 때까지다.
    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            Frame();
        }
    }

    // 칠하기를 켜고 도구를 고른다.
    bool Activate(ClothPaintTool tool = ClothPaintTool::Brush) noexcept {
        mode.SetActive(true);
        mode.SetTool(tool);
        Frames();
        return Paint() != nullptr;
    }

    ClothPaintPanel* Paint() const noexcept {
        return panel->PaintPanel();
    }

    editor::FieldHandle Row(StringView id) const noexcept {
        return Paint()->Details()->FindField(id);
    }

    bool Set(StringView row, float number) noexcept {
        FieldValue value(rig.allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        auto written = Row(row).Set(value);
        return written && written.Value().IsSuccess();
    }

    // 칠하기 칸에 Ctrl과 함께 누른다. 처리했으면 참이다.
    bool Key(input::Key key) noexcept {
        const input::InputEvent down = input::InputEvent::KeyDown(key);
        const ui::KeyEvent event{.input = down, .chord = {.key = key, .control = true}};
        return Paint()->OnKeyEvent(event).IsHandled();
    }

    // Cloak LOD 0의 첫 마스크 값을 바꾼다(실행 취소 하나).
    bool SetReach(float first, float second, float third) noexcept {
        const float values[] = {first, second, third};
        bool changed = false;
        const bool edited = scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
            Array<float>& mask = mesh.clothing[0].lods[0].weightMaps[0].values;
            for (usize index = 0; index < ClothTestVertices; ++index) {
                mask[index] = values[index];
            }

            changed = true;
        });
        return edited && changed;
    }

    // 첫 마스크 값이 주어진 셋인지다(1e-3 안).
    bool ReachIs(float first, float second, float third) noexcept {
        const float values[] = {first, second, third};
        return scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            const Array<float>& mask = mesh.clothing[0].lods[0].weightMaps[0].values;
            bool same = mask.Size() == ClothTestVertices;
            for (usize index = 0; same && index < ClothTestVertices; ++index) {
                same = math::Abs(mask[index] - values[index]) < 1.0e-3f;
            }

            return same;
        });
    }

    Scene scene;
    PaintRig rig;
    editor::InspectorValueEditors editors;
    editor::EditorCommands commands;
    ui::CommandSet generic;
    editor::CommandSetToken token;
    ui::ManualClock clock;
    ui::Application app;
    ClothPaintMode mode;
    SharedPtr<ClothingState> state;
    SharedPtr<ClothingPanel> panel;
    // 마지막에 만든 칠하기 칸이 쥔 편집 창구다.
    editor::SettingsSectionEditing* section = nullptr;
    uint32 made = 0;
    bool settings = true;
    bool failMake = false;
    bool ready = false;
};

// 보기의 행이 차례까지 rows(범주/태그)와 같은지다.
bool ShowsPaintRows(const PaintBench& bench, Span<const StringView> rows) noexcept {
    const ui::PropertyGridSource& source = bench.Paint()->Details()->Grid()->Source();
    usize shown = 0;
    for (uint32 root = 0; root < source.RootCount(); ++root) {
        const uint64 category = source.RootKey(root);
        for (uint32 child = 0; child < source.ChildCount(category); ++child, ++shown) {
            if (shown >= rows.Size()) {
                return false;
            }

            SystemAllocator allocator;
            String id(allocator);
            CHECK(id.TryAssign(RowPrefix).IsOk() && id.TryAppend(rows[shown]).IsOk());
            if (source.ChildKey(category, child) != bench.Row(id.View()).Key()) {
                return false;
            }
        }
    }

    return shown == rows.Size();
}

// 칠하기 명령까지 있는 스킨 메시 창이다. 설정 모듈은 없다(칠하기 설정은 안내 글이다).
struct PaintWindow {
    PaintWindow(Scene& scene, MeshEditorKind kind) noexcept
        : extensions(scene.allocator), bindings(scene.allocator) {
        auto details =
            extensions.RegisterAssetDetails(mesh_editor_window_test::EmptyDetails(scene.allocator));
        auto set = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        auto made = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!details || !set || !made || !editor::DefineMeshEditorCommands(kind, *set.Value())) {
            return;
        }

        token = Move(details.Value());
        const bool skeletal = kind == MeshEditorKind::Skeletal;
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = skeletal ? scene.bodyDoc : scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = skeletal ? scene.body : scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.bindings = &bindings;
        if (!made.Value()->Build({.kind = kind, .editor = &args, .extensions = &extensions})) {
            return;
        }

        window = Move(made.Value());
        auto commands =
            editor::MakeMeshEditorCommandList(scene.allocator, kind, set.Value(), bindings, window);
        if (commands) {
            list = Move(commands.Value());
        }
    }

    ~PaintWindow() noexcept {
        if (window) {
            window->Release();
        }
    }

    // 단추가 켜짐을 active로 보이고 글과 도움말도 그런지다.
    bool Shows(bool active) const noexcept {
        const Guid id = editor::SkeletalMeshClothPaintCommand;
        const StringView label = active ? "Deactivate Cloth Paint" : "Activate Cloth Paint";
        return window->IsClothPaintActive() == active && list->IsChecked(id) == active &&
               list->HasLiveLabel(id) && list->LabelOf(id).SourcePattern() == label;
    }

    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    SharedPtr<ui::CommandList> list;
};

} // namespace

// 도구마다 자기 칸만 Tool Settings에 보인다. 다른 범주는 그대로다. "Tool Settings" 칸은 모두 도구
// 하나에 딸린다.
TEST(MeshClothPaint_RowsFollowTool) {
    PaintBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Activate());
    REQUIRE(bench.Paint()->HasSettings());

    constexpr StringView Before[] = {"Cloth Painting/Tool", "View/viewMin",
                                     "View/viewMax",        "View/autoViewRange",
                                     "View/flipNormal",     "View/cullBackface",
                                     "View/opacity",        "Visualization/vertexPreviewSize"};
    constexpr StringView After[] = {"Brush/radius", "Brush/strength", "Brush/falloff",
                                    "Brush/enableFlow", "Brush/ignoreBackFacing"};
    constexpr StringView BrushRows[] = {"Tool Settings/paintValue"};
    constexpr StringView GradientRows[] = {"Tool Settings/gradientStartValue",
                                           "Tool Settings/gradientEndValue",
                                           "Tool Settings/gradientUsesBrush"};
    constexpr StringView SmoothRows[] = {"Tool Settings/smoothStrength",
                                         "Tool Settings/SmoothMesh"};
    constexpr StringView FillRows[] = {"Tool Settings/fillThreshold", "Tool Settings/fillValue"};
    struct ToolRows {
        ClothPaintTool tool;
        Span<const StringView> rows;
    };

    const ToolRows tools[] = {{ClothPaintTool::Brush, BrushRows},
                              {ClothPaintTool::Fill, FillRows},
                              {ClothPaintTool::Gradient, GradientRows},
                              {ClothPaintTool::Smooth, SmoothRows},
                              {ClothPaintTool::Brush, BrushRows}};
    for (const ToolRows& row : tools) {
        bench.mode.SetTool(row.tool);
        bench.Frames();
        Array<StringView> wanted(bench.scene.allocator);
        for (const Span<const StringView> part :
             {Span<const StringView>(Before), row.rows, Span<const StringView>(After)}) {
            for (const StringView id : part) {
                REQUIRE(wanted.TryPushBack(id));
            }
        }

        CHECK(ShowsPaintRows(bench, wanted.View()));
    }

    for (const FieldSchema& field : GeneratedType<ClothPaintSettings>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(field);
        uint32 shown = 0;
        for (const ToolRows& row : Span<const ToolRows>(tools, editor::ClothPaintToolCount)) {
            shown += editor::IsClothPaintFieldShown(StringView(name.Data(), name.Size()), row.tool)
                         ? 1
                         : 0;
        }

        const bool toolField = FieldCategorySource(field) == StringView("Tool Settings");
        CHECK(shown == (toolField ? 1u : editor::ClothPaintToolCount));
    }
}

// 콤보에서 고른 도구가 이 창의 도구가 된다. 고급 칸은 고급 행이고, 자동 범위면 직접 정한 범위 칸이
// 꺼진다. 값은 범위로 잘린다.
TEST(MeshClothPaint_ToolComboAndRows) {
    UserFolder folder("cloth-paint-rows");
    PaintBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.Activate());
    auto* combo =
        FindPart<ui::TextComboBox>(bench.Paint(), [](const ui::TextComboBox& found) noexcept {
            return found.OptionAt(0) == "Brush";
        });
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == editor::ClothPaintToolCount && combo->SelectedIndex() == 0);
    REQUIRE(combo->Select(3));
    CHECK(bench.mode.Tool() == ClothPaintTool::Fill);
    bench.Frames();
    CHECK(bench.Row("SettingsSectionObject/Tool Settings/fillValue").IsValid());

    ui::PropertyGridSource& source = bench.Paint()->Details()->Grid()->Source();
    ui::PropertyGridItem item;
    REQUIRE(source.Describe(bench.Row("SettingsSectionObject/View/opacity").Key(), item));
    CHECK(item.advanced);
    REQUIRE(source.Describe(bench.Row("SettingsSectionObject/View/viewMax").Key(), item));
    CHECK(!item.advanced && item.enabled);
    FieldValue on(bench.rig.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    REQUIRE(bench.Row("SettingsSectionObject/View/autoViewRange").Set(on));
    bench.Frames();
    REQUIRE(source.Describe(bench.Row("SettingsSectionObject/View/viewMax").Key(), item));
    CHECK(!item.enabled);

    REQUIRE(bench.Set(RadiusRow, 0.0f));
    CHECK(bench.rig.Settings().radius == 0.01f);
    REQUIRE(bench.Set("SettingsSectionObject/Brush/strength", 4.0f));
    CHECK(bench.rig.Settings().strength == 1.0f);
}

// 고친 값은 사용자 층에 저장되고 다른 창의 칸에도 보인다. 칸 안의 Ctrl+Z·Ctrl+Y는 설정 기록이다.
TEST(MeshClothPaint_EditSavesAndUndoes) {
    UserFolder folder("cloth-paint");
    {
        PaintBench bench(folder.Options());
        REQUIRE(bench.ready);
        REQUIRE(bench.Activate());
        const usize meshUndo = bench.scene.bodyDoc->History().UndoCount();
        // 설정 기록이 비어도 키는 이 칸이 받는다(창의 메시 기록을 되돌리지 않는다).
        CHECK(bench.Key(input::Key::Z));
        REQUIRE(bench.Set(RadiusRow, 64.0f));
        CHECK(bench.rig.Settings().radius == 64.0f);
        CHECK(bench.section->Document().History().UndoCount() == 1u);
        CHECK(bench.scene.bodyDoc->History().UndoCount() == meshUndo);

        auto other = bench.MakePaint();
        REQUIRE(other);
        FieldValue shown(bench.rig.allocator);
        REQUIRE(other.Value()->Details()->FindField(RadiusRow).Read(shown));
        CHECK(shown.float32 == 64.0f);

        CHECK(bench.Key(input::Key::Z));
        CHECK(bench.rig.Settings().radius == 128.0f);
        CHECK(bench.Key(input::Key::Y));
        CHECK(bench.rig.Settings().radius == 64.0f);
        other.Value()->Details()->FlushPending();
        REQUIRE(other.Value()->Details()->FindField(RadiusRow).Read(shown));
        CHECK(shown.float32 == 64.0f);
        other.Value()->Release();
        CHECK(!other.Value()->HasSettings());
    }

    PaintRig again(folder.Options());
    REQUIRE(again.ready);
    CHECK(again.Settings().radius == 64.0f);
    CHECK(again.Settings().strength == 0.5f);
}

// 칠하기 설정 칸은 처음 켤 때 한 번 만들고, 끄면 접힌다. 만들지 못하면 다음에 켤 때 다시 만든다.
TEST(MeshClothPaint_PanelShownWhileActive) {
    PaintBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Paint() == nullptr && bench.made == 0u);
    bench.failMake = true;
    CHECK(!bench.Activate());
    // 켜져 있는 동안 상태가 바뀌어도 되풀이하지 않는다.
    bench.state->SelectCloth(0);
    bench.Frames();
    CHECK(bench.made == 1u);
    bench.mode.SetActive(false);
    bench.failMake = false;
    REQUIRE(bench.Activate());
    CHECK(bench.made == 2u);
    CHECK(bench.Paint()->GetVisibility() == ui::Visibility::Visible);
    CHECK(bench.Paint()->GetGeometry().size.y > 0.0f);

    ClothPaintPanel* const paint = bench.Paint();
    bench.mode.SetActive(false);
    bench.Frames();
    CHECK(bench.Paint() == paint && paint->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.Activate());
    CHECK(bench.Paint() == paint && bench.made == 2u);
    CHECK(paint->GetVisibility() == ui::Visibility::Visible);

    // 창 내용을 놓으면 편집 창구도 놓고, 그 뒤의 상태 변화를 듣지 않는다.
    bench.panel->Disconnect();
    CHECK(!paint->HasSettings());
    bench.mode.SetActive(false);
    CHECK(paint->GetVisibility() == ui::Visibility::Visible);
}

// 설정 모듈이 없으면 안내 글만 있고, 도구를 바꾸거나 꺼도 된다.
TEST(MeshClothPaint_WithoutSettings) {
    PaintBench bench({}, false);
    REQUIRE(bench.ready);
    REQUIRE(bench.Activate(ClothPaintTool::Smooth));
    CHECK(!bench.Paint()->HasSettings() && bench.Paint()->Details() == nullptr);
    CHECK(FindText(bench.Paint(), "Cloth paint settings are not available in this run") != nullptr);
    CHECK(!bench.Key(input::Key::Z));
    bench.mode.SetActive(false);
    bench.Frames();

    ClothPaintPanel bare(bench.scene.allocator, bench.scene.shaper, ui::Platform{});
    CHECK(bare.Initialize({}).Error() == ErrorCode::InvalidArgument);
}

// 사용자 설정을 쓸 자리가 없으면 설정 행은 읽기 전용이고, 메시를 고치는 "Smooth Mesh"는 켜진다.
TEST(MeshClothPaint_ReadOnlyWithoutUserLayer) {
    PaintBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Activate(ClothPaintTool::Smooth));
    REQUIRE(bench.Row(RadiusRow).IsValid());
    CHECK(!bench.Row(RadiusRow).IsEditable() && !bench.Set(RadiusRow, 64.0f));
    CHECK(bench.rig.Settings().radius == 128.0f);
    bench.state->SelectCloth(0);
    bench.Frames();
    CHECK(bench.Paint()->Layout()->CanSmoothMesh());
}

// "Smooth Mesh"는 고른 마스크의 모든 정점을 설정 세기로 한 번 고르게 한다: 실행 취소 하나, 값이
// 그대로면 기록하지 않음, 고른 마스크가 없으면 꺼짐. 그 바로 뒤의 Ctrl+Z는 설정 기록이 먹지 않는다.
TEST(MeshClothPaint_SmoothMesh) {
    UserFolder folder("cloth-paint-smooth");
    PaintBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.Activate(ClothPaintTool::Smooth));
    editor::ClothPaintLayout& layout = *bench.Paint()->Layout();
    SharedPtr<ui::Button> button = layout.SmoothButton();
    REQUIRE(button);
    CHECK(!button->IsEnabled() && !layout.SmoothMesh());

    editor::TransactionHistory& history = bench.scene.bodyDoc->History();
    REQUIRE(bench.SetReach(0.0f, 0.0f, 100.0f));
    bench.state->SelectCloth(0);
    bench.Frames();
    button = layout.SmoothButton();
    REQUIRE(button && button->IsEnabled());
    REQUIRE(bench.Set("SettingsSectionObject/Tool Settings/smoothStrength", 0.4f));
    const usize before = history.UndoCount();
    CHECK(layout.SmoothMesh());
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Painting Cloth Property Values"));
    CHECK(bench.ReachIs(20.0f, 20.0f, 60.0f));

    // 설정 기록에 되돌릴 것이 있어도 마지막 일은 메시다.
    CHECK(!bench.Key(input::Key::Z));
    CHECK(bench.rig.Settings().smoothStrength == 0.4f);
    REQUIRE(history.Undo());
    CHECK(bench.ReachIs(0.0f, 0.0f, 100.0f));
    REQUIRE(bench.Set(RadiusRow, 10.0f));
    CHECK(bench.Key(input::Key::Z));
    CHECK(bench.rig.Settings().radius == 128.0f);

    REQUIRE(bench.SetReach(3.0f, 3.0f, 3.0f));
    const usize same = history.UndoCount();
    CHECK(layout.SmoothMesh());
    CHECK(history.UndoCount() == same);
    // 바뀐 것이 없으므로 마지막 일은 여전히 설정이다.
    CHECK(bench.Key(input::Key::Z));
    CHECK(bench.rig.Settings().smoothStrength == 0.2f);
    CHECK(history.UndoCount() == same);

    bench.state->SelectCloth(ClothingState::None);
    bench.Frames();
    CHECK(!layout.CanSmoothMesh());
    button = layout.SmoothButton();
    CHECK(!button || !button->IsEnabled());
}

// 보는 범위: 직접 정한 값, 마스크와 도구 값을 합친 자동 범위, 빈 마스크, 0보다 큰 최소.
TEST(MeshClothPaint_ViewRange) {
    ClothPaintSettings settings;
    const float values[] = {20.0f, 5.0f, 40.0f};
    const auto is = [](ClothPaintViewRange range, float min, float max) noexcept {
        return range.min == min && range.max == max;
    };
    constexpr float Smallest = 1.0e-8f;
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Brush, values), Smallest, 100.0f));
    settings.viewMin = 10.0f;
    settings.viewMax = 30.0f;
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Brush, values), 10.0f, 30.0f));

    settings.autoViewRange = true;
    settings.paintValue = 60.0f;
    settings.gradientStartValue = 2.0f;
    settings.gradientEndValue = 50.0f;
    settings.fillValue = 1.0f;
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Brush, values), 5.0f, 60.0f));
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Gradient, values), 2.0f, 50.0f));
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Smooth, values), 5.0f, 40.0f));
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Fill, values), 1.0f, 40.0f));
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Brush, {}), 60.0f, 60.0f));
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Smooth, {}), Smallest, 0.0f));
    settings.gradientStartValue = 0.0f;
    CHECK(is(ClothPaintViewRangeOf(settings, ClothPaintTool::Gradient, values), Smallest, 50.0f));
}

// 켜짐이 바뀔 때만, 상태 알림 다음에 도구를 부른다. 도구를 바꾼 것은 켜짐이 아니다.
TEST(MeshClothPaint_ActiveHook) {
    editor::ClothPaintMode mode;
    uint32 changes = 0;
    uint32 actives = 0;
    bool ordered = true;
    mode.SetOnChanged(Delegate<void()>::CreateLambda([&]() noexcept { ++changes; }));
    mode.SetOnActiveChanged(Delegate<void()>::CreateLambda([&]() noexcept {
        ++actives;
        ordered = ordered && changes == actives;
    }));
    mode.SetActive(true);
    mode.SetActive(true);
    mode.SetActive(false);
    CHECK(changes == 2u && actives == 2u && ordered);
    mode.SetTool(ClothPaintTool::Fill);
    CHECK(changes == 3u && actives == 2u);
    mode.SetOnActiveChanged({});
    mode.SetActive(true);
    CHECK(actives == 2u);
}

// 창의 칠하기 도구는 켜진 동안만 고른 마스크를 그리고 다음 그리기를 청한다. 정적 메시 창에는 없다.
TEST(MeshClothPaint_WindowTool) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddCloths(scene, true));
    PaintWindow bench(scene, MeshEditorKind::Skeletal);
    REQUIRE(bench.list);
    editor::ClothPaintViewportTool* const tool = bench.window->PaintTool();
    REQUIRE(tool != nullptr);
    editor::EditorPreviewViewport& viewport = *bench.window->Preview()->Viewport();
    CHECK(viewport.Tool() == tool);
    render::ViewDesc view;
    view.cameraLocation = Vec3d(0.0, 0.0, 100.0);
    view.cameraRotation = Rotator<double>(-90.0, 0.0, 0.0);
    editor::SceneViewElements elements(scene.allocator);
    uint64 redraws = viewport.View().RedrawChanges();
    const auto redrawn = [&]() noexcept {
        const uint64 before = redraws;
        redraws = viewport.View().RedrawChanges();
        return redraws != before;
    };
    const auto draw = [&]() noexcept {
        elements.Clear();
        return tool->DrawElements(view, elements).IsOk();
    };
    CHECK(draw() && elements.IsEmpty() && !redrawn());

    // 고른 천이 없어도 켜져 있으면 다음 그리기를 청한다.
    bench.window->SetClothPaintActive(true);
    CHECK(redrawn() && draw() && elements.IsEmpty() && redrawn());
    REQUIRE(bench.window->Clothing()->State() != nullptr);
    bench.window->Clothing()->State()->SelectCloth(0);
    CHECK(draw() && tool->Painter().IsReady() && !elements.OccluderTriangles().IsEmpty());

    // 끄면 한 번 다시 그려 지운다. 고르기는 남아 있어도 그리지 않는다.
    (void)redrawn();
    bench.window->SetClothPaintActive(false);
    CHECK(redrawn() && !tool->Painter().IsReady());
    CHECK(draw() && elements.IsEmpty() && !redrawn());

    // 탭을 닫으면 꺼진 것이다.
    bench.window->SetClothPaintActive(true);
    CHECK(draw() && !elements.IsEmpty());
    REQUIRE(bench.window->Docks()->CloseTab(editor::SkeletalMeshEditorClothingTab));
    CHECK(draw() && elements.IsEmpty());

    bench.window->Release();
    CHECK(bench.window->PaintTool() == nullptr);

    PaintWindow box(scene, MeshEditorKind::Static);
    REQUIRE(box.list);
    CHECK(box.window->PaintTool() == nullptr);
}

// 창의 토글: 켜면 Clothing 탭이 앞에 열리고 단추 글이 바뀐다. 탭을 닫으면 꺼지고, 다시 연 탭도
// 꺼진 채다. 도구는 창이 살아 있는 동안 남는다. 정적 메시에는 명령이 없다.
TEST(MeshClothPaint_WindowToggle) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddCloths(scene, true));
    PaintWindow bench(scene, MeshEditorKind::Skeletal);
    REQUIRE(bench.list);
    const Guid id = editor::SkeletalMeshClothPaintCommand;
    const StringView tab = editor::SkeletalMeshEditorClothingTab;
    ui::DockManager& docks = *bench.window->Docks();
    CHECK(bench.list->IsEnabled(id) && bench.Shows(false) && !docks.IsOpen(tab));
    CHECK(bench.list->Definitions().Find(id)->label.SourcePattern() ==
          StringView("Enable Cloth Paint"));

    REQUIRE(bench.list->Execute(id));
    CHECK(bench.Shows(true) && docks.IsOpen(tab) && docks.IsActive(tab));
    // 세부 묶음에 열려 칠할 화면을 덮지 않는다.
    CHECK(docks.IsActive(editor::SkeletalMeshEditorViewportTab) &&
          !docks.IsActive(editor::SkeletalMeshEditorAssetDetailsTab));
    REQUIRE(bench.window->Clothing()->Panel() != nullptr);
    CHECK(bench.window->Clothing()->Panel()->PaintPanel() != nullptr);
    bench.window->Clothing()->Paint().SetTool(ClothPaintTool::Smooth);

    REQUIRE(docks.CloseTab(tab));
    CHECK(bench.Shows(false));
    REQUIRE(docks.OpenTab(tab));
    CHECK(bench.Shows(false));

    // 다른 탭 뒤에 있어도 켜면 앞으로 온다.
    REQUIRE(docks.ActivateTab(editor::SkeletalMeshEditorAssetDetailsTab));
    CHECK(!docks.IsActive(tab));
    REQUIRE(bench.list->Execute(id));
    CHECK(bench.Shows(true) && docks.IsActive(tab));
    CHECK(bench.window->Clothing()->Paint().Tool() == ClothPaintTool::Smooth);

    // 켠 채 닫은 뒤 다시 켜면 탭이 열리고 켜진다.
    REQUIRE(docks.CloseTab(tab));
    REQUIRE(bench.list->Execute(id));
    CHECK(bench.Shows(true) && docks.IsOpen(tab));
    REQUIRE(bench.list->Execute(id));
    CHECK(bench.Shows(false) && docks.IsOpen(tab));

    bench.window->Release();
    CHECK(!bench.list->IsEnabled(id) && !bench.window->IsClothPaintActive());

    PaintWindow box(scene, MeshEditorKind::Static);
    REQUIRE(box.list);
    CHECK(!box.list->IsMapped(id));
    box.window->SetClothPaintActive(true);
    CHECK(!box.window->IsClothPaintActive());
}

} // namespace mesh_cloth_paint_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
