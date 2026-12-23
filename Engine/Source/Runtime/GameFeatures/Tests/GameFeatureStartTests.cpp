#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <TestSupport/Test.h>

// 게임이 시작할 때의 시험이다(Docs/Design/ModularGameplay 6.4·6.6절): 기술자와 CVar와 정책이 정하는
// 시작 상태, 기다려 읽기, 실패해도 나머지는 켜기, 정책의 거절과 추가 에셋, 타깃 종류마다의 bundle,
// 콘솔 명령.
using namespace rocks;

namespace game_feature_start_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureGameOptions;
using game_feature_test::FeatureLog;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

// 장면의 에셋이다(1은 2에 Hard로 기대므로 쓰지 않는다).
constexpr uint64 ClientAsset = 2;
constexpr uint64 ServerAsset = 3;

class TestPolicy final : public GameFeaturePolicy {
public:
    bool IsAllowed(StringView feature, StringBuilderBase& reason) noexcept override {
        ++asked;
        if (feature != refused) {
            return true;
        }

        CHECK(reason.TryAppend("the season pass is not owned"));
        return false;
    }

    State InitialState(StringView feature, State declared) noexcept override {
        return feature == changed ? initial : declared;
    }

    Result<void> ExtraPreloadAssets(StringView feature, Array<AssetId>& out) noexcept override {
        if (feature != extraFor) {
            return Result<void>::Success();
        }

        return extraError == ErrorCode::None ? out.TryPushBack(asset_test::FixedId(extra))
                                             : Result<void>::Failure(extraError);
    }

    StringView refused;
    StringView changed;
    State initial = State::Installed;
    StringView extraFor;
    uint64 extra = ServerAsset;
    ErrorCode extraError = ErrorCode::None;
    uint32 asked = 0;
};

// 물을 때마다 다른 기능을 켜려고 하는 정책이다.
class MeddlingPolicy final : public GameFeaturePolicy {
public:
    bool IsAllowed(StringView, StringBuilderBase&) noexcept override {
        auto asked = features->SetTargetState("Dock", State::Active);
        busy += !asked && asked.Error() == ErrorCode::Busy ? 1 : 0;
        return true;
    }

    GameFeatureSubsystem* features = nullptr;
    uint32 busy = 0;
};

struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

} // namespace

// 기술자의 시작 상태까지 프레임 없이 간다. 두 번째 호출은 아무것도 하지 않는다.
TEST(GameFeatureStart_EntersTheDeclaredStates) {
    FeatureGame game("initial");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Dock", "", "a", "Registered") != nullptr);
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start({.warm = false}));
    // 부르기 전에는 모두 Installed다.
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Boat", State::Active) && game.IsAt("Dock", State::Registered) &&
          game.IsAt("Fish", State::Installed));
    CHECK(game.log.Text().Contains("Boat.a+make Boat.a+reg Boat=Registered"));
    REQUIRE(game.Reach("Boat", State::Installed));
    game.log.Clear();
    game.features->EnterInitialStates();
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));
}

// 기대는 기능은 시작 상태가 낮아도 함께 켜진다.
TEST(GameFeatureStart_BringsDependencies) {
    FeatureGame game("initdeps");
    REQUIRE(game.Add("Fish", "Dock", "a", "Active") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start({.warm = false}));
    game.features->EnterInitialStates();
    CHECK(game.features->IsActive("Fish") && game.features->IsActive("Dock"));
}

// 시작 전에 낮춘 기능은 거기 기대는 기능의 시작 상태도 낮춘다. 시작 뒤에 낮춘 것과 같다.
TEST(GameFeatureStart_EarlyRequestHoldsBackDependents) {
    FeatureGame game("initearly");
    REQUIRE(game.Add("Race", "Fish", "a", "Active") != nullptr);
    REQUIRE(game.Add("Fish", "Dock", "a", "Loaded") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Registered, "early") == ErrorCode::None);
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Fish", State::Registered) && game.IsAt("Race", State::Registered) &&
          game.IsAt("Dock", State::Registered));
    REQUIRE(game.Frame());
    CHECK(game.log.Text().EndsWith("early:ok"));
}

// game.features가 기술자의 값을 바꾼다. 앞뒤 빈칸과 대소문자와 빈 항목은 봐준다.
TEST(GameFeatureStart_OverridesReplaceTheDescriptor) {
    FeatureGame game("overrides");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Add("Fish", "", "a", "Registered") != nullptr);
    REQUIRE(game.Start({.overrides = " Boat : installed ,, Dock:LOADED,"}));
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Boat", State::Installed) && game.IsAt("Dock", State::Loaded) &&
          game.IsAt("Fish", State::Registered));
}

// 읽을 수 없는 game.features는 엔진 시작을 멈추고 어느 항목인지 알린다.
TEST(GameFeatureStart_BadOverridesStopTheEngine) {
    const struct {
        StringView text;
        StringView problem;
    } cases[] = {
        {"Fish", "'Fish' is not <feature>"},
        {"Fish:Sleeping", "'Fish:Sleeping' is not <feature>"},
        {":Active", "':Active' is not <feature>"},
        {"Fish:Active,Nope:Active", "'Nope:Active' does not name"},
        {"Fish:Active,Fish:Loaded", "'Fish:Loaded' names a feature that is already listed"},
    };
    for (const auto& one : cases) {
        GameFeatureLogs logs;
        FeatureGame game("badoverride");
        REQUIRE(game.Add("Fish") != nullptr);
        CHECK(!game.Start({.overrides = one.text}));
        logs.Pump();
        CHECK(logs.text.Text().Contains(one.problem));
        CHECK(game.Stop());
    }
}

// 시작 전에 받은 요청이 시작 상태보다 앞선다. 시작 전에 읽기 시작한 기능도 끝까지 간다.
TEST(GameFeatureStart_EarlierRequestsWin) {
    FeatureGame game("requests");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Go("Boat", State::Registered, "boat") == ErrorCode::None);
    REQUIRE(game.Go("Fish", State::Active, "fish") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.features->At(0).waiting && game.features->At(1).waiting);
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Boat", State::Registered) && game.features->IsActive("Fish"));
    // 답은 프레임 시작에만 온다.
    CHECK(!game.log.Text().Contains(":ok"));
    REQUIRE(game.Frame());
    CHECK(game.log.Text().Contains("boat:ok") && game.log.Text().Contains("fish:ok"));
}

// 하나가 실패해도 나머지는 시작 상태에 이른다.
TEST(GameFeatureStart_OneFailureLeavesTheRest) {
    FeatureGame game("onefails");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Dock", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    game.OmitData("Dock");
    REQUIRE(game.Start({.warm = false}));
    game.log.failAt = "Boat.a";
    game.log.failHook = FeatureLog::Hook::Loading;
    game.log.failure = ErrorCode::Busy;
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Boat", State::Registered) && game.IsAt("Dock", State::Installed) &&
          game.features->IsActive("Fish"));
    CHECK(game.log.Text().Contains("Boat!Loaded:Busy") &&
          game.log.Text().Contains("Dock!Registered:NotFound"));
}

// 망가진 데이터 파일과 망가진 에셋은 읽은 쪽의 진단을 이유로 준다.
TEST(GameFeatureStart_DamagedFilesAreReported) {
    constexpr uint64 Assets[] = {ClientAsset};
    FeatureGame game("damaged");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    REQUIRE(game.Bundle("Fish", "Client", Assets));
    REQUIRE(game.Start({.warm = false}));
    // 쓴 뒤에 망가뜨린다(크기는 그대로다). Boat의 데이터와 Fish의 에셋이다.
    constexpr usize DamagedOffset = 70;
    const AssetId boat = [&game]() noexcept {
        for (const CookedManifestEntry& entry : game.disk.scene.manifest.entries) {
            if (entry.pathHint.View() == "/Boat/Boat") {
                return entry.asset;
            }
        }

        return AssetId();
    }();
    for (const uint64 id : {boat.value.low, ClientAsset}) {
        Array<uint8>& bytes = game.disk.scene.FileOf(id);
        REQUIRE(bytes.Size() > DamagedOffset);
        bytes[DamagedOffset] ^= 0x01;
        REQUIRE(asset_test::WriteWholeFile(game.disk.scene.PathOf(id), bytes.View()));
    }

    game.features->EnterInitialStates();
    CHECK(game.IsAt("Boat", State::Installed) && game.IsAt("Fish", State::Registered));
    CHECK(game.log.Text().Contains("Boat!Registered:CorruptData") &&
          game.log.Text().Contains("Fish!Loaded:CorruptData"));
    CHECK(game.features->LastError("Boat").Contains("/Boat/Boat could not be loaded: "));
}

// action 안에서 부르면 무시하고, 그 뒤의 제대로 된 호출은 된다.
TEST(GameFeatureStart_NotFromAnAction) {
    GameFeatureLogs logs;
    FeatureGame game("nested");
    REQUIRE(game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    auto nested = Function<void(FeatureLog::Hook, StringView)>::TryCreate(
        game.disk.env.allocator, [&game](FeatureLog::Hook hook, StringView) noexcept {
            if (hook == FeatureLog::Hook::Registering) {
                game.features->EnterInitialStates();
            }
        });
    REQUIRE(nested);
    game.log.onHook = Move(nested.Value());
    REQUIRE(game.Reach("Fish", State::Registered));
    logs.Pump();
    CHECK(logs.text.Count("Error: The initial states cannot be entered") == 1);
    CHECK(game.IsAt("Boat", State::Installed));
    game.log.onHook = {};
    game.features->EnterInitialStates();
    CHECK(game.features->IsActive("Boat"));
}

// 정책이 거절한 기능과 거기 기대는 기능은 올리지 못한다. 내리는 것은 묻지 않는다.
TEST(GameFeatureStart_PolicyRefuses) {
    GameFeatureLogs logs;
    TestPolicy policy;
    policy.refused = "Dock";
    policy.changed = "Raft";
    policy.initial = State::Loaded;
    FeatureGame game("policy");
    REQUIRE(game.Add("Fish", "Boat", "a", "Active") != nullptr);
    REQUIRE(game.Add("Boat", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Add("Raft") != nullptr);
    REQUIRE(game.Start({.policy = &policy}));
    CHECK(game.Go("Dock", State::Registered) == ErrorCode::Unsupported);
    CHECK(game.Go("Fish", State::Active) == ErrorCode::Unsupported);
    logs.Pump();
    CHECK(logs.text.Count("Warning: Fish cannot be used: the game policy refuses Dock (the season "
                          "pass is not owned)") == 1);
    // 시작 상태도 묻는다.
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Fish", State::Installed) && game.IsAt("Raft", State::Loaded));
    logs.Pump();
    CHECK(logs.text.Count("Warning: Fish cannot be used: the game policy refuses Dock") == 2);
    policy.asked = 0;
    CHECK(game.Go("Fish", State::Installed) == ErrorCode::None);
    CHECK(policy.asked == 0);

    // 마음이 바뀌면 다음 요청부터 된다.
    policy.refused = StringView();
    CHECK(game.Reach("Fish", State::Active));
}

// 정책의 답을 셈하는 가운데에는 상태를 바꿀 수 없다. 묻던 요청은 그대로 이루어진다.
TEST(GameFeatureStart_PolicyCannotChangeStates) {
    MeddlingPolicy policy;
    FeatureGame game("policymeddles");
    REQUIRE(game.Add("Fish", "Boat") != nullptr);
    REQUIRE(game.Add("Boat") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start({.policy = &policy}));
    policy.features = game.features;
    CHECK(game.Reach("Fish", State::Active));
    CHECK(policy.busy == 2 && game.IsAt("Dock", State::Installed));
}

// 정책이 더한 에셋은 Loaded에서 메모리에 있고 내려가면 놓는다. 목록을 못 만들면 로드가 실패한다.
TEST(GameFeatureStart_PolicyAddsAssets) {
    TestPolicy policy;
    policy.extraFor = "Fish";
    FeatureGame game("extra");
    REQUIRE(game.Add("Boat", "", "a", "Registered") != nullptr);
    REQUIRE(game.Add("Fish", "", "a", "Loaded") != nullptr);
    REQUIRE(game.Start({.policy = &policy, .warm = false}));
    CHECK(!game.IsAssetLoaded(ServerAsset));
    game.features->EnterInitialStates();
    CHECK(game.IsAt("Fish", State::Loaded) && game.IsAssetLoaded(ServerAsset));
    CHECK(!game.IsAssetLoaded(ClientAsset));
    REQUIRE(game.Go("Fish", State::Registered) == ErrorCode::None);
    // 놓은 다음 프레임의 Pump가 내린다.
    REQUIRE(game.Frame(2));
    CHECK(!game.IsAssetLoaded(ServerAsset));

    policy.extraFor = "Boat";
    policy.extraError = ErrorCode::NotReady;
    REQUIRE(game.Go("Boat", State::Loaded, "boat") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Text().EndsWith("Boat!Loaded:NotReady boat:NotReady"));
    CHECK(game.IsAt("Boat", State::Registered));
}

// 프레임으로 갈 때도 정책의 에셋을 기다린다.
TEST(GameFeatureStart_PolicyAssetsThroughFrames) {
    TestPolicy policy;
    policy.extraFor = "Fish";
    FeatureGame game("extraframes");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start({.policy = &policy}));
    CHECK(game.Reach("Fish", State::Active));
    // 없는 에셋을 더하면 실패한다.
    constexpr uint64 MissingAsset = 77;
    REQUIRE(game.Reach("Fish", State::Registered));
    policy.extra = MissingAsset;
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(3));
    CHECK(game.log.Text().EndsWith("up:NotFound") && game.IsAt("Fish", State::Registered));
}

// 게임은 양쪽 bundle을, 클라이언트와 서버 실행 파일은 자기 쪽만 읽는다.
TEST(GameFeatureStart_BundlesFollowTheTarget) {
    const struct {
        DescriptorTargetType target;
        bool client;
        bool server;
    } cases[] = {{DescriptorTargetType::Game, true, true},
                 {DescriptorTargetType::Client, true, false},
                 {DescriptorTargetType::Server, false, true}};
    constexpr uint64 Client[] = {ClientAsset};
    constexpr uint64 Server[] = {ServerAsset};
    for (const auto& one : cases) {
        FeatureGame game("bundles");
        REQUIRE(game.Add("Fish", "", "a", "Loaded") != nullptr);
        REQUIRE(game.Bundle("Fish", "Client", Client));
        REQUIRE(game.Bundle("Fish", "Server", Server));
        REQUIRE(game.Start({.target = one.target, .warm = false}));
        game.features->EnterInitialStates();
        REQUIRE(game.IsAt("Fish", State::Loaded));
        CHECK(game.IsAssetLoaded(ClientAsset) == one.client);
        CHECK(game.IsAssetLoaded(ServerAsset) == one.server);
    }
}

// 플러그인 목록을 올리지 않은 호스트에는 기능이 없다.
TEST(GameFeatureStart_WithoutAPluginList) {
    FeatureGame game("noplugins");
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    REQUIRE(game.Start({.offerPlugins = false}));
    CHECK(game.features->Count() == 0);
    game.features->EnterInitialStates();
    REQUIRE(game.Frame());
    CHECK(game.Go("Fish", State::Active) == ErrorCode::NotFound);
    CHECK(game.log.Took(""));
    StringBuilder<> text(game.disk.env.allocator);
    CHECK(game.features->Describe(text) && text.View().IsEmpty());
}

// 콘솔에서 목록을 보고 켜고 끈다. 엔진이 없으면 그렇다고 알린다.
TEST(GameFeatureStart_ConsoleCommands) {
    FeatureGame game("console");
    REQUIRE(game.Add("Fish", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    auto made = SharedPtr<Transcript>::TryMake(game.disk.env.allocator, game.disk.env.allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = made.Value();
    config::ConfigContext& context = game.settings.Context();
    REQUIRE(cvar::CheatsEnabled.Set(true));
    REQUIRE(context.Sync());
    const auto run = [&](StringView line) noexcept {
        transcript->text.Clear();
        // 명령은 프레임 앞의 Sync에 돈다.
        return context.ExecuteConsoleLine(line, transcript).IsOk() && game.Frame();
    };
    REQUIRE(run("game.setfeature Fish active"));
    CHECK(transcript->text.View().Contains("Fish goes to Active"));
    REQUIRE(game.Frame(6));
    CHECK(game.features->IsActive("Fish"));
    REQUIRE(run("game.listfeatures"));
    CHECK(transcript->text.View().Contains("Dock: Active (target Active)\n"
                                           "Fish: Active (target Active); needs Dock\n"));
    for (const StringView line :
         {StringView("game.setfeature Fish"), StringView("game.setfeature Fish Sleeping")}) {
        REQUIRE(run(line));
        CHECK(transcript->text.View().Contains("usage: game.setfeature"));
    }

    REQUIRE(run("game.setfeature Boat Active"));
    CHECK(transcript->text.View().Contains("Boat cannot go to Active (NotFound)"));

    REQUIRE(game.Stop());
    for (const StringView line :
         {StringView("game.listfeatures"), StringView("game.setfeature Fish Active")}) {
        transcript->text.Clear();
        REQUIRE(context.ExecuteConsoleLine(line, transcript));
        REQUIRE(context.Sync());
        CHECK(transcript->text.View().Contains("no engine with game features is running"));
    }
}

} // namespace game_feature_start_tests_file
