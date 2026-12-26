#include "GameFeatureGameScene.h"

#include <TestSupport/Test.h>

// 기능 사이 의존의 시험이다(Docs/Design/ModularGameplay 6.4절): 함께 오르내리기, 상태의 순서,
// 요청이 없는 기능의 내려감, 낮추면 기대는 기능도 낮아짐, 기대는 기능의 실패.
using namespace rocks;

namespace game_feature_dependency_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using State = GameFeatureState;

namespace {

constexpr uint32 EnoughFrames = 12;

// dependent가 needed에 기댄다.
struct Need {
    StringView dependent;
    StringView needed;
};

// 상태가 바뀔 때마다 기대는 기능의 상태가 낮지 않은지 본다.
class OrderWatch {
public:
    OrderWatch(FeatureGame& game, Span<const Need> needs) noexcept : game_(game), needs_(needs) {
        const auto added = game.features->stateChanged.TryAddLambda(
            [this](StringView, State, State) noexcept { Look(); });
        CHECK(added);
    }

    bool WasOrdered() const noexcept {
        return changes_ != 0 && broken_ == 0;
    }

private:
    void Look() noexcept {
        ++changes_;
        for (const Need& need : needs_) {
            if (game_.features->StateOf(need.needed).Value() <
                game_.features->StateOf(need.dependent).Value()) {
                ++broken_;
            }
        }
    }

    FeatureGame& game_;
    Span<const Need> needs_;
    uint32 changes_ = 0;
    uint32 broken_ = 0;
};

bool AllAt(FeatureGame& game, Span<const StringView> names, State state) noexcept {
    for (const StringView name : names) {
        if (!game.IsAt(name, state)) {
            printf("%.*s is %.*s\n", static_cast<int>(name.ByteCount()), name.Data(),
                   static_cast<int>(
                       GameFeatureStateName(game.features->StateOf(name).Value()).ByteCount()),
                   GameFeatureStateName(game.features->StateOf(name).Value()).Data());
            return false;
        }
    }

    return true;
}

} // namespace

// 사슬: Fish → Boat → Dock. Fish만 켜도 셋이 켜지고, Fish를 끄면 요청이 없는 둘도 내려간다.
TEST(GameFeatureDependency_ChainMovesTogether) {
    constexpr Need Needs[] = {{"Fish", "Boat"}, {"Boat", "Dock"}};
    constexpr StringView Names[] = {"Dock", "Boat", "Fish"};
    FeatureGame game("chain");
    REQUIRE(game.Add("Fish", "Boat") != nullptr);
    REQUIRE(game.Add("Boat", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.features->Count() == 3);
    // 기대는 기능이 앞이다.
    CHECK(game.features->At(0).name == "Dock" && game.features->At(2).name == "Fish");
    OrderWatch watch(game, Needs);
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(AllAt(game, Names, State::Active));
    CHECK(game.features->At(0).wanted == State::Installed &&
          game.features->At(0).target == State::Active);
    CHECK(game.log.Text().EndsWith("Fish.a+on Fish=Active up:ok"));
    game.log.Clear();

    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(AllAt(game, Names, State::Installed));
    CHECK(game.log.Took("Fish.a-on Fish=Loaded Boat.a-on Boat=Loaded Dock.a-on Dock=Loaded "
                        "Fish.a-load Fish=Registered Boat.a-load Boat=Registered Dock.a-load "
                        "Dock=Registered Fish.a-reg Fish.a-make Fish=Installed Boat.a-reg "
                        "Boat.a-make Boat=Installed Dock.a-reg Dock.a-make Dock=Installed "
                        "down:ok"));
    CHECK(watch.WasOrdered());
}

// 마름모: Fish → Boat·Raft → Dock. 따로 켠 기능은 남고, 낮춘 기능에 기대는 기능은 같은 상태로
// 낮아진다.
TEST(GameFeatureDependency_DiamondKeepsWhatIsAsked) {
    constexpr Need Needs[] = {
        {"Fish", "Boat"}, {"Fish", "Raft"}, {"Boat", "Dock"}, {"Raft", "Dock"}};
    constexpr StringView Names[] = {"Dock", "Boat", "Raft", "Fish"};
    FeatureGame game("diamond");
    REQUIRE(game.Add("Fish", "Boat,Raft") != nullptr);
    REQUIRE(game.Add("Boat", "Dock") != nullptr);
    REQUIRE(game.Add("Raft", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    OrderWatch watch(game, Needs);
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None);
    REQUIRE(game.Go("Raft", State::Active) == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    REQUIRE(AllAt(game, Names, State::Active));

    // Boat를 끄면 Fish도 꺼진다. Raft는 따로 요청했고, Dock은 Raft가 붙잡는다.
    REQUIRE(game.Go("Boat", State::Installed, "boat") == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(game.IsAt("Fish", State::Installed) && game.IsAt("Boat", State::Installed));
    CHECK(game.IsAt("Raft", State::Active) && game.IsAt("Dock", State::Active));
    REQUIRE(game.Go("Raft", State::Installed) == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(AllAt(game, Names, State::Installed));
    CHECK(watch.WasOrdered());
}

// 아래 기능을 낮추면 올라가던 위 기능의 답은 Cancelled이고 목표도 같은 상태가 된다.
TEST(GameFeatureDependency_LoweringCancelsDependents) {
    FeatureGame game("lower");
    REQUIRE(game.Add("Fish", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Active, "fish") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    game.log.Clear();
    REQUIRE(game.Go("Dock", State::Registered, "dock") == ErrorCode::None);
    CHECK(game.features->At(1).wanted == State::Registered);
    REQUIRE(game.Frame());
    CHECK(game.log.Text().Contains("fish:Cancelled") && game.log.Text().Contains("dock:ok"));
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(game.IsAt("Fish", State::Registered) && game.IsAt("Dock", State::Registered));

    // 아래를 다시 올려도 위는 요청한 만큼만 간다.
    REQUIRE(game.Go("Dock", State::Active) == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(game.IsAt("Fish", State::Registered) && game.IsAt("Dock", State::Active));
}

// 아래 기능의 실패는 건너 기대는 기능까지 DependencyFailed로 알린다. 요청이 없던 가운데 기능에는
// 알리지 않는다.
TEST(GameFeatureDependency_FailureReachesDependents) {
    constexpr StringView Names[] = {"Dock", "Boat", "Fish"};
    FeatureGame game("broken");
    REQUIRE(game.Add("Fish", "Boat") != nullptr);
    REQUIRE(game.Add("Boat", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Registered));
    game.log.Clear();
    game.log.failAt = "Dock.a";
    game.log.failHook = FeatureLog::Hook::Loading;
    game.log.failure = ErrorCode::Busy;
    REQUIRE(game.Go("Fish", State::Active, "fish") == ErrorCode::None);
    REQUIRE(game.Frame(EnoughFrames));
    CHECK(game.log.Took("Dock.a+load Dock!Loaded:Busy Fish!Active:DependencyFailed "
                        "fish:DependencyFailed"));
    CHECK(AllAt(game, Names, State::Registered));
    CHECK(game.features->LastError("Fish").Contains("Dock") &&
          game.features->LastError("Boat").IsEmpty());

    game.log.failure = ErrorCode::None;
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(AllAt(game, Names, State::Active));
}

// 기능이 아닌 플러그인은 목록에 없고, 거기 기대는 기능을 막지 않는다.
TEST(GameFeatureDependency_PlainPluginsAreAlwaysThere) {
    FeatureGame game("plain");
    REQUIRE(game.AddPlugin("Water"));
    REQUIRE(game.Add("Fish", "Water") != nullptr);
    REQUIRE(game.Start());
    CHECK(game.features->Count() == 1);
    CHECK(game.Go("Water", State::Active) == ErrorCode::NotFound);
    CHECK(game.Reach("Fish", State::Active));
}

// 엔진이 끝나면 기대는 기능부터 모두 내려가고 남은 답은 ShuttingDown이다.
TEST(GameFeatureDependency_ShutdownTurnsEverythingOff) {
    FeatureGame game("shutdown");
    REQUIRE(game.Add("Fish", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Add("Raft") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Active));
    // 올라가던 가운데에 끝난다.
    REQUIRE(game.Reach("Raft", State::Registered));
    REQUIRE(game.Go("Raft", State::Active, "raft") == ErrorCode::None);
    game.log.Clear();
    REQUIRE(game.Stop());
    CHECK(game.log.Text().EndsWith("Dock.a-reg Dock.a-make Dock=Installed raft:ShuttingDown"));
    CHECK(game.log.Text().Contains("Fish.a-on Fish=Loaded Fish.a-load Fish=Registered Fish.a-reg "
                                   "Fish.a-make Fish=Installed Dock.a-on"));
    CHECK(game.log.Text().Contains("Raft.a-reg Raft.a-make Raft=Installed"));
    CHECK(!game.log.Text().Contains("Raft=Loaded"));
}

} // namespace game_feature_dependency_tests_file
