#include "SettingsEditorTestFixture.h"
#include "SettingsViewTestShaper.h"

#include "../Private/SettingsSession.h"
#include "../Private/SettingsView.h"
#include "../Private/StartupProjectLayout.h"

#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorFramework/Shell/StartupProject.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Platform/File.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>
#include <UiFramework/Controls/TextComboBox.h>

// Editor Preferences의 "Load on Startup" 행 시험이다(Docs/Design/RocksStrata 43장 STD262): Loading
// & Saving 절에만 서고, 콤보가 StartupProject를 바꾸며, 되돌리기는 Home Panel이다.
namespace startup_project_layout_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;

namespace {

constexpr StringView StartupRowId = "SettingsSectionObject/Startup/LoadOnStartup";

// 시험 문맥 폴더다(쓰지 않는다 — 쓸 층이 있는지만 정한다).
config::ConfigContextOptions StartupViewOptions() noexcept {
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = "rocks-settings-startup-probe/Engine";
    options.projectDir = "rocks-settings-startup-probe/Game";
    options.projectName = "Game";
    options.userDataDir = "rocks-settings-startup-probe/User";
    return options;
}

// Loading & Saving 절까지 등록한 세션과 Editor Preferences 보기다.
struct StartupScene {
    explicit StartupScene(StartupProject* startup) noexcept
        : fixture(StartupViewOptions()), registration(fixture.types, fixture.allocator),
          sections(fixture.allocator), editors(fixture.allocator) {
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        REQUIRE(fixture.config->RegisterSettings<LoadingSavingSettings>());
        REQUIRE(fixture.config->Sync());
        auto made = UniquePtr<SettingsSession>::TryMake(fixture.allocator, fixture.allocator,
                                                        *fixture.config, fixture.types,
                                                        platform::PhysicalFileSystem(), sections);
        REQUIRE(made);
        session = Move(made.Value());
        REQUIRE(session->Start());
        REQUIRE(RegisterDefaultValueEditors(editors));
        auto shaper =
            SharedPtr<SettingsViewTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        REQUIRE(shaper);
        auto shown = SharedPtr<SettingsView>::TryMake(fixture.allocator, fixture.allocator,
                                                      shaper.Value(), ui::Platform{});
        REQUIRE(shown);
        view = shown.Value();
        REQUIRE(view->Initialize({.session = session.Get(),
                                  .container = SettingsContainer::EditorPreferences,
                                  .editors = &editors,
                                  .viewId = "StartupProjectProbe",
                                  .startupProject = startup}));
    }

    ~StartupScene() noexcept {
        view->Release();
        view.Reset();
        session = nullptr;
        // 문맥이 등록을 빌리므로 등록을 풀기 전에 문맥을 놓는다.
        fixture.config = nullptr;
        CHECK(registration.Unregister());
    }

    bool HasStartupRow() const noexcept {
        return view->Inspector()->FindField(StartupRowId).Key() != 0;
    }

    SettingsFixture fixture;
    ModuleRegistration registration;
    SettingsSections sections;
    InspectorValueEditors editors;
    UniquePtr<SettingsSession> session;
    SharedPtr<SettingsView> view;
};

} // namespace

TEST(StartupProjectLayout_RowStandsOnlyInLoadingSaving) {
    SystemAllocator allocator;
    StartupProject startup(allocator);
    StartupScene scene(&startup);
    REQUIRE(scene.view->Select(GeneratedType<LoadingSavingSettings>::Id()));
    CHECK(scene.HasStartupRow());
    REQUIRE(scene.view->Select(GeneratedType<world_fixture::SettingsProbeEditor>::Id()));
    CHECK(!scene.HasStartupRow());
    REQUIRE(scene.view->Select(GeneratedType<LoadingSavingSettings>::Id()));
    CHECK(scene.HasStartupRow());
}

TEST(StartupProjectLayout_NoStartupMeansNoRow) {
    StartupScene scene(nullptr);
    REQUIRE(scene.view->Select(GeneratedType<LoadingSavingSettings>::Id()));
    CHECK(scene.view->Inspector()->IsShowingGrid());
    CHECK(!scene.HasStartupRow());
}

TEST(StartupProjectLayout_ComboAndResetChangeTheSetting) {
    SettingsFixture fixture;
    StartupProject startup(fixture.allocator);
    StartupProjectLayout layout;
    layout.Initialize(fixture.allocator, &startup, nullptr);
    layout.SetSection(GeneratedType<LoadingSavingSettings>::Id());
    auto base = fixture.types.Acquire(TypeIdOf<SettingsSectionObject>());
    REQUIRE(base);
    // 작성기는 접근 문맥을 빌린다.
    const ObjectAccessContext access = fixture.objects.OwnerAccess();
    InspectorLayoutBuilder builder(fixture.allocator, base.Value(), {}, fixture.objects, access);
    auto shaper = SharedPtr<SettingsViewTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper);
    InspectorRowUi rowUi;
    rowUi.shaper = shaper.Value();
    builder.SetRowUi(rowUi);

    const InspectorInstanceLayout instance = layout.MakeLayout();
    CHECK(instance.type == TypeIdOf<SettingsSectionObject>());
    REQUIRE(instance.customize.Execute(builder));
    REQUIRE(builder.Customs().Size() == 1);
    const InspectorLayoutBuilder::Custom& custom = builder.Customs()[0];
    CHECK(custom.category.View() == "Startup");
    CHECK(custom.row.name.SourcePattern() == "Load on Startup");
    // Home Panel(기본)이면 되돌리기 화살표가 없다.
    CHECK(!custom.row.resetVisible.Execute());

    auto cell = custom.row.makeValue.Execute(fixture.allocator);
    REQUIRE(cell);
    auto* combo = ui::ElementCast<ui::TextComboBox>(cell.Value().Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 0);
    REQUIRE(combo->Select(1, ui::SelectionCause::Pointer));
    CHECK(startup.Mode() == StartupProjectMode::MostRecentProject);
    CHECK(custom.row.resetVisible.Execute());

    custom.row.reset.ExecuteIfBound();
    CHECK(startup.Mode() == StartupProjectMode::HomePanel);
    CHECK(!custom.row.resetVisible.Execute());
}

} // namespace startup_project_layout_tests_file
