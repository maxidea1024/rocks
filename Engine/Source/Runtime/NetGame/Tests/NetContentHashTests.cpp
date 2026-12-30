#include "../../EngineAssets/Tests/EngineAssetsTestSupport.h"
#include "NetGameTestSupport.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"

#include <Base/Compiler.h>

// 두 쪽이 같은 콘텐츠를 쿠킹했는지를 디스크의 쿠킹 manifest로 가리는 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절).
namespace rocks::net::test::net_content_hash_tests_file {

using namespace net_game;
using engine_assets_test::AssetConfigFixture;
using engine_assets_test::DiskScene;
using engine_assets_test::PrepareSettings;

namespace {

const EngineSubsystemType AssetSubsystems[] = {EngineAssetsSubsystemType()};

NetSessionHash SessionHashOf(const ContentHash& cooked) noexcept {
    NetSessionHash hash;
    for (usize index = 0; index < NetSessionHashBytes; ++index) {
        hash.bytes[index] = cooked.bytes[index];
    }

    return hash;
}

void RegisterSettings(config::ConfigContext& settings) noexcept {
    REQUIRE(input::RegisterInputSettings(settings));
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(RegisterNetSessionSettings(settings));
    REQUIRE(RegisterNetDiagnosticsSettings(settings));
    REQUIRE(RegisterNetGameSettings(settings));
}

// 쿠킹 manifest를 읽는 엔진과 그 상대다. 게임은 콘텐츠 해시를 정하지 않는다.
struct CookedGame {
    CookedGame(const char* tag, NetMode mode) noexcept
        : disk(tag), settings(rocks::test::config::DevelopmentRules()), table(mode) {
        REQUIRE(disk.Write());
        // 이 장면에는 레벨도 prefab도 없다. 해시가 있는 에셋 하나를 만든다.
        CookedManifest& manifest = disk.scene.manifest;
        REQUIRE(!manifest.entries.IsEmpty());
        manifest.entries[0].contentHash.bytes[0] = 1;
        manifest.contentHash = ComputeCookedContentHash(manifest);
        Array<uint8> bytes(NetAllocator());
        REQUIRE(WriteCookedManifest(NetAllocator(), manifest, bytes));
        REQUIRE(disk.WriteManifestBytes(bytes.View()));
        cooked = SessionHashOf(manifest.contentHash);
        config::ConfigContext& context = settings.Context();
        RegisterSettings(context);
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "net.dev.trust_any_key",
                                      "true"));
        REQUIRE(PrepareSettings(context, disk.Root()));
        table.config.settings = &context;
        table.config.subsystems = AssetSubsystems;
        table.state.host.contentHash = {};
    }

    NetSessionHash Other() const noexcept {
        NetSessionHash other = cooked;
        other.bytes[NetSessionHashBytes - 1] ^= 1;
        return other;
    }

    DiskScene disk;
    AssetConfigFixture settings;
    NetSessionHash cooked;
    Table table;
};

bool IsRefused(Table& table, PeerClient& peer) noexcept {
    return table.RunUntil([&]() noexcept { return peer.closed == 1; }) &&
           peer.reason == NetCloseReason::ContentMismatch && peer.accepted == 0 &&
           table.state.logins == 0;
}

} // namespace

TEST(NetContentHash_ServerComparesTheCookedManifest) {
    CookedGame game("net-server", NetMode::DedicatedServer);
    Table& table = game.table;
    REQUIRE(!(game.cooked == NetSessionHash{}));
    {
        GameLogCounter logs(table.allocator);
        REQUIRE(table.Start());
        CHECK(logs.warnings == 0);
    }

    CHECK(table.Host().ServerSession()->ContentHash() == game.cooked);
    NetSessionClientDesc desc;
    desc.request.contentHash = game.Other();
    desc.request.content = {.assetCount = 1, .assetsHash = 5};
    CHECK(IsRefused(table, table.Join(0, Move(desc))));
    // 까닭은 개발 빌드만 말한다.
    const StringView detail = table.peers[0].detail.View();
    CHECK(detail.IsEmpty() == (ROCKS_BUILD_RELEASE != 0));
    if (ROCKS_BUILD_RELEASE == 0) {
        CHECK(Has(detail, " of 1 assets"));
        CHECK(Has(detail, "did not cook the same assets"));
    }

    PeerClient& same = table.Join(1);
    CHECK(table.RunUntil([&]() noexcept { return same.started == 1; }));
}

TEST(NetContentHash_ClientSendsTheCookedManifest) {
    CookedGame game("net-client", NetMode::Standalone);
    Table& table = game.table;
    REQUIRE(table.Start());
    table.servedContent = game.cooked;
    table.Serve("Arena");
    REQUIRE(table.Host().TryConnect(table.connect));
    CHECK(table.RunUntilState(NetHostState::Playing));
    // 거절될 때 무엇이 다른지 가릴 요약도 싣는다.
    uint32 players = 0;
    table.server.session.ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        ++players;
        const NetContentSummary& sent = player.Request().content;
        CHECK(sent.assetCount == (ROCKS_BUILD_RELEASE == 0 ? 1U : 0U));
        CHECK((sent.assetsHash != 0) == (ROCKS_BUILD_RELEASE == 0));
    });
    CHECK(players == 1);
}

TEST(NetContentHash_ClientWithOtherContentIsRefused) {
    CookedGame game("net-other", NetMode::Standalone);
    Table& table = game.table;
    REQUIRE(table.Start());
    table.servedContent = game.Other();
    table.Serve("Arena");
    World* menu = table.Current();
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    const NetHostEnd& end = table.Host().LastEnd();
    CHECK((end.reason == NetCloseReason::ContentMismatch && end.byServer && end.beforeJoin));
    CHECK(table.Current() == menu && table.server.ready == 0);
}

// 게임이 정한 값이 manifest보다 먼저다. 에셋을 다른 길로 읽는 게임이 쓴다.
TEST(NetContentHash_TheGameCanSetItsOwn) {
    CookedGame game("net-own", NetMode::DedicatedServer);
    game.table.state.host.contentHash = CookedContent();
    REQUIRE(game.table.Start());
    CHECK(game.table.Host().ServerSession()->ContentHash() == CookedContent());
    // manifest의 해시가 아니므로 manifest의 에셋 수를 까닭으로 말하지 않는다.
    NetSessionClientDesc desc;
    desc.request.contentHash = game.Other();
    desc.request.content = {.assetCount = 1, .assetsHash = 5};
    PeerClient& peer = game.table.Join(0, Move(desc));
    CHECK(IsRefused(game.table, peer));
    CHECK(peer.detail.IsEmpty() == (ROCKS_BUILD_RELEASE != 0));
    CHECK(!Has(peer.detail.View(), "the same assets"));
}

// 쿠킹한 것이 없는 서버는 같은 처지의 클라이언트도 들이지 않는다. 까닭을 서버를 열 때 알린다.
TEST(NetContentHash_UncookedServerSaysThatNobodyCanJoin) {
    Table table(NetMode::DedicatedServer);
    table.state.host.contentHash = {};
    table.peersAreUncooked = true;
    {
        GameLogCounter logs(table.allocator);
        REQUIRE(table.Start());
        CHECK(logs.warnings == 1);
        CHECK(Has(StringView(logs.last), "has no content hash"));
    }

    CHECK(table.Host().ServerSession()->ContentHash() == NetSessionHash{});
    CHECK(IsRefused(table, table.Join(0)));
}

#if !ROCKS_BUILD_RELEASE
TEST(NetContentHash_TheCheckCanBeTurnedOff) {
    SettingsTable settings;
    settings.Set("net.dev.skip_content_check", "true");
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    table.state.host.contentHash = {};
    table.peersAreUncooked = true;
    {
        GameLogCounter logs(table.allocator);
        REQUIRE(table.Start());
        CHECK(logs.warnings == 1);
        CHECK(Has(StringView(logs.last), "net.dev.skip_content_check is on"));
    }

    PeerClient& uncooked = table.Join(0);
    CHECK(table.RunUntil([&]() noexcept { return uncooked.started == 1; }));
    NetSessionClientDesc desc;
    desc.request.contentHash = CookedContent();
    PeerClient& cooked = table.Join(1, Move(desc));
    CHECK(table.RunUntil([&]() noexcept { return cooked.started == 1; }));
}
#endif

// 배포 빌드에는 설정이 없다. 두 번 등록해도 되는 규칙은 이 설정에도 든다.
TEST(NetContentHash_TheSettingIsNotInReleaseBuilds) {
    SettingsTable settings;
    REQUIRE(RegisterNetGameSettings(settings.fixture.Context()));
    CHECK(!NetSkipContentCheckSetting());
    const bool known =
        static_cast<bool>(settings.fixture.Context().AddAssignment(
            config::ConfigLayer::Session, "test", "net.dev.skip_content_check", "true")) &&
        static_cast<bool>(settings.fixture.Context().Sync());
    CHECK((known && NetSkipContentCheckSetting()) == (ROCKS_BUILD_RELEASE == 0));
}

} // namespace rocks::net::test::net_content_hash_tests_file
