#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../SettingsEditor/Tests/SettingsSectionTestSupport.h"
#include "../Private/PreviewSettings/PreviewSceneSettingsSetup.h"
#include "PreviewTestHost.h"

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
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewport.module.generated.h>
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

// Preview Scene Settings 탭 내용의 시험이다(Docs/Design/MeshEditor 13.7·13.9절 MX5d): 고친 값이
// 열린 미리보기 모두에 감, 끄는 동안은 자기 창만, 저장과 다시 읽기, 더하기·복제·지우기·고르기,
// 묻는 사이 바뀐 목록, 단추 켜짐, 바깥 변경, 실행 취소 키, 안내 글.
namespace preview_scene_settings_tests_file {

using namespace rocks;
using editor::AssetPreviewProfile;
using editor::AssetPreviewSettings;
using editor::EditorPreviewScene;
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

} // namespace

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
        "SettingsSectionObject/Lighting/exposureCompensation",
        "SettingsSectionObject/Environment/showEnvironment",
        "SettingsSectionObject/Environment/showFloor",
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
