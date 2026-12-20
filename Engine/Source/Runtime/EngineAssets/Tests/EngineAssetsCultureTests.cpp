#include "EngineAssetsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>

// 에셋 언어가 텍스트 언어를 따르는지 보는 시험이다(Docs/Design/Localization 6.5절 LZ5d4):
// Initialize가 기본 텍스트 공급자의 언어를 걸고(시작 로드가 판을 씀), 프레임마다 문맥 revision을
// 보고 언어가 바뀌면 다시 건다. 같은 언어의 재게시는 다시 짓지 않고, 고를 수 없는 언어는 Warning 뒤
// 앞 언어 그대로, 원문 언어는 원본, 공급자가 없으면 원본 그대로다.
using namespace rocks;
namespace engine_assets_culture_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_assets_test;
using rocks::test::config::ConfigFixture;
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
    ConfigFixture fixture(DevelopmentRules());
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
    ConfigFixture fixture(DevelopmentRules());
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
    ConfigFixture fixture(DevelopmentRules());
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

} // namespace engine_assets_culture_tests_file
