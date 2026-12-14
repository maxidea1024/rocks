#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsCatalog.h"

// 설정 화면 절 목록 시험이다(Docs/Design/RocksStrata 31장 STD128·31.4 세부 1·31.5): 컨테이너
// 규칙(branch Editor → Editor Preferences), 범주 기본(Editor → General, Game → Game, 기본 branch →
// Engine, 플러그인 branch → 그 이름), 표시 이름(DisplayName → 섹션 낱말 나누기)·설명(Help), 순서
// (컨테이너 → 범주 → 표시 이름), 덮어쓰기 등록부, 형식 등록부에 없는 struct, 노출 필드 없는
// struct는 절이 없음(개정 20).
namespace settings_catalog_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;

// sections에서 type의 위치다(없으면 IndexNone).
usize IndexOf(Span<const SettingsCatalogSection> sections, TypeId type) noexcept {
    for (usize index = 0; index < sections.Size(); ++index) {
        if (sections[index].type == type) {
            return index;
        }
    }

    return IndexNone;
}

TEST(SettingsCatalog_ContainersCategoriesAndOrder) {
    SettingsFixture fixture;
    SettingsSections overrides(fixture.allocator);
    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    const Span<const SettingsCatalogSection> sections = catalog.Sections();
    const usize editor = IndexOf(sections, GeneratedType<world_fixture::SettingsProbeEditor>::Id());
    const usize rules = IndexOf(sections, GeneratedType<world_fixture::SettingsProbeRules>::Id());
    const usize render = IndexOf(sections, GeneratedType<world_fixture::SettingsProbeRender>::Id());
    REQUIRE(editor != IndexNone && rules != IndexNone && render != IndexNone);

    // Editor branch는 Editor Preferences·General이고 타입 DisplayName·Help를 쓴다.
    const SettingsCatalogSection& probe = sections[editor];
    CHECK(probe.container == SettingsContainer::EditorPreferences);
    CHECK(probe.category.View() == "General");
    CHECK(probe.displayName.View() == "Probe Editor");
    CHECK(probe.description.View() == "Probe editor preferences");
    CHECK(probe.branch == "Editor" && probe.section == "SettingsProbe");
    CHECK(probe.schema == &GeneratedType<world_fixture::SettingsProbeEditor>::Settings());
    CHECK(probe.available);

    // DisplayName이 없으면 섹션 이름을 낱말로 나눈다. Game → Game, Render → Engine이다.
    CHECK(sections[rules].container == SettingsContainer::ProjectSettings);
    CHECK(sections[rules].category.View() == "Game");
    CHECK(sections[rules].displayName.View() == "Probe Rules");
    CHECK(sections[rules].description.IsEmpty());
    CHECK(sections[render].container == SettingsContainer::ProjectSettings);
    CHECK(sections[render].category.View() == "Engine");
    CHECK(sections[render].displayName.View() == "Probe Render");

    // 순서: Editor Preferences가 먼저, 같은 컨테이너는 범주 byte 순(Engine → Game).
    CHECK(editor < render);
    CHECK(render < rules);
    for (usize index = 1; index < sections.Size(); ++index) {
        CHECK(sections[index - 1].container <= sections[index].container);
    }

    CHECK(catalog.Find(GeneratedType<world_fixture::SettingsProbeRules>::Id()) == &sections[rules]);
    CHECK(catalog.Find(TypeId{}) == nullptr);
}

TEST(SettingsCatalog_SkipsSectionsWithoutShownFields) {
    SettingsFixture fixture;
    SettingsSections overrides(fixture.allocator);
    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    // 등록은 되어 있다(config가 값을 저장한다) — 설정 화면에만 절이 없다.
    CHECK(fixture.config->FindSettings(GeneratedType<world_fixture::SettingsProbeHidden>::Id()) !=
          nullptr);
    CHECK(IndexOf(catalog.Sections(), GeneratedType<world_fixture::SettingsProbeHidden>::Id()) ==
          IndexNone);
    CHECK(catalog.Find(GeneratedType<world_fixture::SettingsProbeHidden>::Id()) == nullptr);
    CHECK(IndexOf(catalog.Sections(), GeneratedType<world_fixture::SettingsProbeEditor>::Id()) !=
          IndexNone);
}

TEST(SettingsCatalog_DefaultCategoryFollowsBranch) {
    CHECK(SettingsCatalog::DefaultCategory("Editor") == "General");
    CHECK(SettingsCatalog::DefaultCategory("Game") == "Game");
    constexpr StringView EngineBranches[] = {"Engine", "Input", "Render", "Quality",
                                             "DeviceProfiles"};
    for (const StringView branch : EngineBranches) {
        CHECK(SettingsCatalog::DefaultCategory(branch) == "Engine");
    }

    // 플러그인 branch는 자기 이름이 범주다.
    CHECK(SettingsCatalog::DefaultCategory("Water") == "Water");
}

TEST(SettingsCatalog_OverridesReplaceNamesUntilUnregistered) {
    SettingsFixture fixture;
    SettingsSections overrides(fixture.allocator);
    const TypeId rules = GeneratedType<world_fixture::SettingsProbeRules>::Id();

    // 등록 검사: 빈 타입·빈 owner, 같은 타입 두 번.
    const auto empty = overrides.Register({.category = "Custom"}, "Probe");
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    const auto ownerless = overrides.Register({.type = rules}, "");
    CHECK(!ownerless && ownerless.Error() == ErrorCode::InvalidArgument);
    REQUIRE(overrides.Register({.type = rules,
                                .category = "Custom",
                                .displayName = "Rules Override",
                                .description = "Custom rules"},
                               "Probe"));
    const auto twice = overrides.Register({.type = rules, .category = "Other"}, "Other");
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    CHECK(overrides.Count() == 1);

    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    const SettingsCatalogSection* custom = catalog.Find(rules);
    REQUIRE(custom != nullptr);
    CHECK(custom->category.View() == "Custom");
    CHECK(custom->displayName.View() == "Rules Override");
    CHECK(custom->description.View() == "Custom rules");
    CHECK(custom->container == SettingsContainer::ProjectSettings);

    // 비운 칸은 기본 규칙이다(범주만 덮어쓴 절은 표시 이름이 그대로다).
    const TypeId render = GeneratedType<world_fixture::SettingsProbeRender>::Id();
    REQUIRE(overrides.Register({.type = render, .category = "Custom"}, "Probe"));
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(catalog.Find(render) != nullptr);
    CHECK(catalog.Find(render)->category.View() == "Custom");
    CHECK(catalog.Find(render)->displayName.View() == "Probe Render");

    // owner를 지우면 다음 카탈로그부터 기본 규칙이다.
    CHECK(overrides.UnregisterOwner("Probe") == 2);
    CHECK(overrides.UnregisterOwner("Probe") == 0);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(catalog.Find(rules) != nullptr);
    CHECK(catalog.Find(rules)->category.View() == "Game");
    CHECK(catalog.Find(rules)->displayName.View() == "Probe Rules");
}

// 카탈로그 형식 등록부에 없는 설정 struct는 available이 거짓이고 섹션 이름으로 보인다(STD138).
TEST(SettingsCatalog_MissingTypeIsUnavailable) {
    SettingsFixture fixture;
    TypeRegistry empty(fixture.allocator);
    SettingsSections overrides(fixture.allocator);
    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, empty, overrides));
    const SettingsCatalogSection* probe =
        catalog.Find(GeneratedType<world_fixture::SettingsProbeEditor>::Id());
    REQUIRE(probe != nullptr);
    CHECK(!probe->available);
    CHECK(probe->displayName.View() == "Settings Probe");
    CHECK(probe->description.IsEmpty());
    CHECK(probe->category.View() == "General");
    CHECK(empty.Shutdown());
}

} // namespace settings_catalog_tests_file
