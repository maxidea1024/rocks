#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsSession.h"
#include "../Private/SettingsView.h"

#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Platform/File.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 설정 보기 시험이다(Docs/Design/RocksStrata 31장 세부 13): 컨테이너마다 범주·절 트리와 첫 절
// 보이기, 범주·절 고르기, 프로젝트 없음 읽기 전용 안내.
namespace settings_view_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;
using world_fixture::SettingsProbeEditor;
using world_fixture::SettingsProbeRender;
using world_fixture::SettingsProbeRules;

namespace {

// 시험 글꼴 대역이다: 코드 포인트마다 고정 폭 클러스터 하나(배치·글자만 본다 — 모듈 시험마다 둔
// 대역과 같은 꼴).
constexpr float ViewTestGlyphAdvance = 8.0f;

class SettingsViewTestShaper final : public ui::TextShaper {
public:
    explicit SettingsViewTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            if (auto added = clusters.TryPushBack(
                    {.byteEnd = offset.Value(), .advance = ViewTestGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

// 시험 문맥 폴더다(쓰지 않는다 — 쓸 층이 있는지만 정한다).
constexpr StringView ViewProbeEngine = "rocks-settings-view-probe/Engine";
constexpr StringView ViewProbeProject = "rocks-settings-view-probe/Game";
constexpr StringView ViewProbeUser = "rocks-settings-view-probe/User";
constexpr StringView ViewProbeProjectName = "Game";

config::ConfigContextOptions ViewOptions(bool project) noexcept {
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = ViewProbeEngine;
    if (project) {
        options.projectDir = ViewProbeProject;
        options.projectName = ViewProbeProjectName;
        options.userDataDir = ViewProbeUser;
    }

    return options;
}

// 세션·값 칸 등록부·보기 하나다.
struct ViewScene {
    ViewScene(bool project, SettingsContainer container) noexcept
        : fixture(ViewOptions(project)), sections(fixture.allocator),
          session(fixture.allocator, *fixture.config, fixture.types, platform::PhysicalFileSystem(),
                  sections),
          editors(fixture.allocator) {
        REQUIRE(session.Start());
        REQUIRE(RegisterDefaultValueEditors(editors));
        auto shaper =
            SharedPtr<SettingsViewTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        REQUIRE(shaper);
        auto made = SharedPtr<SettingsView>::TryMake(fixture.allocator, fixture.allocator,
                                                     shaper.Value(), ui::Platform{});
        REQUIRE(made);
        view = made.Value();
        REQUIRE(view->Initialize({.session = &session,
                                  .container = container,
                                  .editors = &editors,
                                  .viewId = "SettingsViewProbe"}));
    }

    ~ViewScene() noexcept {
        view->Release();
    }

    SettingsFixture fixture;
    SettingsSections sections;
    SettingsSession session;
    InspectorValueEditors editors;
    SharedPtr<SettingsView> view;
};

} // namespace

TEST(SettingsView_EditorPreferencesShowsFirstSection) {
    ViewScene scene(true, SettingsContainer::EditorPreferences);
    SettingsView& view = *scene.view;
    // Editor branch 시험 struct 하나 — 범주 General 하나.
    REQUIRE(view.CategoryCount() == 1);
    const uint64 category = SettingsTreeCategoryBit;
    CHECK(view.CategorySectionCount(category) == 1);
    REQUIRE(view.TreeLabel(category) != nullptr);
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeEditor>::Id());
    CHECK(view.IsEditable());
    CHECK(!view.Notice().IsValid());
    REQUIRE(view.Inspector() != nullptr);
    CHECK(view.Inspector()->IsShowingGrid());
    const Optional<uint64> selected = view.Tree()->SelectedKey();
    REQUIRE(selected);
    CHECK(*selected == view.CategorySectionKey(category, 0));
}

TEST(SettingsView_ProjectSettingsCategoriesAndSelect) {
    ViewScene scene(true, SettingsContainer::ProjectSettings);
    SettingsView& view = *scene.view;
    // Render branch(범주 Engine)·Game branch(범주 Game) — 범주 둘, 각 절 하나.
    REQUIRE(view.CategoryCount() == 2);
    CHECK(view.CategorySectionCount(SettingsTreeCategoryBit) == 1);
    CHECK(view.CategorySectionCount(SettingsTreeCategoryBit | 1) == 1);
    CHECK(view.CategorySectionCount(view.CategorySectionKey(SettingsTreeCategoryBit, 0)) == 0);
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeRender>::Id());

    REQUIRE(view.Select(GeneratedType<SettingsProbeRules>::Id()));
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeRules>::Id());
    CHECK(view.IsEditable());
    // 다른 컨테이너의 절은 이 보기에 없다.
    auto other = view.Select(GeneratedType<SettingsProbeEditor>::Id());
    REQUIRE(!other);
    CHECK(other.Error() == ErrorCode::NotFound);
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeRules>::Id());

    // 범주 행을 고르면 그 범주의 첫 절을 보인다.
    scene.view->Tree()->ClearSelection();
    REQUIRE(scene.view->Tree()->SetItemSelection(SettingsTreeCategoryBit, true));
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeRender>::Id());
}

TEST(SettingsView_NoProjectIsReadOnly) {
    ViewScene scene(false, SettingsContainer::ProjectSettings);
    SettingsView& view = *scene.view;
    CHECK(view.SelectedType() == GeneratedType<SettingsProbeRender>::Id());
    CHECK(!view.IsEditable());
    REQUIRE(view.Notice().IsValid());
    CHECK(!view.Notice().IsEmpty());
    REQUIRE(view.Inspector() != nullptr);
    CHECK(view.Inspector()->IsShowingGrid());

    // 절 머리(세부 14 c2): 쓸 층이 없으면 저장 줄이 없고 Reset·Show in Explorer는 거부한다.
    CHECK(view.SaveLine().IsEmpty());
    CHECK(view.SavePath().IsEmpty());
    REQUIRE(view.ResetButton() != nullptr);
    CHECK(!view.ResetButton()->IsEnabled());
    CHECK(view.RevealSaveFile().Error() == ErrorCode::NotFound);
    CHECK(view.RequestReset().Error() == ErrorCode::PermissionDenied);
    CHECK(view.ApplyReset().Error() == ErrorCode::PermissionDenied);
}

// 절 머리(세부 14 c2): 쓸 수 있는 절은 저장 줄(사용자 층 파일 — 아직 없으면 "created on first
// change")과 켜진 Reset 단추를 보인다. 창 밖에서는 확인 대화상자를 열지 못한다(아무것도 지우지
// 않는다).
TEST(SettingsView_HeaderShowsSaveLine) {
    ViewScene scene(true, SettingsContainer::EditorPreferences);
    SettingsView& view = *scene.view;
    CHECK(!view.SaveLine().IsEmpty());
    CHECK(view.SavePath().EndsWith("Editor.json"));
    REQUIRE(view.ResetButton() != nullptr);
    CHECK(view.ResetButton()->IsEnabled());
    CHECK(!view.RequestReset());

    // 프로젝트 층 절은 프로젝트 Config 파일이다.
    ViewScene project(true, SettingsContainer::ProjectSettings);
    CHECK(project.view->SavePath().EndsWith("Render.json5"));
    CHECK(!project.view->SaveLine().IsEmpty());
}

} // namespace settings_view_tests_file
