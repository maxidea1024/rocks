#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsCatalog.h"

#include <EditorBackend/Documents/EditorStartupSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Platform/Fatal.h>

// 설정 화면 절 목록 시험이다(Docs/Design/RocksStrata 31장 STD128·31.4 세부 1·31.5): 컨테이너
// 규칙(branch Editor → Editor Preferences), 범주 기본(Editor → General, Game → Game, 기본 branch →
// Engine, 플러그인 branch → 그 이름), 표시 이름·설명(타입 메타데이터 Text — TypeDisplayName·
// TypeHelp, Docs/Design/Localization 6.2절 LZ5a3c), 순서(컨테이너 → 범주 → 표시 이름 원문),
// 덮어쓰기 등록부(이름·설명 Text), 형식 등록부에 없는 struct(섹션 낱말 나눔 값), 노출 필드 없는
// struct는 절이 없음(개정 20), 시작 레벨 설정 셋의 자리(38장 STD205).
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

// text를 pseudo 문맥으로 풀면 pseudo 꼴(`[`로 시작)인지다(Docs/Design/Localization 6.2절 LZ5a3d —
// 원문 그대로 보이는 자리 찾기). 풀지 못하면 거짓이다.
bool SettingsShowsPseudo(const Text& text, const TextContextSnapshot& pseudo) noexcept {
    auto shown = ResolveText(text, pseudo);
    return shown.IsOk() && shown.Value().value.View().StartsWith("[");
}

// pseudo 언어 문맥이다(만들지 못하면 Fatal).
TextContextSnapshot SettingsPseudoContext() noexcept {
    auto culture = CultureTag::Parse("pseudo");
    if (!culture) {
        platform::Fatal("The pseudo test culture could not be parsed");
    }

    auto context = TextContextSnapshot::Create(culture.Value(), Span<const CatalogSnapshot>());
    if (!context) {
        platform::Fatal("The pseudo test text context could not be created");
    }

    return Move(context.Value());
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
    CHECK(probe.displayName.SourcePattern() == "Probe Editor");
    CHECK(probe.description.SourcePattern() == "Probe editor preferences");
    {
        const TypeSchema& schema = GeneratedType<world_fixture::SettingsProbeEditor>::Schema();
        auto name = TypeDisplayName(schema);
        auto help = TypeHelp(schema);
        REQUIRE(name.IsOk() && help.IsOk());
        CHECK(probe.displayName.IsIdentical(name.Value()));
        CHECK(probe.description.IsIdentical(help.Value()));
    }

    CHECK(probe.branch == "Editor" && probe.section == "SettingsProbe");
    CHECK(probe.schema == &GeneratedType<world_fixture::SettingsProbeEditor>::Settings());
    CHECK(probe.available);

    // DisplayName이 없으면 타입 이름의 기본 표시 이름이다(UE GetSectionText — 클래스 표시 이름).
    // Game → Game, Render → Engine이다.
    CHECK(sections[rules].container == SettingsContainer::ProjectSettings);
    CHECK(sections[rules].category.View() == "Game");
    CHECK(sections[rules].displayName.SourcePattern() == "Settings Probe Rules");
    {
        auto name = TypeDisplayName(GeneratedType<world_fixture::SettingsProbeRules>::Schema());
        REQUIRE(name.IsOk());
        CHECK(sections[rules].displayName.IsIdentical(name.Value()));
    }

    CHECK(sections[rules].description.IsEmpty());
    CHECK(sections[render].container == SettingsContainer::ProjectSettings);
    CHECK(sections[render].category.View() == "Engine");
    CHECK(sections[render].displayName.SourcePattern() == "Settings Probe Render");

    // 순서: Editor Preferences가 먼저, 같은 컨테이너는 범주 byte 순(Engine → Game).
    CHECK(editor < render);
    CHECK(render < rules);
    for (usize index = 1; index < sections.Size(); ++index) {
        CHECK(sections[index - 1].container <= sections[index].container);
    }

    CHECK(catalog.Find(GeneratedType<world_fixture::SettingsProbeRules>::Id()) == &sections[rules]);
    CHECK(catalog.Find(TypeId{}) == nullptr);
}

// pseudo 문맥으로 형식 등록부에 있는 절의 이름·설명이 모두 pseudo 꼴이다(LZ5a3d). 기본 범주 글은
// 화면의 Loc이다(SettingsView — 이 카탈로그 밖).
// 절을 바로 열 때 목록을 만들지 않고 어느 화면인지 찾는다(31장 세부 18).
TEST(SettingsCatalog_FindsTheContainer) {
    SettingsFixture fixture;
    const auto find = [&fixture](TypeId type) noexcept {
        return SettingsCatalog::FindContainer(fixture.allocator, *fixture.config, type);
    };
    const auto editor = find(GeneratedType<world_fixture::SettingsProbeEditor>::Id());
    const auto rules = find(GeneratedType<world_fixture::SettingsProbeRules>::Id());
    REQUIRE(editor && rules);
    CHECK(editor.Value() == SettingsContainer::EditorPreferences);
    CHECK(rules.Value() == SettingsContainer::ProjectSettings);
    CHECK(find(TypeId{0x5343, 1}).Error() == ErrorCode::NotFound);
}

TEST(SettingsCatalog_PseudoShowsEveryName) {
    SettingsFixture fixture;
    SettingsSections overrides(fixture.allocator);
    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(!catalog.Sections().IsEmpty());
    const TextContextSnapshot pseudo = SettingsPseudoContext();
    usize checked = 0;
    for (const SettingsCatalogSection& section : catalog.Sections()) {
        if (!section.available) {
            continue;
        }

        CHECK(SettingsShowsPseudo(section.displayName, pseudo));
        CHECK(section.description.IsEmpty() || SettingsShowsPseudo(section.description, pseudo));
        ++checked;
    }

    // 모든 절이 unavailable이라 아무것도 보지 않고 통과하는 일이 없다.
    CHECK(checked > 0u);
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
    const Text overrideName = Text::FromValue("Rules Override");
    const Text overrideHelp = Text::FromValue("Custom rules");
    REQUIRE(overrideName.IsValid() && overrideHelp.IsValid());
    REQUIRE(overrides.Register({.type = rules,
                                .category = "Custom",
                                .displayName = overrideName.Clone(),
                                .description = overrideHelp.Clone()},
                               "Probe"));
    const auto twice = overrides.Register({.type = rules, .category = "Other"}, "Other");
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    CHECK(overrides.Count() == 1);

    SettingsCatalog catalog(fixture.allocator);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    const SettingsCatalogSection* custom = catalog.Find(rules);
    REQUIRE(custom != nullptr);
    CHECK(custom->category.View() == "Custom");
    CHECK(custom->displayName.IsIdentical(overrideName));
    CHECK(custom->description.IsIdentical(overrideHelp));
    CHECK(custom->container == SettingsContainer::ProjectSettings);

    // 비운 칸은 기본 규칙이다(범주만 덮어쓴 절은 표시 이름이 그대로다).
    const TypeId render = GeneratedType<world_fixture::SettingsProbeRender>::Id();
    REQUIRE(overrides.Register({.type = render, .category = "Custom"}, "Probe"));
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(catalog.Find(render) != nullptr);
    CHECK(catalog.Find(render)->category.View() == "Custom");
    CHECK(catalog.Find(render)->displayName.SourcePattern() == "Settings Probe Render");

    // owner를 지우면 다음 카탈로그부터 기본 규칙이다.
    CHECK(overrides.UnregisterOwner("Probe") == 2);
    CHECK(overrides.UnregisterOwner("Probe") == 0);
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(catalog.Find(rules) != nullptr);
    CHECK(catalog.Find(rules)->category.View() == "Game");
    CHECK(catalog.Find(rules)->displayName.SourcePattern() == "Settings Probe Rules");

    // 설명만 덮어쓰면 이름은 타입 표시 이름이다. 빈 Text 덮어쓰기는 기본 규칙이다.
    const TypeId editor = GeneratedType<world_fixture::SettingsProbeEditor>::Id();
    REQUIRE(overrides.Register({.type = rules, .description = overrideHelp.Clone()}, "Probe"));
    REQUIRE(overrides.Register(
        {.type = editor, .displayName = Text::FromValue(""), .description = Text()}, "Probe"));
    REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));
    REQUIRE(catalog.Find(rules) != nullptr && catalog.Find(editor) != nullptr);
    CHECK(catalog.Find(rules)->description.IsIdentical(overrideHelp));
    CHECK(catalog.Find(rules)->displayName.SourcePattern() == "Settings Probe Rules");
    CHECK(catalog.Find(editor)->displayName.SourcePattern() == "Probe Editor");
    CHECK(catalog.Find(editor)->description.SourcePattern() == "Probe editor preferences");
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
    CHECK(probe->displayName.SourcePattern() == "Settings Probe");
    // 타입 메타데이터가 없으므로 값 Text다(번역되지 않는다 — 안내 글이 함께 뜨는 고장 상태).
    const Text words = Text::FromValue("Settings Probe");
    REQUIRE(words.IsValid());
    CHECK(probe->displayName.IsIdentical(words));
    CHECK(probe->description.IsEmpty());
    CHECK(probe->category.View() == "General");
    CHECK(empty.Shutdown());
}

// 시작 레벨 설정 셋의 자리다(38장 STD205·세부 3): Loading & Saving은 Editor Preferences이고
// Startup 범주에 Load Level at Startup이 있다. Maps & Modes는 Project Settings › Engine이다. 마지막
// 레벨 기록(EditorStartupSettings)은 보이는 필드가 없어 절이 없다.
TEST(SettingsCatalog_StartupLevelSections) {
    SettingsFixture fixture;
    ModuleRegistration startupRegistration(fixture.types, fixture.allocator);
    REQUIRE(generated::EditorBackend::RegisterModuleTypes(startupRegistration));
    REQUIRE(RegisterLevelAssetsTypes(startupRegistration));
    REQUIRE(fixture.config->RegisterSettings<LoadingSavingSettings>());
    REQUIRE(fixture.config->RegisterSettings<EditorStartupSettings>());
    REQUIRE(fixture.config->RegisterSettings<MapsSettings>());
    REQUIRE(fixture.config->Sync());
    {
        SettingsSections overrides(fixture.allocator);
        SettingsCatalog catalog(fixture.allocator);
        REQUIRE(catalog.Build(*fixture.config, fixture.types, overrides));

        const SettingsCatalogSection* loading =
            catalog.Find(GeneratedType<LoadingSavingSettings>::Id());
        REQUIRE(loading != nullptr);
        CHECK(loading->container == SettingsContainer::EditorPreferences);
        CHECK(loading->displayName.SourcePattern() == "Loading & Saving");
        CHECK(loading->branch == "Editor" && loading->section == "LoadingSaving");

        const SettingsCatalogSection* maps = catalog.Find(GeneratedType<MapsSettings>::Id());
        REQUIRE(maps != nullptr);
        CHECK(maps->container == SettingsContainer::ProjectSettings);
        CHECK(maps->category.View() == "Engine");
        CHECK(maps->displayName.SourcePattern() == "Maps & Modes");
        CHECK(maps->branch == "Engine" && maps->section == "Maps");

        CHECK(catalog.Find(GeneratedType<EditorStartupSettings>::Id()) == nullptr);
        CHECK(fixture.config->FindSettings(GeneratedType<EditorStartupSettings>::Id()) != nullptr);

        // Load Level at Startup은 Startup 범주의 보이는 필드다.
        auto lease = fixture.types.AcquireValueType(GeneratedType<LoadingSavingSettings>::Id(),
                                                    TypeKind::Struct);
        REQUIRE(lease);
        bool found = false;
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) != "loadLevelAtStartup") {
                continue;
            }

            found = true;
            REQUIRE(field.editor != nullptr);
            CHECK(field.editor->exposure == EditExposure::Edit);
            CHECK(StringView(field.editor->category.Data(), field.editor->category.Size()) ==
                  "Startup");
        }

        CHECK(found);
    }

    // 문맥이 등록을 빌리므로 등록을 풀기 전에 문맥을 놓는다.
    fixture.config = nullptr;
    CHECK(startupRegistration.Unregister());
}

} // namespace settings_catalog_tests_file
