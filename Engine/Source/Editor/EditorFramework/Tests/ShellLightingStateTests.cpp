#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellLightingSettingsNotice.h"
#include "../Private/Shell/ShellUnbuiltLighting.h"
#include "ShellLightingTestSupport.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Config/ConfigLoader.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.generated.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>

// 셸이 보이는 구운 조명 상태의 시험이다(Docs/Design/Ignis 14.16.7절): 다시 구울 물체 수, 결과
// 목록의 순서와 이름, 품질 저장, 구운 조명을 끄는 설정의 안내.
namespace shell_lighting_state_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;

namespace {

constexpr uint32 MaxCountFrames = 64;
constexpr ContextId LightingConfigContext{0x4C49474854435400, 1};
constexpr StringView LightingProjectName = "Game";

struct UnbuiltScene {
    UnbuiltScene() noexcept
        : scene("shell-unbuilt", "shell-unbuilt-engine"), provider(scene.base.session.Packages()),
          unbuilt(scene.env.allocator, *scene.levels, scene.tryout, *scene.bake,
                  scene.preferences) {
        auto added = unbuilt.OnUnbuiltCountChanged().TryAddLambda([this]() noexcept { ++changes; });
        CHECK(added);
        handle = added.Value();
    }

    ~UnbuiltScene() {
        (void)unbuilt.OnUnbuiltCountChanged().Remove(handle);
    }

    // 셸의 프레임을 할 일이 없을 때까지 돌린다.
    bool Settle() noexcept {
        for (uint32 frame = 0; frame < MaxCountFrames; ++frame) {
            provider.Update();
            unbuilt.Update(&provider);
            if (!unbuilt.HasPendingWork()) {
                return true;
            }

            unbuilt.Tick();
        }

        return false;
    }

    LightingScene scene;
    IgnisValidityProvider provider;
    ShellUnbuiltLighting unbuilt;
    DelegateHandle handle{};
    uint32 changes = 0;
};

// 사용자 층이 있는 설정 문맥이다. 소멸 순서: 문맥 → Registry → 등록 → pool → 형식.
struct LightingConfig {
    LightingConfig(Allocator& allocator, StringView root, StringView engineRoot) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, LightingConfigContext, MakeOptions(names)), user(allocator) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        REQUIRE(user.TryAssign(root) && user.TryAppend("/User"));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engineRoot;
        options.projectDir = root;
        options.projectName = LightingProjectName;
        options.userDataDir = user.View();
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<LightingBuildUserSettings>());
        // 앞 실행이 저장한 사용자 파일을 읽는다.
        REQUIRE(config::LoadConfigFiles(*config, platform::PhysicalFileSystem()));
        REQUIRE(config->Sync());
    }

    ~LightingConfig() {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    String user;
    UniquePtr<config::ConfigContext> config;
};

// 레벨의 WorldSettings 칸 하나를 편집 명령으로 쓴다.
bool SetFlag(LightingScene& scene, StringView field, bool value) noexcept {
    World& world = *scene.levels->GetWorld();
    auto level = world.MainLevel();
    const ObjectHandle targets[] = {world.LevelWorldSettings(level)};
    PropertyPathBuffer path;
    if (!ParsePropertyPath(world.Objects(), world.Access(), targets[0], field, path)) {
        return false;
    }

    FieldValue flag(scene.env.allocator);
    flag.kind = ValueKind::Bool;
    flag.boolean = value;
    CommandHeader header;
    header.document = scene.levels->Document()->Id();
    return scene.levels->Commands().SetProperty(header, targets, path.View(), flag).IsSuccess();
}

bool Undo(LightingScene& scene) noexcept {
    CommandHeader header;
    header.document = scene.levels->Document()->Id();
    return scene.levels->Commands().Undo(header).IsSuccess();
}

} // namespace

TEST(ShellUnbuiltLighting_CountsAndHides) {
    UnbuiltScene test;
    LightingScene& scene = test.scene;
    REQUIRE(scene.ready);
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 0);
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    REQUIRE(scene.levels->GetWorld()->SpawnActor<PointLight>(scene.InLevel()));
    REQUIRE(scene.levels->GetWorld()->Settle());
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 1);
    CHECK(test.changes == 1);

    // Tryout 동안은 보이지 않는다. 끝나면 다시 보인다.
    scene.tryout.inProgress = true;
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 0);
    scene.tryout.inProgress = false;
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 1);
    CHECK(test.changes == 3);

    // 유효성 판정이 없으면 세지 않는다.
    test.unbuilt.Update(nullptr);
    test.unbuilt.Tick();
    CHECK(test.unbuilt.UnbuiltCount() == 0);
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 1);

    REQUIRE(scene.levels->Close(true));
    REQUIRE(test.Settle());
    CHECK(test.unbuilt.UnbuiltCount() == 0);
}

TEST(ShellLightingResults_ListsAndNames) {
    LightingScene scene("shell-lighting-results", "shell-lighting-results-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    World& world = *scene.levels->GetWorld();
    auto light = world.SpawnActor<PointLight>(scene.InLevel());
    REQUIRE(light);
    const Guid entity = world.GetEntityId(light.Value());
    REQUIRE((entity != Guid{}));
    REQUIRE(world.With<Actor>(light.Value(),
                              [](Actor& actor) noexcept { CHECK(actor.SetLabel("Lamp")); }));

    ShellLightingResults& results = *scene.results;
    const uint64 before = results.Version();
    results.Start();
    CHECK(results.Version() != before);
    CHECK(!results.StatusText().SourcePattern().IsEmpty());

    LightBakeOutcome outcome;
    outcome.result = LightBakeResult::Succeeded;
    const auto add = [&](IgnisDiagnosticCode code,
                         IgnisDiagnosticSeverity severity) noexcept -> BakeDiagnostic& {
        BakeDiagnostic diagnostic(scene.env.allocator);
        diagnostic.code = code;
        diagnostic.severity = severity;
        CHECK(outcome.diagnostics.TryPushBack(Move(diagnostic)));
        return outcome.diagnostics[outcome.diagnostics.Size() - 1];
    };
    // 이 진단은 레벨 설정을 가리킨다.
    add(IgnisDiagnosticCode::PrecomputedLightingDisabled, IgnisDiagnosticSeverity::Info)
        .object.entity = world.GetEntityId(world.LevelWorldSettings(world.MainLevel()));
    add(IgnisDiagnosticCode::PublishFailed, IgnisDiagnosticSeverity::Warning).asset =
        FixedId(LightingDataId);
    add(IgnisDiagnosticCode::PublishFailed, IgnisDiagnosticSeverity::Error).object.entity = entity;
    REQUIRE(outcome.staleLevels.TryPushBack(FixedId(LightingLevelId)));
    results.Finish(outcome);

    // 심각한 것부터이고, 낡은 레벨은 Warning 뒤다.
    REQUIRE(results.Count() == 4);
    CHECK(results.At(0).severity == MessageLogSeverity::Error);
    CHECK(results.At(0).location.path == "Lamp");
    CHECK(results.At(1).severity == MessageLogSeverity::Warning);
    CHECK(results.At(1).location.path == LightingDataPath);
    CHECK(results.At(2).severity == MessageLogSeverity::Warning);
    CHECK(results.At(2).location.path == LightingLevelPath);
    CHECK(results.At(3).severity == MessageLogSeverity::Info);
    CHECK(results.At(3).code == "IGN027");
    CHECK(results.ProblemCount() == 3);
    CHECK(results.StatusText().SourcePattern().IsEmpty());
    for (usize index = 0; index < results.Count(); ++index) {
        CHECK(!results.At(index).text.IsEmpty());
        CHECK(results.CanOpen(index) == (index < 3));
        StringBuilder<> copied(scene.env.allocator);
        REQUIRE(results.AppendCopyText(index, copied));
        CHECK(copied.View().EndsWith(results.At(index).text, StringComparison::CaseSensitive));
    }

    // 물체를 열면 고른다. 사라진 물체는 아무 일도 없다.
    results.Open(0);
    const Span<const ObjectHandle> picked = scene.levels->Document()->Selection().Elements();
    CHECK(picked.Size() == 1);
    CHECK((!picked.IsEmpty() && picked[0] == light.Value()));

    // 고를 수 없는 WorldSettings는 창을 연다. 고른 것은 그대로다.
    uint32 openedSettings = 0;
    results.SetWorldSettingsOpener(
        Delegate<void()>::CreateLambda([&openedSettings]() noexcept { ++openedSettings; }));
    CHECK(results.CanOpen(3));
    results.Open(3);
    CHECK(openedSettings == 1);
    CHECK(scene.levels->Document()->Selection().Elements().Size() == 1);
    results.SetWorldSettingsOpener({});
    CHECK(!results.CanOpen(3));
    REQUIRE(world.DestroyActor(light.Value()));
    REQUIRE(world.Settle());
    results.Open(0);

    // 종류가 등록되지 않은 에셋도 아무 일이 없다.
    results.Open(1);
}

// 굽는 동안 고친 장면을 구울 수 없는 까닭이다. 같은 까닭이 다시 와도 목록은 그대로다.
TEST(ShellLightingResults_ShowsBlockedEdits) {
    LightingScene scene("shell-lighting-blocked", "shell-lighting-blocked-engine");
    REQUIRE(scene.ready);
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    ShellLightingResults& results = *scene.results;
    Array<BakeDiagnostic> diagnostics(scene.env.allocator);
    constexpr IgnisDiagnosticSeverity Severities[] = {IgnisDiagnosticSeverity::Warning,
                                                      IgnisDiagnosticSeverity::Error};
    for (const IgnisDiagnosticSeverity severity : Severities) {
        BakeDiagnostic diagnostic(scene.env.allocator);
        diagnostic.code = IgnisDiagnosticCode::PublishFailed;
        diagnostic.severity = severity;
        diagnostic.asset = FixedId(LightingDataId);
        REQUIRE(diagnostics.TryPushBack(Move(diagnostic)));
    }

    results.Start();
    results.ShowBlocked(diagnostics.View(), ErrorCode::None);
    REQUIRE(results.Count() == 2);
    CHECK(results.At(0).severity == MessageLogSeverity::Error);
    CHECK(results.At(0).location.path == LightingDataPath);
    CHECK(results.At(1).severity == MessageLogSeverity::Warning);
    CHECK(results.ProblemCount() == 2);
    // 굽기는 아직 돈다.
    CHECK(!results.StatusText().SourcePattern().IsEmpty());

    // 까닭이 같으면 앞에 준 글도 그대로 쓸 수 있다.
    uint64 version = results.Version();
    const StringView path = results.At(0).location.path;
    results.ShowBlocked(diagnostics.View(), ErrorCode::None);
    CHECK((results.Version() == version && results.Count() == 2 && results.ProblemCount() == 2));
    CHECK((results.At(0).location.path.Data() == path.Data() && path == LightingDataPath));
    diagnostics[0].asset = FixedId(LightingLevelId);
    results.ShowBlocked(diagnostics.View(), ErrorCode::None);
    CHECK(results.Version() != version);
    CHECK(results.At(1).location.path == LightingLevelPath);

    // 진단이 없는 실패는 오류를 적는다.
    version = results.Version();
    results.ShowBlocked({}, ErrorCode::OutOfMemory);
    CHECK(results.Version() != version);
    REQUIRE(results.Count() == 1);
    CHECK(results.At(0).severity == MessageLogSeverity::Error);
    CHECK(!results.CanOpen(0));

    results.Start();
    CHECK((results.Count() == 0 && results.ProblemCount() == 0));
}

TEST(ShellLightingPreferences_SavesQuality) {
    SystemAllocator allocator;
    TempProject project("shell-lighting-preferences");
    TempProject engine("shell-lighting-preferences-engine");
    REQUIRE(project.made && engine.made);
    {
        LightingConfig first(allocator, project.Root(), engine.Root());
        ShellLightingPreferences preferences(first.config.Get(), &platform::PhysicalFileSystem());
        CHECK(preferences.Quality() == LightBakeQuality::Preview);
        CHECK(preferences.ShowsUnbuiltMessage());
        preferences.SetQuality(LightBakeQuality::High);
        CHECK(preferences.Quality() == LightBakeQuality::High);
    }

    {
        LightingConfig second(allocator, project.Root(), engine.Root());
        // 파일을 쓰지 않는 실행의 값은 그 실행에만 남는다.
        ShellLightingPreferences preferences(second.config.Get(), nullptr);
        CHECK(preferences.Quality() == LightBakeQuality::High);
        preferences.SetQuality(LightBakeQuality::Medium);
        CHECK(preferences.Quality() == LightBakeQuality::Medium);
    }

    LightingConfig third(allocator, project.Root(), engine.Root());
    const ShellLightingPreferences preferences(third.config.Get(), nullptr);
    CHECK(preferences.Quality() == LightBakeQuality::High);

    // 설정 문맥이 없어도 고른 값을 기억한다.
    ShellLightingPreferences own(nullptr, nullptr);
    own.SetQuality(LightBakeQuality::Production);
    own.SetShowsPreview(false);
    own.SetShowsProgressBars(false);
    CHECK(own.FollowsEdits());
    own.SetFollowsEdits(false);
    CHECK(!own.FollowsEdits());
    CHECK(own.Quality() == LightBakeQuality::Production);
    CHECK((!own.ShowsPreview() && !own.ShowsProgressBars()));
}

// 칸 하나를 바꿔도 다른 칸의 사용자 값이 남는다. 메뉴에 없는 칸도 그렇다.
TEST(ShellLightingPreferences_KeepsOtherValues) {
    SystemAllocator allocator;
    TempProject project("shell-lighting-values");
    TempProject engine("shell-lighting-values-engine");
    REQUIRE(project.made && engine.made);
    {
        LightingConfig first(allocator, project.Root(), engine.Root());
        REQUIRE(config::SetUserValue(*first.config, "Editor.LightingBuild.showUnbuiltMessage",
                                     "false"));
        REQUIRE(first.config->Sync());
        ShellLightingPreferences preferences(first.config.Get(), &platform::PhysicalFileSystem());
        CHECK((preferences.ShowsPreview() && preferences.ShowsProgressBars()));
        CHECK(preferences.FollowsEdits());
        preferences.SetShowsPreview(false);
        preferences.SetQuality(LightBakeQuality::High);
        preferences.SetShowsProgressBars(false);
        preferences.SetFollowsEdits(false);
        CHECK(!preferences.FollowsEdits());
        CHECK((!preferences.ShowsPreview() && !preferences.ShowsProgressBars()));
        CHECK(!preferences.ShowsUnbuiltMessage());
    }

    LightingConfig second(allocator, project.Root(), engine.Root());
    ShellLightingPreferences preferences(second.config.Get(), &platform::PhysicalFileSystem());
    CHECK(preferences.Quality() == LightBakeQuality::High);
    CHECK((!preferences.ShowsPreview() && !preferences.ShowsProgressBars()));
    CHECK(!preferences.ShowsUnbuiltMessage());
    CHECK(!preferences.FollowsEdits());
    preferences.SetShowsPreview(true);
    CHECK((preferences.ShowsPreview() && !preferences.ShowsProgressBars()));
    CHECK(!preferences.FollowsEdits());
}

TEST(ShellLightingSettingsNotice_TellsWhenTurnedOn) {
    LightingScene scene("shell-lighting-notice", "shell-lighting-notice-engine");
    REQUIRE(scene.ready);
    ShellLightingSettingsNotice notice(scene.env.allocator, *scene.levels, {});
    notice.Tick();
    REQUIRE(scene.levels->Open(FixedId(LightingLevelId)));
    notice.Tick();
    CHECK(notice.NoticeCount() == 0);

    REQUIRE(SetFlag(scene, "forceNoPrecomputedLighting", true));
    notice.Tick();
    CHECK(notice.NoticeCount() == 1);
    notice.Tick();
    CHECK(notice.NoticeCount() == 1);

    // 끄는 것은 알리지 않는다. Undo로 다시 켜진 것은 알린다.
    REQUIRE(SetFlag(scene, "forceNoPrecomputedLighting", false));
    notice.Tick();
    CHECK(notice.NoticeCount() == 1);
    REQUIRE(Undo(scene));
    notice.Tick();
    CHECK(notice.NoticeCount() == 2);

    REQUIRE(SetFlag(scene, "forceVolumeLightmapsOnly", true));
    notice.Tick();
    CHECK(notice.NoticeCount() == 3);

    // 켜진 채로 연 레벨은 알리지 않는다.
    REQUIRE(scene.levels->Close(true));
    notice.Tick();
    REQUIRE(scene.OpenDisabledLevel());
    notice.Tick();
    CHECK(notice.NoticeCount() == 3);
}

} // namespace shell_lighting_state_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
