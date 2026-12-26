#include "../Private/AssetCultureGroups.h"
#include "EngineAssetsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// 에셋 언어가 텍스트 언어를 따르는지 보는 시험이다(Docs/Design/Localization 6.5절 LZ5d4):
// Initialize가 기본 텍스트 공급자의 언어를 걸고(시작 로드가 판을 씀), 프레임마다 문맥 revision을
// 보고 언어가 바뀌면 다시 건다. 같은 언어의 재게시는 다시 짓지 않고, 고를 수 없는 언어는 Warning 뒤
// 앞 언어 그대로, 원문 언어는 원본, 공급자가 없으면 원본 그대로다. 에셋 그룹이 따로 고른
// 언어(LZ11)도 여기서 본다.
using namespace rocks;
namespace engine_assets_culture_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_assets_test;
using rocks::test::config::DevelopmentRules;

namespace {

constexpr const char* CultureFailedLog =
    "Localized asset versions for culture '{Culture}' could not be selected: {Error}; keeping "
    "'{Previous}'";
constexpr const char* CultureFollowedLog = "Localized asset versions follow culture '{Culture}'";

// 문맥을 시험이 바꾸는 공급자다(Set마다 새 revision의 문맥 — TextService의 SetCulture 자리).
class CultureProvider final : public TextContextProvider {
public:
    bool Set(StringView culture) noexcept {
        auto tag = CultureTag::Parse(culture);
        if (!tag) {
            return false;
        }

        auto made = TextContextSnapshot::Create(tag.Value(), {});
        if (!made) {
            return false;
        }

        context_ = Move(made.Value());
        return true;
    }

    TextContextSnapshot Acquire() const noexcept override {
        return context_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return source_.OnTextRevisionChanged();
    }

private:
    TextContextSnapshot context_ = TextContextSnapshot::Source();
    SourceTextContextProvider source_;
};

// 디스크 장면(1 → 2 Hard, 3)에 2의 ko 판 4를 더해 쓴다.
bool WriteLocalizedScene(DiskScene& disk) noexcept {
    disk.scene.Add(4);
    if (!disk.Write(false) || !AddLocalizedVariant(disk.scene.manifest, 2, "ko", 4)) {
        return false;
    }

    Array<uint8> bytes(disk.env.allocator);
    return WriteCookedManifest(disk.env.allocator, disk.scene.manifest, bytes).IsOk() &&
           disk.WriteManifestBytes(bytes.View());
}

// id를 프레임 밖에서 로드해 lease의 에셋을 돌려준다(lease는 놓는다 — 실패면 빈 id).
AssetId LoadedAsset(EngineAssetsSubsystem& assets, uint64 id) noexcept {
    auto lease = assets.Manager().LoadBlocking(RequestOf(id), "EngineAssetsCultureTests");
    return lease ? lease.Value().Asset() : AssetId{};
}

constexpr const char* GroupUnknownLog =
    "The culture '{Culture}' is set for the unknown asset culture group '{Group}'; it is ignored";
constexpr const char* GroupTwiceLog =
    "The culture '{Culture}' is a second culture of the asset culture group '{Group}'; it is "
    "ignored";
constexpr const char* GroupCultureLog =
    "The culture '{Culture}' of the asset culture group '{Group}' cannot be used ({Error}); the "
    "group follows the text culture";
constexpr const char* GroupUnnamedLog = "Asset culture group {Index} has no name";
constexpr const char* GroupListedTwiceLog = "Asset culture group '{Group}' is listed twice";
constexpr const char* GroupTypeLog =
    "The type '{Type}' of asset culture group '{Group}' cannot be used: {Reason}";
constexpr const char* GroupTypeTwiceLog =
    "The type '{Type}' of asset culture group '{Group}' is already in group '{Owner}'; a type may "
    "be listed once";
constexpr StringView VoiceGroup =
    R"({ "AssetCultureGroups": { "groups": [ { "name": "Voice", "types": ["TestAsset"] } ] } })";
constexpr StringView CulturesTag = "cultures";

// 프로젝트 층의 그룹과 사용자 층의 언어(비면 없음)를 넣고 시작을 마친다.
bool PrepareGroups(config::ConfigContext& context, StringView root, StringView groups,
                   StringView cultures) noexcept {
    return RegisterEngineAssetsSettings(context).IsOk() &&
           context
               .AddLayerText(config::ConfigLayer::Project, "groups", "Engine", "<project>", groups)
               .IsOk() &&
           (cultures.IsEmpty() ||
            context
                .AddLayerText(config::ConfigLayer::User, CulturesTag, "Engine", "<user>", cultures)
                .IsOk()) &&
           PrepareSettings(context, root);
}

// 플레이어가 그룹 언어를 바꾼다(다음 프레임의 sync가 적용한다).
bool ChangeCultures(config::ConfigContext& context, StringView cultures) noexcept {
    return context
        .ReplaceLayerText(config::ConfigLayer::User, CulturesTag, "Engine", "<user>", cultures)
        .IsOk();
}

} // namespace

// 텍스트 언어를 따른다(LZ5d4): ko 공급자로 시작하면 Initialize가 걸어 2가 판 4다. 같은 언어의
// 재게시는 다시 걸지 않는다. 고를 수 없는 언어(qaa — 언어 표에 없음)는 Warning·실패 한 번(같은
// 문맥·같은 언어의 재게시에서 되풀이하지 않음)이고 ko 그대로다. 공급자가 중간에 없어지면 마지막
// 언어를 둔다. pseudo(en-XA)와 원문 언어 en은 원본 2다.
TEST(EngineAssets_AssetCultureFollowsText) {
    ManualEngineAssetsLogs logs;
    LogInstallScope logInstalled(logs.logs);
    DiskScene disk("culture");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareSettings(fixture.Context(), disk.Root()));
    SystemAllocator allocator;
    CultureProvider provider;
    REQUIRE(provider.Set("ko"));
    const TextContextProviderScope installed(&provider);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    Engine engine(allocator);
    REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    CHECK(assets->Stats().assetCultureChanges == 1);
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));

    REQUIRE(provider.Set("ko"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 1);

    REQUIRE(provider.Set("qaa"));
    REQUIRE(engine.RunFrame());
    REQUIRE(engine.RunFrame());
    REQUIRE(provider.Set("qaa"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureFailures == 1 && assets->Stats().assetCultureChanges == 1);
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    logs.Pump();
    CHECK(CapturedLogs.Count(LogLevel::Warning, CultureFailedLog) == 1);
    CHECK(CapturedLogs.Count(LogLevel::Info, CultureFollowedLog) == 1);

    // 공급자가 없어진 동안은 마지막 언어(ko)다.
    REQUIRE(provider.Set("ko"));
    {
        const TextContextProviderScope none(nullptr);
        REQUIRE(engine.RunFrame());
        CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    }

    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 1);

    REQUIRE(provider.Set("en-XA"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 2);
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));

    REQUIRE(provider.Set("en"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 3);
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(engine.Shutdown());
}

// 공급자가 없으면(LZ5d4) 에셋 언어를 걸지 않는다 — 원본 그대로다.
TEST(EngineAssets_AssetCultureWithoutProvider) {
    DiskScene disk("culture-none");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareSettings(fixture.Context(), disk.Root()));
    SystemAllocator allocator;
    const TextContextProviderScope none(nullptr);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    Engine engine(allocator);
    REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 0 && assets->Stats().assetCultureFailures == 0);
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(engine.Shutdown());
}

// 에디터 Engine(EngineConfig::editor — Tryout)은 ko 공급자가 있어도 에셋 언어를 걸지 않는다
// (LZ5d5 — UE GIsEditor). 원본 2를 읽고 Info 로그가 없다.
TEST(EngineAssets_AssetCultureEditorEngine) {
    ManualEngineAssetsLogs logs;
    LogInstallScope logInstalled(logs.logs);
    DiskScene disk("culture-editor");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareSettings(fixture.Context(), disk.Root()));
    SystemAllocator allocator;
    CultureProvider provider;
    REQUIRE(provider.Set("ko"));
    const TextContextProviderScope installed(&provider);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    EngineConfig config = MakeEngineConfig(&fixture.Context(), subsystems, nullptr);
    config.editor = true;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    REQUIRE(provider.Set("ko"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 0 && assets->Stats().assetCultureFailures == 0);
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    logs.Pump();
    CHECK(CapturedLogs.Count(LogLevel::Info, CultureFollowedLog) == 0);
    CHECK(engine.Shutdown());
}

// 그룹 언어(LZ11): 설정이 음성을 en으로 두면 화면이 ko여도 원본 2다(시작 로드부터). 실행 중에
// 바꾸면 바로 다음 로드부터 쓰고, 그 언어의 판이 없으면 화면 언어의 판이 아니라 원본이다. 화면
// 언어가 바뀌어도 남는다. 오류는 그대로 둔다.
TEST(EngineAssets_GroupCultureOverridesText) {
    DiskScene disk("culture-group");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareGroups(fixture.Context(), disk.Root(), VoiceGroup,
                          R"({ "AssetCultureGroups": { "cultures": { "voice": "en" } } })"));
    SystemAllocator allocator;
    CultureProvider provider;
    REQUIRE(provider.Set("ko"));
    const TextContextProviderScope installed(&provider);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    Engine engine(allocator);
    REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    const auto uses = [assets](StringView culture) noexcept {
        auto used = assets->AssetGroupCulture("Voice");
        return used && used.Value().View() == culture;
    };
    // 화면 언어와 그룹 언어를 함께 걸어 표를 한 번만 짓는다.
    CHECK(assets->Stats().assetCultureChanges == 1);
    CHECK(uses("en"));
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));

    // 빈 값은 화면 언어를 따른다. 이름은 대소문자를 가리지 않는다.
    REQUIRE(assets->SetAssetGroupCulture("VOICE", ""));
    CHECK(uses("ko"));
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    CHECK(assets->Stats().assetCultureChanges == 2);

    // ja 판은 없다. 같은 값은 다시 짓지 않는다.
    REQUIRE(assets->SetAssetGroupCulture("Voice", "ja"));
    REQUIRE(assets->SetAssetGroupCulture("Voice", "JA"));
    CHECK(uses("ja"));
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(assets->Stats().assetCultureChanges == 3);

    CHECK(assets->SetAssetGroupCulture("Music", "ko").Error() == ErrorCode::NotFound);
    CHECK(assets->SetAssetGroupCulture("Voice", "ko-").Error() == ErrorCode::InvalidArgument);
    CHECK(assets->SetAssetGroupCulture("Voice", "qaa").Error() == ErrorCode::Unsupported);
    CHECK(assets->AssetGroupCulture("Music").Error() == ErrorCode::NotFound);
    CHECK(uses("ja"));
    CHECK(assets->Stats().assetCultureChanges == 3);

    struct Call {
        EngineAssetsSubsystem* assets;
        ErrorCode error;
    } call{assets, ErrorCode::None};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* raw) noexcept {
                    auto* state = static_cast<Call*>(raw);
                    auto changed = state->assets->SetAssetGroupCulture("Voice", "ko");
                    state->error = changed ? ErrorCode::None : changed.Error();
                },
                &call) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(call.error == ErrorCode::WrongThread);
    CHECK(uses("ja"));

    // 화면이 en이나 pseudo여도 음성은 ko다. 음성이 pseudo면 원본이다.
    REQUIRE(assets->SetAssetGroupCulture("Voice", "ko"));
    for (const StringView culture : {StringView("en"), StringView("en-XA")}) {
        REQUIRE(provider.Set(culture));
        REQUIRE(engine.RunFrame());
        CHECK(uses("ko"));
        CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    }

    REQUIRE(assets->SetAssetGroupCulture("Voice", "en-XA"));
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(engine.Shutdown());
}

// 실행 중 설정 변경은 다음 프레임에 쓰고 화면 언어가 함께 바뀌어도 표를 한 번만 짓는다. 모르는
// 그룹·같은 그룹의 둘째 줄·쓸 수 없는 언어는 Warning 하나 뒤 그 줄만 뺀다. 코드가 고른 값은 그
// 그룹의 설정이 바뀔 때까지 남는다.
TEST(EngineAssets_GroupCultureFollowsSettings) {
    ManualEngineAssetsLogs logs;
    LogInstallScope logInstalled(logs.logs);
    DiskScene disk("culture-group-settings");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareGroups(fixture.Context(), disk.Root(), VoiceGroup, StringView()));
    SystemAllocator allocator;
    CultureProvider provider;
    REQUIRE(provider.Set("ko"));
    const TextContextProviderScope installed(&provider);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    Engine engine(allocator);
    REQUIRE(engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr)));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    CHECK(assets->Stats().assetCultureChanges == 1);

    REQUIRE(ChangeCultures(fixture.Context(),
                           R"({ "AssetCultureGroups": { "cultures": { "Voice": "ko" } } })"));
    REQUIRE(provider.Set("en"));
    REQUIRE(engine.RunFrame());
    CHECK(assets->Stats().assetCultureChanges == 2);
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));

    // 다른 줄만 바뀌면 코드가 고른 값이 남는다.
    REQUIRE(assets->SetAssetGroupCulture("Voice", "en"));
    REQUIRE(ChangeCultures(fixture.Context(), R"({ "AssetCultureGroups": { "cultures": {
        "Voice": "ko", "voice": "ja", "Music": "ko" } } })"));
    REQUIRE(engine.RunFrame());
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(assets->Stats().assetCultureChanges == 3);
    logs.Pump();
    CHECK(CapturedLogs.Count(LogLevel::Warning, GroupUnknownLog) == 1);
    CHECK(CapturedLogs.Count(LogLevel::Warning, GroupTwiceLog) == 1);

    // 쓸 수 없는 언어면 화면 언어(ko)를 따른다.
    REQUIRE(provider.Set("ko"));
    REQUIRE(ChangeCultures(fixture.Context(),
                           R"({ "AssetCultureGroups": { "cultures": { "Voice": "qaa" } } })"));
    REQUIRE(engine.RunFrame());
    REQUIRE(engine.RunFrame());
    logs.Pump();
    CHECK(CapturedLogs.Count(LogLevel::Warning, GroupCultureLog) == 1);
    CHECK(LoadedAsset(*assets, 2) == FixedId(4));
    CHECK(assets->Stats().assetCultureChanges == 4);
    CHECK(assets->Stats().assetCultureFailures == 0);
    CHECK(engine.Shutdown());
}

// 프로젝트의 그룹 설정이 틀리면 Error 뒤 시작 실패다.
TEST(EngineAssets_GroupSettingsFailStartup) {
    struct BadGroups {
        StringView groups;
        ErrorCode error;
        const char* log;
    };

    const BadGroups cases[] = {
        {R"([ { "name": "", "types": ["TestAsset"] } ])", ErrorCode::InvalidArgument,
         GroupUnnamedLog},
        {R"([ { "name": "Voice", "types": ["TestAsset"] }, { "name": "VOICE", "types": [] } ])",
         ErrorCode::InvalidArgument, GroupListedTwiceLog},
        {R"([ { "name": "Voice", "types": ["NoSuchAsset"] } ])", ErrorCode::NotFound, GroupTypeLog},
        {R"([ { "name": "Voice", "types": ["none"] } ])", ErrorCode::InvalidArgument, GroupTypeLog},
        // 에셋이 아닌 클래스다.
        {R"([ { "name": "Voice", "types": ["TestPart"] } ])", ErrorCode::InvalidArgument,
         GroupTypeLog},
        {R"([ { "name": "Voice", "types": ["TestAsset"] },
              { "name": "Music", "types": ["TestAsset"] } ])",
         ErrorCode::InvalidArgument, GroupTypeTwiceLog},
        {R"([ { "name": "Voice", "types": ["TestAsset", "TestAsset"] } ])",
         ErrorCode::InvalidArgument, GroupTypeTwiceLog}};
    DiskScene disk("culture-group-bad");
    REQUIRE(disk.Write());
    for (const BadGroups& row : cases) {
        ManualEngineAssetsLogs logs;
        LogInstallScope logInstalled(logs.logs);
        AssetConfigFixture fixture(DevelopmentRules());
        StringBuilder<512> text(fixture.system);
        REQUIRE(text.TryAppend(R"({ "AssetCultureGroups": { "groups": )"));
        REQUIRE(text.TryAppend(row.groups));
        REQUIRE(text.TryAppend(" } }"));
        REQUIRE(PrepareGroups(fixture.Context(), disk.Root(), text.View(), StringView()));
        const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
        SystemAllocator allocator;
        Engine engine(allocator);
        auto started = engine.Initialize(MakeEngineConfig(&fixture.Context(), subsystems, nullptr));
        CHECK(!started && started.Error() == row.error);
        logs.Pump();
        CHECK(CapturedLogs.Count(LogLevel::Error, row.log) == 1);
        CHECK(CapturedLogs.Count(LogLevel::Error, InitFailedLog) == 1);
    }
}

// 언어별 판을 쓰지 않는 에디터 Engine은 그룹 언어를 받지 않는다.
TEST(EngineAssets_GroupCultureEditorEngine) {
    DiskScene disk("culture-group-editor");
    REQUIRE(WriteLocalizedScene(disk));
    AssetConfigFixture fixture(DevelopmentRules());
    REQUIRE(PrepareGroups(fixture.Context(), disk.Root(), VoiceGroup, StringView()));
    SystemAllocator allocator;
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    EngineConfig config = MakeEngineConfig(&fixture.Context(), subsystems, nullptr);
    config.editor = true;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(config));
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    REQUIRE(assets != nullptr);
    CHECK(assets->SetAssetGroupCulture("Voice", "ko").Error() == ErrorCode::Unsupported);
    auto used = assets->AssetGroupCulture("Voice");
    CHECK(used && used.Value().View() == "en");
    CHECK(LoadedAsset(*assets, 2) == FixedId(2));
    CHECK(engine.Shutdown());
}

// 명령줄에 언어가 있으면(ignoresCultures) 시작 때의 그룹 언어는 쓰지 않고, 그 뒤 바뀐 그룹만
// 쓴다. 할당 실패는 그룹 없는 상태로 끝난다.
TEST(EngineAssets_GroupCulturesYieldToTheCommandLine) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetCultureGroupSettings settings(env.allocator);
    const auto addGroup = [&](StringView name, StringView type) noexcept {
        AssetCultureGroup group(env.allocator);
        String text(env.allocator);
        return group.name.TryAssign(name).IsOk() && text.TryAssign(type).IsOk() &&
               group.types.TryPushBack(Move(text)).IsOk() &&
               settings.groups.TryPushBack(Move(group)).IsOk();
    };
    const auto setCulture = [&](StringView group, StringView culture) noexcept {
        String key(env.allocator);
        String value(env.allocator);
        return key.TryAssign(group).IsOk() && value.TryAssign(culture).IsOk() &&
               settings.cultures.InsertOrAssign(Move(key), Move(value)).IsOk();
    };
    REQUIRE(addGroup("Voice", "TestAsset") && addGroup("Bundle", "BundleAsset"));
    REQUIRE(setCulture("Voice", "en") && setCulture("Bundle", "en"));

    // 초기화하지 않은 Subsystem에는 그룹이 없다.
    EngineAssetsSubsystem idle(env.allocator);
    CHECK(idle.SetAssetGroupCulture("Voice", "ko").Error() == ErrorCode::InvalidArgument);
    CHECK(idle.AssetGroupCulture("Voice").Error() == ErrorCode::InvalidArgument);

    engine_assets_detail::AssetCultureGroups groups(env.allocator);
    REQUIRE(groups.Initialize(settings, env.types, true));
    CHECK(!groups.HasChanges());
    REQUIRE(setCulture("Bundle", "ko"));
    groups.ApplySettings(settings);
    CHECK(groups.HasChanges());
    CHECK(groups.Culture(groups.Find("Voice")).IsEmpty());
    CHECK(groups.Culture(groups.Find("bundle")).View() == "ko");
    Array<AssetTypeCulture> rows(env.allocator);
    REQUIRE(groups.AppendTypeCultures(rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].culture.View() == "ko");
    // 쓰지 못한 설정 값은 되돌린 뒤 다시 읽는다. 앞서 확정한 직접 고른 값은 되돌리기가 건드리지
    // 않는다.
    groups.Revert();
    CHECK(!groups.HasChanges());
    groups.ApplySettings(settings);
    CHECK(groups.Culture(groups.Find("Bundle")).View() == "ko");
    groups.Commit();
    groups.SetCulture(groups.Find("Bundle"), CultureTag::Parse("ja").Value());
    groups.Commit();
    groups.SetCulture(groups.Find("Voice"), CultureTag::Parse("ko").Value());
    groups.Revert();
    groups.ApplySettings(settings);
    CHECK(!groups.HasChanges());
    CHECK(groups.Culture(groups.Find("Bundle")).View() == "ja");
    CHECK(groups.Culture(groups.Find("Voice")).IsEmpty());

    REQUIRE(groups.Initialize(settings, env.types, false));
    CHECK(groups.Culture(groups.Find("Voice")).View() == "en");

    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        engine_assets_detail::AssetCultureGroups tried(failing);
        failing.FailOnAttempt(attempt);
        auto read = tried.Initialize(settings, env.types, false);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            REQUIRE(read);
            break;
        }

        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
        CHECK(tried.Find("Voice") == engine_assets_detail::AssetCultureGroups::NotFoundIndex);
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace engine_assets_culture_tests_file
