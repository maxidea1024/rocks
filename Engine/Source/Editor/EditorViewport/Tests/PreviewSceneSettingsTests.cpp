#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../SettingsEditor/Tests/SettingsSectionTestSupport.h"
#include "../Private/PreviewSceneMenu.h"
#include "../Private/PreviewSettings/PreviewProfileEdits.h"
#include "../Private/PreviewSettings/PreviewProfileStore.h"
#include "../Private/PreviewSettings/PreviewSceneSettingsSetup.h"
#include "PreviewTestHost.h"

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
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewport.module.generated.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/PreviewRigState.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/ObjectRegistry.h>
#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// Preview Scene Settings 탭 내용의 시험이다(Docs/Design/MeshEditor 13.7·13.9절 MX5d): 고친 값이
// 열린 미리보기 모두에 감, 끄는 동안은 자기 창만, 저장과 다시 읽기, 더하기·복제·지우기·고르기,
// 묻는 사이 바뀐 목록, 단추 켜짐, 바깥 변경, 실행 취소 키, 안내 글, viewport에서 바꾼 조명의 저장,
// 툴바의 프로필 메뉴와 프로필 넘기기(RocksStrata 48.10절).
namespace preview_scene_settings_tests_file {

using namespace rocks;
using editor::AssetPreviewProfile;
using editor::AssetPreviewSettings;
using editor::EditorPreviewScene;
using editor::PreviewProfileEdits;
using editor::PreviewProfileStore;
using editor::PreviewRigState;
using editor::PreviewSceneSettings;
using editor_viewport_test::PreviewHost;
using settings_section_test::SectionSessions;
using settings_section_test::UserFolder;

namespace {

constexpr StringView RotationRow = "SettingsSectionObject/Lighting/skyRotation";
constexpr StringView NameRow = "SettingsSectionObject/Profile/name";
constexpr StringView OutsideTag = "outside";
// 바깥(다른 도구·hot reload)이 넣는 설정 셋이다.
constexpr StringView ThreeProfiles =
    R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10}, {"name": "B", "skyRotation": 20}, {"name": "C", "skyRotation": 30}], "selectedProfile": 1}})";
constexpr StringView TwoProfiles =
    R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10}, {"name": "D", "skyRotation": 40}], "selectedProfile": 1}})";
constexpr StringView NoProfiles = R"({"AssetPreview": {"profiles": []}})";

Result<void> RegisterPreviewTypes(ModuleRegistration& registration, const ModuleLease&) noexcept {
    if (auto viewport = generated::EditorViewport::RegisterModuleTypes(registration); !viewport) {
        return viewport;
    }

    return generated::SettingsEditor::RegisterModuleTypes(registration);
}

const ModuleEntry& PreviewSettingsEntry() noexcept {
    static constexpr ModuleEntry entry = []() constexpr noexcept {
        ModuleEntry made = ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>(
            "PreviewSettingsProbe");
        made.registerTypes = &RegisterPreviewTypes;
        return made;
    }();
    return entry;
}

constexpr ModuleTableRow PreviewSettingsRows[] = {
    {"PreviewSettingsProbe", &PreviewSettingsEntry, nullptr, 0, LoadingPhase::Default},
};

RegistryOptions PreviewRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 설정 문맥과 설정 세션이다. 소멸 순서: 세션 → 문맥 → Registry → 등록 → pool → 형식.
struct SettingsRig {
    explicit SettingsRig(const config::ConfigContextOptions& options) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x50524556, 1}, PreviewRegistryOptions(names)) {
        ready = Make(options);
    }

    ~SettingsRig() noexcept {
        sessions = nullptr;
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    bool Make(const config::ConfigContextOptions& options) noexcept {
        if (!names.Initialize() || !generated::EditorViewport::RegisterModuleTypes(registration) ||
            !generated::SettingsEditor::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        if (!made) {
            return false;
        }

        config = Move(made.Value());
        if (!config->Initialize() || !config->RegisterSettings<AssetPreviewSettings>() ||
            !config::LoadConfigFiles(*config, platform::PhysicalFileSystem()) || !config->Sync()) {
            return false;
        }

        auto opened = UniquePtr<SectionSessions>::TryMake(
            allocator, allocator, ModuleTable(PreviewSettingsRows), "PreviewSettingsProbe");
        if (!opened) {
            return false;
        }

        sessions = Move(opened.Value());
        return sessions->ready;
    }

    const AssetPreviewSettings& Settings() const noexcept {
        return config->Get<AssetPreviewSettings>();
    }

    // 바깥에서 설정을 바꾼다(앞서 바깥에서 넣은 값을 바꿔 놓는다).
    bool ChangeOutside(StringView text) noexcept {
        return config
                   ->ReplaceLayerText(config::ConfigLayer::User, OutsideTag, "Editor", "<outside>",
                                      text)
                   .IsOk() &&
               config->Sync().IsOk();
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

// 탭 하나를 창에 붙이고, 설정을 따르는 미리보기 둘을 연 자리다. 탭은 own 창의 것이다.
struct TabBench {
    explicit TabBench(const config::ConfigContextOptions& options = {},
                      StringView outside = {}) noexcept
        : rig(options), commands(rig.allocator), generic(rig.allocator), editors(rig.allocator) {
        ready = rig.ready && (outside.IsEmpty() || rig.ChangeOutside(outside)) && MakeScenes() &&
                MakeTab();
    }

    ~TabBench() noexcept {
        if (tab) {
            tab->Release();
        }

        if (otherTab) {
            otherTab->Release();
        }

        otherTab.Reset();
        window.dialogApp.SetRoot({});
        window.owner.app.SetRoot({});
        tab.Reset();
        own = nullptr;
        other = nullptr;
        token.Reset();
    }

    bool MakeScenes() noexcept {
        const AssetPreviewProfile fallback(rig.allocator);
        auto first = EditorPreviewScene::Create(rig.allocator, worlds, "Own", fallback);
        auto second = EditorPreviewScene::Create(rig.allocator, worlds, "Other", fallback);
        if (!worlds.registered || !first || !second) {
            return false;
        }

        own = Move(first.Value());
        other = Move(second.Value());
        return own->FollowSettings(*rig.config).IsOk() && other->FollowSettings(*rig.config).IsOk();
    }

    bool MakeTab() noexcept {
        if (!window.Make() || !editor::RegisterDefaultValueEditors(editors) ||
            !generic.Add(editor::GenericUndoCommand, Text::FromValue("Undo"), {},
                         {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}}) ||
            !generic.Add(editor::GenericRedoCommand, Text::FromValue("Redo"), {},
                         {.primary = {.key = input::Key::Y, .control = true}, .secondary = {}})) {
            return false;
        }

        auto registered = commands.RegisterSet(editor::GenericCommandSetName, generic);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        return OpenTab(own.Get(), tab, section) && window.owner.host->TryAddChild(tab).IsOk() &&
               window.owner.Frame();
    }

    // scene 창의 탭을 만든다. 모든 탭이 같은 설정 문서를 본다.
    bool OpenTab(EditorPreviewScene* scene, SharedPtr<PreviewSceneSettings>& out,
                 editor::SettingsSectionEditing*& outSection) noexcept {
        auto editing = rig.sessions->Edit(*rig.config, GeneratedType<AssetPreviewSettings>::Id());
        auto made = SharedPtr<PreviewSceneSettings>::TryMake(rig.allocator, rig.allocator,
                                                             window.owner.shaper, ui::Platform{});
        if (!editing || !made) {
            return false;
        }

        outSection = editing.Value().Get();
        out = made.Value();
        editor::PreviewSceneSettingsSetup setup;
        setup.editing = Move(editing.Value());
        setup.editors = &editors;
        setup.commands = &commands;
        setup.scene =
            Delegate<EditorPreviewScene*()>::CreateLambda([scene]() noexcept { return scene; });
        return out->Initialize(Move(setup)).IsOk();
    }

    // 다른 창(other)에도 탭을 연다.
    bool OpenOtherTab() noexcept {
        editor::SettingsSectionEditing* editing = nullptr;
        return OpenTab(other.Get(), otherTab, editing);
    }

    // 탭과 행을 지금 값에 맞춘다(프레임 하나가 하는 일).
    void Refresh() noexcept {
        tab->Refresh();
        tab->Details()->FlushPending();
    }

    editor::FieldHandle Row(StringView id) noexcept {
        return tab->Details()->FindField(id);
    }

    FieldValue Number(float value) noexcept {
        FieldValue field(rig.allocator);
        field.kind = ValueKind::Float32;
        field.float32 = value;
        return field;
    }

    float RowNumber(StringView id) noexcept {
        FieldValue value(rig.allocator);
        return Row(id).Read(value) ? value.float32 : -1.0f;
    }

    editor::TransactionHistory& History() noexcept {
        return section->Document().History();
    }

    bool Selected(int32 index, StringView name) const noexcept {
        return tab->ProfileCombo()->SelectedIndex() == index &&
               tab->ProfileCombo()->SelectedText() == name &&
               rig.Settings().selectedProfile == index;
    }

    bool Enabled(bool combo, bool add, bool clone, bool remove) const noexcept {
        return tab->ProfileCombo()->IsEnabled() == combo && tab->AddButton()->IsEnabled() == add &&
               tab->CloneButton()->IsEnabled() == clone &&
               tab->RemoveButton()->IsEnabled() == remove;
    }

    // 지우기 물음에 답한다(0 예, 1 아니요).
    bool Answer(usize button) noexcept {
        const bool pressed =
            tab->RemoveDialog() != nullptr && tab->RemoveDialog()->PressButton(button).IsOk();
        return window.DialogFrame() && pressed;
    }

    bool Key(input::Key key) noexcept {
        const input::InputEvent down = input::InputEvent::KeyDown(key);
        const ui::KeyEvent event{.input = down, .chord = {.key = key, .control = true}};
        return tab->OnKeyEvent(event).IsHandled();
    }

    SettingsRig rig;
    PreviewHost worlds;
    ui::DialogBench window;
    editor::EditorCommands commands;
    ui::CommandSet generic;
    editor::CommandSetToken token;
    editor::InspectorValueEditors editors;
    UniquePtr<EditorPreviewScene> own;
    UniquePtr<EditorPreviewScene> other;
    // 탭이 쥔 편집 창구다(탭의 Release까지).
    editor::SettingsSectionEditing* section = nullptr;
    SharedPtr<PreviewSceneSettings> tab;
    // OpenOtherTab이 연 탭이다(화면 트리 밖 — Refresh를 직접 부른다).
    SharedPtr<PreviewSceneSettings> otherTab;
    bool ready = false;
};

// 조명을 bench의 설정 세션에 저장하는 뷰포트 모듈 대역이다.
struct RigStore final : editor::EditorViewportModuleApi {
    explicit RigStore(TabBench& owner) noexcept : bench(owner) {
    }

    Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(editor::PreviewSceneSettingsArgs) noexcept override {
        return Result<SharedPtr<PreviewSceneSettings>>::Failure(ErrorCode::Unsupported);
    }

    Result<void> StorePreviewRig(config::ConfigContext& settings,
                                 const PreviewRigState& rig) noexcept override {
        CHECK(&settings == bench.rig.config.Get());
        ++stores;
        return PreviewProfileEdits(bench.rig.allocator, *bench.section).SetRig(rig);
    }

    Result<void> SelectPreviewProfile(config::ConfigContext& settings,
                                      usize index) noexcept override {
        CHECK(&settings == bench.rig.config.Get());
        return PreviewProfileEdits(bench.rig.allocator, *bench.section).Select(index);
    }

    TabBench& bench;
    int32 stores = 0;
};

// bench의 own 장면을 보이는 viewport다. 창 host에 붙는다.
struct RigViewport {
    explicit RigViewport(TabBench& owner) noexcept
        : bench(owner), store(owner), views(owner.rig.allocator), commands(owner.rig.allocator),
          set(owner.rig.allocator) {
        Allocator& allocator = owner.rig.allocator;
        if (!editor::DefineEditorViewportCommands(set)) {
            return;
        }

        auto registered = commands.RegisterSet(editor::EditorViewportCommandSetName, set);
        auto made = SharedPtr<editor::EditorPreviewViewport>::TryMake(
            allocator, allocator, owner.window.owner.shaper,
            editor::EditorPreviewViewportArgs{
                .views = &views, .commands = &commands, .profiles = &store});
        if (!registered || !made || !made.Value()->Initialize()) {
            return;
        }

        token = Move(registered.Value());
        element = made.Value();
        element->SetScene(owner.own.Get());
        ready = owner.window.owner.host->TryAddChild(element).IsOk() && owner.window.owner.Frame();
    }

    ~RigViewport() noexcept {
        if (element) {
            element->SetScene(nullptr);
            (void)bench.window.owner.host->RemoveChild(*element);
        }
    }

    // key를 누른 채 아래로 끈다. by가 0이면 움직이지 않는다. held는 단추를 놓기 전에 장면이 보내는
    // 시간(초)이다.
    bool Drag(input::Key key, float by, double held = 0.0) noexcept {
        auto bounds = element->View().GetGeometry().WindowBounds();
        if (!bounds) {
            return false;
        }

        const input::InputEvent down = input::InputEvent::KeyDown(key);
        const input::InputEvent up = input::InputEvent::KeyUp(key);
        ui::PointerEvent pointer{ui::PointerEventType::Down, bounds.Value().Center()};
        pointer.button = input::MouseButton::Left;
        const bool taken =
            element->OnKeyEvent({.input = down, .chord = {.key = key}}).IsHandled() &&
            element->View().OnPointerEvent(pointer).handled;
        if (by != 0.0f) {
            pointer.type = ui::PointerEventType::Move;
            pointer.position.y += by;
            (void)element->View().OnPointerEvent(pointer);
        }

        if (held > 0.0) {
            bench.own->UpdateFrame(held);
        }

        pointer.type = ui::PointerEventType::Up;
        (void)element->View().OnPointerEvent(pointer);
        return taken && element->OnKeyEvent({.input = up, .chord = {.key = key}}).IsHandled();
    }

    // 툴바의 프로필 메뉴를 펼친 패널로 짓는다(실패하면 null).
    SharedPtr<ui::MenuPanel> MakeMenu() noexcept {
        Allocator* labels = &bench.rig.allocator;
        SharedPtr<ui::TextShaper> shaper = bench.window.owner.shaper;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            *labels, *labels, bench.window.owner.app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder menu(context.Value(), nullptr);
        if (!editor::FillPreviewSceneMenu(menu, *element)) {
            return {};
        }

        auto panel = menu.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>{};
    }

    TabBench& bench;
    RigStore store;
    editor::SceneViewRegistry views;
    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    SharedPtr<editor::EditorPreviewViewport> element;
    bool ready = false;
};

// panel의 항목을 순서대로 모은다(제목과 구분선은 뺀다).
usize CollectRows(ui::MenuPanel& panel, Span<ui::MenuRow*> out) noexcept {
    usize count = 0;
    for (usize index = 0; index < panel.ChildCount(); ++index) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel.ChildAt(index));
        if (row != nullptr && count < out.Size()) {
            out[count] = row;
            ++count;
        }
    }

    return count;
}

} // namespace

// 조명 상태를 한 번에 쓴다: 실행 취소 하나이고 열린 미리보기와 행이 따라간다. 같은 값이면 기록하지
// 않는다.
TEST(PreviewSceneSettings_SetRig) {
    UserFolder folder("preview-rig");
    {
        TabBench bench(folder.Options(), ThreeProfiles);
        REQUIRE(bench.ready);
        PreviewProfileEdits edits(bench.rig.allocator, *bench.section);
        PreviewRigState rig = bench.own->Rig();
        CHECK(rig.skyRotation == 20.0);
        REQUIRE(edits.SetRig(rig));
        CHECK(bench.History().UndoCount() == 0u);

        rig = {.lightPitch = -10.0,
               .lightYaw = 30.0,
               .skyRotation = 90.0,
               .showEnvironment = false,
               .showFloor = false,
               .postProcessing = false};
        REQUIRE(edits.SetRig(rig));
        bench.Refresh();
        CHECK(bench.History().UndoCount() == 1u);
        const AssetPreviewProfile& stored = bench.rig.Settings().profiles[1];
        CHECK(stored.directionalLightPitch == -10.0f && stored.directionalLightYaw == 30.0f);
        CHECK(stored.skyRotation == 90.0f && !stored.showEnvironment && !stored.showFloor);
        CHECK(!stored.postProcessing);
        CHECK(bench.rig.Settings().profiles[0].skyRotation == 10.0f);
        CHECK(bench.RowNumber(RotationRow) == 90.0f);
        for (EditorPreviewScene* scene : {bench.own.Get(), bench.other.Get()}) {
            CHECK(scene->LightPitch() == -10.0 && scene->LightYaw() == 30.0);
            CHECK(scene->SkyRotation() == 90.0);
            CHECK(!scene->IsEnvironmentVisible() && !scene->IsFloorVisible());
            CHECK(!scene->IsPostProcessingEnabled());
        }

        REQUIRE(edits.SetRig(rig));
        CHECK(bench.History().UndoCount() == 1u);
        REQUIRE(bench.History().Undo());
        bench.Refresh();
        CHECK(bench.other->SkyRotation() == 20.0 && bench.other->IsFloorVisible());
        REQUIRE(bench.History().Redo());
    }

    SettingsRig again(folder.Options());
    REQUIRE(again.ready);
    REQUIRE(again.Settings().profiles.Size() == 3);
    CHECK(again.Settings().profiles[1].skyRotation == 90.0f);
    CHECK(!again.Settings().profiles[1].showFloor);
    CHECK(!again.Settings().profiles[1].postProcessing);
}

// 범위 밖의 각을 적은 프로필도 같은 모습이면 쓰지 않는다. 다른 값만 바꾸면 그 각은 그대로다.
TEST(PreviewSceneSettings_SetRigKeepsUntouchedAngles) {
    UserFolder folder("preview-rig-range");
    TabBench bench(
        folder.Options(),
        R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 360, "directionalLightYaw": 270}]}})");
    REQUIRE(bench.ready);
    PreviewProfileEdits edits(bench.rig.allocator, *bench.section);
    PreviewRigState rig = bench.own->Rig();
    CHECK(rig.skyRotation == 0.0 && rig.lightYaw == -90.0);
    REQUIRE(edits.SetRig(rig));
    CHECK(bench.History().UndoCount() == 0u);
    rig.showFloor = false;
    REQUIRE(edits.SetRig(rig));
    const AssetPreviewProfile& stored = bench.rig.Settings().profiles[0];
    CHECK(!stored.showFloor);
    CHECK(stored.skyRotation == 360.0f && stored.directionalLightYaw == 270.0f);
}

// 설정 화면이 하나도 열려 있지 않아도 저장한 기록이 남아 나중에 연 화면에서 되돌린다. 바깥에서 바뀐
// 뒤에도 저장되고, 더 강한 층이 가린 값은 실패로 알린다.
TEST(PreviewSceneSettings_StoreKeepsUndo) {
    UserFolder folder("preview-rig-store");
    SettingsRig rig(folder.Options());
    REQUIRE(rig.ready);
    PreviewProfileStore store(rig.allocator);
    PreviewRigState state = editor::PreviewRigOf(rig.Settings().profiles[0]);
    state.skyRotation = 45.0;
    CHECK(store.StoreRig(*rig.config, state).Error() == ErrorCode::NotReady);
    int32 opened = 0;
    store.Start(PreviewProfileStore::OpenHook::CreateLambda(
        [&rig, &opened](config::ConfigContext& settings) noexcept {
            ++opened;
            return rig.sessions->Edit(settings, GeneratedType<AssetPreviewSettings>::Id());
        }));
    REQUIRE(store.StoreRig(*rig.config, state));
    CHECK(rig.Settings().profiles[0].skyRotation == 45.0f);
    {
        auto screen = rig.sessions->Edit(*rig.config, GeneratedType<AssetPreviewSettings>::Id());
        REQUIRE(screen);
        editor::TransactionHistory& history = screen.Value()->Document().History();
        CHECK(history.UndoCount() == 1u);
        REQUIRE(history.Undo());
        CHECK(rig.Settings().profiles[0].skyRotation == 0.0f);
    }

    REQUIRE(rig.ChangeOutside(ThreeProfiles));
    // 프로필 고르기도 같은 길로 저장한다. 없는 번호는 거절한다.
    REQUIRE(store.Select(*rig.config, 2));
    CHECK(rig.Settings().selectedProfile == 2);
    CHECK(!store.Select(*rig.config, 3));
    CHECK(rig.Settings().selectedProfile == 2);
    REQUIRE(store.Select(*rig.config, 1));
    state = editor::PreviewRigOf(rig.Settings().profiles[1]);
    state.lightPitch = -15.0;
    REQUIRE(store.StoreRig(*rig.config, state));
    CHECK(rig.Settings().profiles[1].directionalLightPitch == -15.0f);
    CHECK(opened == 1);

    REQUIRE(rig.config->ReplaceLayerText(config::ConfigLayer::Session, OutsideTag, "Editor",
                                         "<override>", TwoProfiles));
    REQUIRE(rig.config->Sync());
    state.lightPitch = -25.0;
    CHECK(store.StoreRig(*rig.config, state).Error() == ErrorCode::IoError);
    store.Release();
    CHECK(store.StoreRig(*rig.config, state).Error() == ErrorCode::NotReady);
}

// 고칠 프로필이 없으면 아무것도 쓰지 않고, 쓸 층이 없으면 거절한다.
TEST(PreviewSceneSettings_SetRigWithoutProfile) {
    UserFolder folder("preview-rig-empty");
    TabBench empty(folder.Options(), NoProfiles);
    REQUIRE(empty.ready);
    PreviewProfileEdits edits(empty.rig.allocator, *empty.section);
    REQUIRE(edits.SetRig({.skyRotation = 45.0}));
    CHECK(empty.rig.Settings().profiles.IsEmpty());
    CHECK(empty.History().UndoCount() == 0u);

    TabBench readOnly;
    REQUIRE(readOnly.ready);
    PreviewProfileEdits refused(readOnly.rig.allocator, *readOnly.section);
    CHECK(refused.SetRig({.skyRotation = 45.0}).Error() == ErrorCode::PermissionDenied);
    CHECK(readOnly.rig.Settings().profiles[0].skyRotation == 0.0f);
}

// viewport에서 돌린 조명은 놓을 때 한 번 저장되고 다른 미리보기도 따라간다. 돌리지 않았으면
// 저장하지 않는다. 바닥 켜고 끄기도 저장한다.
TEST(PreviewSceneSettings_ViewportStoresRig) {
    UserFolder folder("preview-rig-view");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    {
        RigViewport viewport(bench);
        REQUIRE(viewport.ready);
        REQUIRE(viewport.Drag(input::Key::L, 0.0f));
        CHECK(viewport.store.stores == 0);

        const double pitch = bench.own->LightPitch();
        constexpr float dragged = 50.0f;
        REQUIRE(viewport.Drag(input::Key::L, dragged));
        CHECK(viewport.store.stores == 1);
        CHECK(bench.own->LightPitch() > pitch);
        CHECK(bench.other->LightPitch() == bench.own->LightPitch());
        CHECK(static_cast<double>(bench.rig.Settings().profiles[0].directionalLightPitch) ==
              bench.own->LightPitch());
        CHECK(bench.History().UndoCount() == 1u);

        REQUIRE(viewport.element->Commands() != nullptr);
        CHECK(viewport.element->Commands()->Execute(editor::EditorViewportToggleFloorCommand));
        CHECK(!bench.rig.Settings().profiles[0].showFloor);
        CHECK(!bench.other->IsFloorVisible());
        CHECK(
            viewport.element->Commands()->Execute(editor::EditorViewportToggleEnvironmentCommand));
        CHECK(!bench.rig.Settings().profiles[0].showEnvironment);
        CHECK(viewport.store.stores == 3 && bench.History().UndoCount() == 3u);
        REQUIRE(bench.History().Undo());
        CHECK(bench.own->IsEnvironmentVisible() && bench.other->IsEnvironmentVisible());
    }
}

// 스스로 돈 조명은 저장하지 않는다. 바닥을 끄는 저장에도 돈 각이 들어가지 않고, 빛을 직접 돌리면
// 지금 각을 저장한다. 다른 프로필을 고르면 그 프로필의 각이다.
TEST(PreviewSceneSettings_RotationIsNotStored) {
    UserFolder folder("preview-rig-turn");
    TabBench bench(
        folder.Options(),
        R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10, "rotateLighting": true, "rotationSpeed": 30}, {"name": "B", "skyRotation": 10}]}})");
    REQUIRE(bench.ready);
    RigViewport viewport(bench);
    REQUIRE(viewport.ready);
    REQUIRE(viewport.element->Commands() != nullptr);
    CHECK(bench.own->IsLightingRotating());
    bench.own->UpdateFrame(1.0);
    CHECK(bench.own->SkyRotation() == 40.0);
    CHECK(bench.History().UndoCount() == 0u);
    CHECK(viewport.element->Commands()->Execute(editor::EditorViewportToggleFloorCommand));
    CHECK(!bench.rig.Settings().profiles[0].showFloor);
    CHECK(bench.rig.Settings().profiles[0].skyRotation == 10.0f);
    CHECK(bench.own->SkyRotation() == 40.0);

    // 끄는 동안에는 돌지 않고, 놓으면 다시 돈다.
    REQUIRE(viewport.Drag(input::Key::L, 20.0f, 1.0));
    CHECK(bench.rig.Settings().profiles[0].skyRotation == 40.0f);
    CHECK(bench.own->IsLightingRotating() && bench.own->SkyRotation() == 40.0);

    bench.own->UpdateFrame(1.0);
    CHECK(bench.own->SkyRotation() == 70.0);
    CHECK(viewport.element->Commands()->Execute(editor::EditorViewportNextProfileCommand));
    CHECK(!bench.own->IsLightingRotating() && bench.own->SkyRotation() == 10.0);
}

// 장면이 고른 프로필을 적용하지 못했어도 켜고 끄기는 그 프로필의 값 하나만 바꾼다(장면에 남은 앞
// 프로필의 각을 쓰지 않는다).
TEST(PreviewSceneSettings_ToggleKeepsProfileValues) {
    UserFolder folder("preview-toggle-failed");
    TabBench bench(
        folder.Options(),
        R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10, "directionalLightYaw": 15}, {"name": "B", "skyRotation": 20, "directionalLightYaw": 25, "showEnvironment": false, "directionalLightIntensity": -1}]}})");
    REQUIRE(bench.ready);
    RigViewport viewport(bench);
    REQUIRE(viewport.ready);
    REQUIRE(viewport.element->Commands() != nullptr);
    CHECK(viewport.element->Commands()->Execute(editor::EditorViewportNextProfileCommand));
    REQUIRE(bench.rig.Settings().selectedProfile == 1);
    CHECK(viewport.element->Commands()->Execute(editor::EditorViewportToggleFloorCommand));
    const AssetPreviewProfile& stored = bench.rig.Settings().profiles[1];
    CHECK(!stored.showFloor && !stored.showEnvironment);
    CHECK(stored.skyRotation == 20.0f && stored.directionalLightYaw == 25.0f);
}

// 목록이 줄어 같은 번호가 다른 프로필이 되면 저장된 각에서 시작한다.
TEST(PreviewSceneSettings_ChangedListRestartsRotation) {
    UserFolder folder("preview-rig-list");
    TabBench bench(
        folder.Options(),
        R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10, "rotateLighting": true, "rotationSpeed": 30}, {"name": "B", "skyRotation": 10, "rotateLighting": true, "rotationSpeed": 30}]}})");
    REQUIRE(bench.ready);
    bench.own->UpdateFrame(1.0);
    CHECK(bench.own->SkyRotation() == 40.0);
    REQUIRE(bench.rig.ChangeOutside(
        R"({"AssetPreview": {"profiles": [{"name": "B", "skyRotation": 10, "rotateLighting": true, "rotationSpeed": 30}]}})"));
    CHECK(bench.own->SkyRotation() == 10.0);
}

// 툴바의 메뉴는 프로필마다 라디오 하나, 장면 옵션 셋, 설정 탭 여는 줄이다(UE와 같은 순서). 고르면
// 실행 취소 하나이고 다른 미리보기도 따라간다. 이름이 빈 프로필은 번호로 보인다.
TEST(PreviewSceneSettings_ProfileMenu) {
    UserFolder folder("preview-menu");
    TabBench bench(
        folder.Options(),
        R"({"AssetPreview": {"profiles": [{"name": "A", "skyRotation": 10}, {"name": "", "skyRotation": 20}]}})");
    REQUIRE(bench.ready);
    RigViewport viewport(bench);
    REQUIRE(viewport.ready);
    ui::MenuRow* rows[8] = {};
    {
        const SharedPtr<ui::MenuPanel> panel = viewport.MakeMenu();
        REQUIRE(panel);
        // 탭 여는 함수가 없으면 마지막 줄이 없다.
        CHECK(CollectRows(*panel, rows) == 5u);
    }

    int32 opened = 0;
    viewport.element->SetOpenSettings(
        Delegate<void()>::CreateLambda([&opened]() noexcept { ++opened; }));
    const SharedPtr<ui::MenuPanel> panel = viewport.MakeMenu();
    REQUIRE(panel);
    REQUIRE(CollectRows(*panel, rows) == 6u);
    constexpr StringView Labels[] = {"A",     "Profile 2",       "Background",
                                     "Floor", "Post Processing", "Preview Scene Settings..."};
    for (usize index = 0; index < 6; ++index) {
        CHECK(rows[index]->LabelText() == Labels[index]);
        CHECK(rows[index]->CheckKind() == (index < 2   ? ui::MenuCheckKind::Radio
                                           : index < 5 ? ui::MenuCheckKind::Check
                                                       : ui::MenuCheckKind::None));
    }

    CHECK(rows[0]->IsChecked() && !rows[1]->IsChecked());
    CHECK(rows[2]->IsChecked() && rows[3]->IsChecked() && rows[4]->IsChecked());
    rows[1]->Invoke();
    CHECK(!rows[0]->IsChecked() && rows[1]->IsChecked());
    CHECK(bench.rig.Settings().selectedProfile == 1);
    CHECK(bench.own->SkyRotation() == 20.0 && bench.other->SkyRotation() == 20.0);
    CHECK(bench.History().UndoCount() == 1u);
    rows[4]->Invoke();
    CHECK(!rows[4]->IsChecked() && !bench.rig.Settings().profiles[1].postProcessing);
    CHECK(!bench.other->IsPostProcessingEnabled());
    rows[5]->Invoke();
    CHECK(opened == 1);
}

// 목록이 비면 메뉴에 프로필 묶음이 없고, 장면 옵션은 장면에만 남는다.
TEST(PreviewSceneSettings_ProfileMenuWithoutProfiles) {
    UserFolder folder("preview-menu-empty");
    TabBench bench(folder.Options(), NoProfiles);
    REQUIRE(bench.ready);
    RigViewport viewport(bench);
    REQUIRE(viewport.ready);
    const SharedPtr<ui::MenuPanel> panel = viewport.MakeMenu();
    REQUIRE(panel);
    ui::MenuRow* rows[8] = {};
    REQUIRE(CollectRows(*panel, rows) == 3u);
    CHECK(rows[0]->LabelText() == "Background");
    rows[2]->Invoke();
    CHECK(!bench.own->IsPostProcessingEnabled() && bench.other->IsPostProcessingEnabled());
    CHECK(!viewport.element->Commands()->IsEnabled(editor::EditorViewportNextProfileCommand));
}

// 다음·앞 프로필은 끝에서 반대쪽 끝으로 간다. 프로필이 하나면 꺼진다.
TEST(PreviewSceneSettings_StepsProfiles) {
    UserFolder folder("preview-step");
    TabBench bench(folder.Options(), ThreeProfiles);
    REQUIRE(bench.ready);
    RigViewport viewport(bench);
    REQUIRE(viewport.ready);
    REQUIRE(viewport.element->Commands() != nullptr);
    const ui::CommandList& commands = *viewport.element->Commands();
    const auto step = [&](Guid command) noexcept {
        return commands.Execute(command) ? bench.rig.Settings().selectedProfile : -1;
    };
    CHECK(step(editor::EditorViewportNextProfileCommand) == 2);
    CHECK(step(editor::EditorViewportNextProfileCommand) == 0);
    CHECK(step(editor::EditorViewportPreviousProfileCommand) == 2);
    CHECK(step(editor::EditorViewportPreviousProfileCommand) == 1);
    CHECK(bench.other->SkyRotation() == 20.0);
    CHECK(bench.History().UndoCount() == 4u);

    REQUIRE(bench.rig.ChangeOutside(R"({"AssetPreview": {"profiles": [{"name": "A"}]}})"));
    CHECK(!commands.IsEnabled(editor::EditorViewportNextProfileCommand));
    CHECK(!commands.IsEnabled(editor::EditorViewportPreviousProfileCommand));
}

// 행에 쓴 값은 설정과 열린 미리보기 둘에 가고 사용자 층에 저장된다. 새 세션이 그 값을 읽는다.
TEST(PreviewSceneSettings_EditReachesScenesAndUserLayer) {
    UserFolder folder("preview-edit");
    {
        TabBench bench(folder.Options());
        REQUIRE(bench.ready);
        CHECK(bench.own->FollowSettings(*bench.rig.config).Error() == ErrorCode::AlreadyExists);
        CHECK(bench.Selected(0, editor::DefaultPreviewProfileName));
        REQUIRE(bench.Row(RotationRow).IsValid());
        CHECK(bench.Row(RotationRow).IsEditable());
        // 목록과 고른 번호는 위쪽 줄이 고치므로 행이 없다.
        CHECK(!bench.Row("SettingsSectionObject/value").IsValid());
        auto written = bench.Row(RotationRow).Set(bench.Number(90.0f));
        REQUIRE(written && written.Value().IsSuccess());
        CHECK(bench.rig.Settings().profiles[0].skyRotation == 90.0f);
        CHECK(bench.own->SkyRotation() == 90.0);
        CHECK(bench.other->SkyRotation() == 90.0);
        CHECK(bench.History().UndoCount() == 1u);
    }

    SettingsRig again(folder.Options());
    REQUIRE(again.ready);
    REQUIRE(again.Settings().profiles.Size() == 1);
    CHECK(again.Settings().profiles[0].skyRotation == 90.0f);
    CHECK(again.Settings().profiles[0].name.View() == editor::DefaultPreviewProfileName);
}

// 값을 끄는 동안에는 탭이 선 창의 미리보기만 따라가고, 놓으면 모두 바뀐다. 취소하면 되돌아온다.
TEST(PreviewSceneSettings_DragFollowsOwnScene) {
    UserFolder folder("preview-drag");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    const editor::FieldHandle row = bench.Row(RotationRow);
    auto step = row.BeginDrag();
    REQUIRE(step && step.Value().IsSuccess());
    step = row.UpdateDrag(bench.Number(45.0f));
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    CHECK(bench.own->SkyRotation() == 45.0);
    CHECK(bench.other->SkyRotation() == 0.0);
    CHECK(bench.rig.Settings().profiles[0].skyRotation == 0.0f);

    step = row.CommitDrag(bench.Number(60.0f));
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    CHECK(bench.own->SkyRotation() == 60.0);
    CHECK(bench.other->SkyRotation() == 60.0);
    CHECK(bench.History().UndoCount() == 1u);

    step = row.BeginDrag();
    REQUIRE(step && step.Value().IsSuccess());
    step = row.UpdateDrag(bench.Number(200.0f));
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    CHECK(bench.own->SkyRotation() == 200.0);
    step = row.CancelDrag();
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    CHECK(bench.own->SkyRotation() == 60.0);
    CHECK(bench.other->SkyRotation() == 60.0);
    CHECK(bench.History().UndoCount() == 1u);
}

// 창 둘에 탭이 열려 있어도 끄는 탭의 창만 따라간다. 놓으면 다른 창과 그 탭의 행도 바뀐다.
TEST(PreviewSceneSettings_DragSkipsOtherTab) {
    UserFolder folder("preview-two");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.OpenOtherTab());
    const editor::FieldHandle row = bench.Row(RotationRow);
    auto step = row.BeginDrag();
    REQUIRE(step && step.Value().IsSuccess());
    CHECK(bench.tab->Details()->IsDragging());
    CHECK(!bench.otherTab->Details()->IsDragging());
    step = row.UpdateDrag(bench.Number(45.0f));
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    bench.otherTab->Refresh();
    CHECK(bench.own->SkyRotation() == 45.0);
    CHECK(bench.other->SkyRotation() == 0.0);

    step = row.CommitDrag(bench.Number(60.0f));
    REQUIRE(step && step.Value().IsSuccess());
    bench.tab->Refresh();
    bench.otherTab->Refresh();
    bench.otherTab->Details()->FlushPending();
    CHECK(!bench.tab->Details()->IsDragging());
    CHECK(bench.own->SkyRotation() == 60.0);
    CHECK(bench.other->SkyRotation() == 60.0);
    FieldValue shown(bench.rig.allocator);
    REQUIRE(bench.otherTab->Details()->FindField(RotationRow).Read(shown));
    CHECK(shown.float32 == 60.0f);
}

// 행은 범주마다 AssetPreviewProfile의 선언 순서로 선다.
TEST(PreviewSceneSettings_RowOrder) {
    constexpr StringView Rows[] = {
        "SettingsSectionObject/Profile/name",
        "SettingsSectionObject/Lighting/directionalLightIntensity",
        "SettingsSectionObject/Lighting/directionalLightColor",
        "SettingsSectionObject/Lighting/directionalLightPitch",
        "SettingsSectionObject/Lighting/directionalLightYaw",
        "SettingsSectionObject/Lighting/skyLightIntensity",
        "SettingsSectionObject/Lighting/skyRotation",
        "SettingsSectionObject/Lighting/rotateLighting",
        "SettingsSectionObject/Lighting/rotationSpeed",
        "SettingsSectionObject/Lighting/exposureCompensation",
        "SettingsSectionObject/Environment/showEnvironment",
        "SettingsSectionObject/Environment/showFloor",
        "SettingsSectionObject/Post Processing/postProcessing",
    };
    const Span<const StringView> expected(Rows);
    UserFolder folder("preview-order");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    const ui::PropertyGridSource& source = bench.tab->Details()->Grid()->Source();
    usize shown = 0;
    for (uint32 root = 0; root < source.RootCount(); ++root) {
        const uint64 category = source.RootKey(root);
        for (uint32 child = 0; child < source.ChildCount(category); ++child, ++shown) {
            REQUIRE(shown < expected.Size());
            CHECK(source.ChildKey(category, child) == bench.Row(expected[shown]).Key());
        }
    }

    CHECK(shown == expected.Size());
}

// 더하기는 기본값 프로필을, 복제는 고른 프로필의 값을 끝에 넣고 고른다. 이름은 겹치지 않는다.
// 동작마다 실행 취소 하나이고 콤보·행이 고른 프로필을 따른다.
TEST(PreviewSceneSettings_AddCloneSelect) {
    UserFolder folder("preview-add");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    CHECK(bench.Enabled(true, true, true, false));
    REQUIRE(bench.Row(RotationRow).Set(bench.Number(90.0f)));
    REQUIRE(bench.tab->AddProfile());
    bench.Refresh();
    REQUIRE(bench.rig.Settings().profiles.Size() == 2);
    CHECK(bench.Selected(1, "Profile_1"));
    CHECK(bench.rig.Settings().profiles[1].skyRotation == 0.0f);
    CHECK(bench.RowNumber(RotationRow) == 0.0f);
    CHECK(bench.own->SkyRotation() == 0.0 && bench.other->SkyRotation() == 0.0);
    CHECK(bench.Enabled(true, true, true, true));
    CHECK(bench.History().UndoCount() == 2u);

    // 콤보에서 고른다.
    REQUIRE(bench.tab->ProfileCombo()->Select(0));
    bench.Refresh();
    CHECK(bench.Selected(0, editor::DefaultPreviewProfileName));
    CHECK(bench.RowNumber(RotationRow) == 90.0f);
    CHECK(bench.own->SkyRotation() == 90.0 && bench.other->SkyRotation() == 90.0);
    CHECK(bench.History().UndoCount() == 3u);

    REQUIRE(bench.Row("SettingsSectionObject/Environment/showFloor").IsValid());
    REQUIRE(bench.tab->CloneProfile());
    bench.Refresh();
    REQUIRE(bench.rig.Settings().profiles.Size() == 3);
    const AssetPreviewProfile& cloned = bench.rig.Settings().profiles[2];
    const AssetPreviewProfile& source = bench.rig.Settings().profiles[0];
    CHECK(bench.Selected(2, "Profile_2"));
    CHECK(cloned.skyRotation == 90.0f);
    CHECK(cloned.directionalLightColor.r == source.directionalLightColor.r);
    CHECK(cloned.showFloor == source.showFloor);
    CHECK(bench.History().UndoCount() == 4u);

    // 한 번씩 되돌리고 다시 한다.
    REQUIRE(bench.History().Undo());
    bench.Refresh();
    CHECK(bench.rig.Settings().profiles.Size() == 2);
    CHECK(bench.Selected(0, editor::DefaultPreviewProfileName));
    REQUIRE(bench.History().Undo());
    bench.Refresh();
    CHECK(bench.Selected(1, "Profile_1"));
    REQUIRE(bench.History().Undo());
    bench.Refresh();
    CHECK(bench.rig.Settings().profiles.Size() == 1);
    CHECK(bench.Selected(0, editor::DefaultPreviewProfileName));
    CHECK(bench.Enabled(true, true, true, false));
    REQUIRE(bench.History().Redo());
    bench.Refresh();
    CHECK(bench.Selected(1, "Profile_1"));
}

// 이름을 바꾸면 콤보가 따라가고, 같은 이름이 둘이어도 고른 번호가 맞다.
TEST(PreviewSceneSettings_RenameFollows) {
    UserFolder folder("preview-name");
    TabBench bench(folder.Options(), ThreeProfiles);
    REQUIRE(bench.ready);
    CHECK(bench.Selected(1, "B"));
    FieldValue name(bench.rig.allocator);
    name.kind = ValueKind::Utf8String;
    REQUIRE(name.string.TryAssign("A"));
    REQUIRE(bench.Row(NameRow).IsValid());
    auto written = bench.Row(NameRow).Set(name);
    REQUIRE(written && written.Value().IsSuccess());
    bench.Refresh();
    CHECK(bench.Selected(1, "A"));
    CHECK(bench.RowNumber(RotationRow) == 20.0f);
}

// 지우기는 물은 뒤에 한다: 아니요는 그대로, 예는 지우고 앞 프로필을 고른다(실행 취소 하나).
TEST(PreviewSceneSettings_RemoveAsks) {
    UserFolder folder("preview-remove");
    TabBench bench(folder.Options(), ThreeProfiles);
    REQUIRE(bench.ready);
    REQUIRE(bench.tab->RequestRemoveProfile());
    CHECK(bench.tab->RequestRemoveProfile().Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.Answer(1));
    CHECK(bench.rig.Settings().profiles.Size() == 3);

    REQUIRE(bench.tab->RequestRemoveProfile());
    REQUIRE(bench.Answer(0));
    bench.Refresh();
    REQUIRE(bench.rig.Settings().profiles.Size() == 2);
    CHECK(bench.rig.Settings().profiles[1].name.View() == "C");
    CHECK(bench.Selected(0, "A"));
    CHECK(bench.RowNumber(RotationRow) == 10.0f);
    CHECK(bench.own->SkyRotation() == 10.0 && bench.other->SkyRotation() == 10.0);
    CHECK(bench.History().UndoCount() == 1u);
    REQUIRE(bench.History().Undo());
    bench.Refresh();
    CHECK(bench.rig.Settings().profiles.Size() == 3);
    CHECK(bench.Selected(1, "B"));

    // 첫 프로필을 지우면 새 첫 프로필이다.
    REQUIRE(bench.tab->ProfileCombo()->Select(0));
    REQUIRE(bench.tab->RequestRemoveProfile());
    REQUIRE(bench.Answer(0));
    bench.Refresh();
    CHECK(bench.Selected(0, "B"));
}

// 묻는 사이 목록이 바뀌면 다른 프로필을 지우지 않는다. 탭을 놓으면 물음이 닫힌다.
TEST(PreviewSceneSettings_RemoveChecksChangedList) {
    UserFolder folder("preview-stale");
    TabBench bench(folder.Options(), ThreeProfiles);
    REQUIRE(bench.ready);
    REQUIRE(bench.tab->RequestRemoveProfile());
    REQUIRE(bench.rig.ChangeOutside(TwoProfiles));
    REQUIRE(bench.Answer(0));
    REQUIRE(bench.rig.Settings().profiles.Size() == 2);
    CHECK(bench.Selected(1, "D"));

    REQUIRE(bench.tab->RequestRemoveProfile());
    CHECK(bench.window.service->open != 0);
    bench.tab->Release();
    CHECK(bench.window.service->open == 0);
    CHECK(!bench.tab->HasSettings());
    CHECK(bench.tab->AddProfile().Error() == ErrorCode::PermissionDenied);
    CHECK(bench.tab->RequestRemoveProfile().Error() == ErrorCode::PermissionDenied);
    CHECK(bench.rig.Settings().profiles.Size() == 2);
}

// 목록이 비면 안내 글이고 Add만 켜진다. 더하면 행이 선다.
TEST(PreviewSceneSettings_EmptyList) {
    UserFolder folder("preview-empty");
    TabBench bench(folder.Options(), NoProfiles);
    REQUIRE(bench.ready);
    CHECK(bench.Enabled(false, true, false, false));
    CHECK(!bench.tab->Details()->IsShowingGrid());
    CHECK(bench.tab->CloneProfile().Error() == ErrorCode::PermissionDenied);
    REQUIRE(bench.tab->AddProfile());
    bench.Refresh();
    CHECK(bench.Selected(0, "Profile_0"));
    CHECK(bench.tab->Details()->IsShowingGrid());
    CHECK(bench.Row(RotationRow).IsValid());
    CHECK(bench.Enabled(true, true, true, false));
}

// 저장할 층이 없으면 보이기만 한다.
TEST(PreviewSceneSettings_ReadOnlyWithoutUserLayer) {
    TabBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Enabled(false, false, false, false));
    REQUIRE(bench.Row(RotationRow).IsValid());
    CHECK(!bench.Row(RotationRow).IsEditable());
    CHECK(!bench.tab->AddProfile());
    CHECK(bench.tab->RequestRemoveProfile().Error() == ErrorCode::PermissionDenied);
    CHECK(bench.rig.Settings().profiles.Size() == 1);
}

// 바깥에서 설정을 바꾸면 미리보기는 바로, 콤보와 행은 다음 프레임에 따라간다.
TEST(PreviewSceneSettings_FollowsOutsideChange) {
    UserFolder folder("preview-outside");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.rig.ChangeOutside(ThreeProfiles));
    CHECK(bench.own->SkyRotation() == 20.0 && bench.other->SkyRotation() == 20.0);
    REQUIRE(bench.window.owner.Frame());
    CHECK(bench.tab->ProfileCombo()->OptionCount() == 3u);
    CHECK(bench.Selected(1, "B"));
    bench.Refresh();
    CHECK(bench.RowNumber(RotationRow) == 20.0f);
    REQUIRE(bench.rig.ChangeOutside(TwoProfiles));
    bench.Refresh();
    CHECK(bench.Selected(1, "D"));
    CHECK(bench.RowNumber(RotationRow) == 40.0f);
}

// 탭 안의 Undo·Redo 키는 설정 기록으로 간다.
TEST(PreviewSceneSettings_UndoKeys) {
    UserFolder folder("preview-keys");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    REQUIRE(bench.tab->AddProfile());
    CHECK(bench.Key(input::Key::Z));
    CHECK(bench.rig.Settings().profiles.Size() == 1);
    CHECK(bench.Key(input::Key::Y));
    CHECK(bench.rig.Settings().profiles.Size() == 2);
    CHECK(!bench.Key(input::Key::A));
}

// 좁은 탭에서도 프로필 콤보와 단추 셋이 모두 탭 안에 보인다(UE는 글 단추라 콤보가 사라지고 끝
// 단추가 잘린다).
TEST(PreviewSceneSettings_ToolRowFitsNarrowTab) {
    UserFolder folder("preview-narrow");
    TabBench bench(folder.Options());
    REQUIRE(bench.ready);
    constexpr Vec2 NarrowTab{220, 400};
    // 콤보가 이름을 읽을 만한 최소 폭이다.
    constexpr float ReadableCombo = 80.0f;
    REQUIRE(bench.tab->ArrangeIfNeeded(ui::Geometry::Root(NarrowTab, {})));
    CHECK(bench.tab->ProfileCombo()->GetGeometry().size.x >= ReadableCombo);
    const ui::Button* buttons[] = {bench.tab->AddButton(), bench.tab->CloneButton(),
                                   bench.tab->RemoveButton()};
    for (const ui::Button* button : buttons) {
        const auto bounds = button->GetGeometry().WindowBounds();
        REQUIRE(bounds);
        CHECK(bounds.Value().max.x <= NarrowTab.x && bounds.Value().min.x >= 0);
        CHECK(button->HasToolTip());
    }
}

// 편집 창구가 없으면 안내 글만 있고 아무것도 고치지 않는다.
TEST(PreviewSceneSettings_UnavailableMessage) {
    SystemAllocator allocator;
    auto shaper = ui::MakeShaper(allocator);
    REQUIRE(shaper);
    auto tab =
        SharedPtr<PreviewSceneSettings>::TryMake(allocator, allocator, shaper, ui::Platform{});
    REQUIRE(tab);
    PreviewSceneSettings& settings = *tab.Value();
    REQUIRE(settings.Initialize({}));
    CHECK(settings.Initialize({}).Error() == ErrorCode::AlreadyExists);
    CHECK(!settings.HasSettings());
    CHECK(settings.ProfileCombo() == nullptr && settings.Details() == nullptr);
    CHECK(settings.ChildCount() == 1u);
    settings.Refresh();
    CHECK(settings.AddProfile().Error() == ErrorCode::PermissionDenied);

    auto bare = SharedPtr<PreviewSceneSettings>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>{}, ui::Platform{});
    REQUIRE(bare);
    CHECK(bare.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
}

} // namespace preview_scene_settings_tests_file
