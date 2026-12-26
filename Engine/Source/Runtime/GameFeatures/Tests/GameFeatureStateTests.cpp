#include "GameFeatureGameScene.h"

#include <TestSupport/Test.h>

// 기능 하나의 상태 기계 시험이다(Docs/Design/ModularGameplay 5.3·6.4절): 걸음의 차례, 모든 (상태,
// 목표) 쌍, 가다가 바뀌는 목표, 답, hook의 실패와 되돌리기, 못 쓰는 데이터, 걸음 상한.
using namespace rocks;

namespace game_feature_state_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using State = GameFeatureState;
using Hook = FeatureLog::Hook;

namespace {

// Installed에서 Active까지 가는 프레임 수다: 데이터 요청, 등록과 에셋 요청, 로드와 켜기.
constexpr uint32 FramesToActive = 3;

} // namespace

// 이름과 값이 오간다. 대소문자를 가리지 않는다.
TEST(GameFeatureState_NamesRoundTrip) {
    constexpr StringView Names[] = {"Installed", "Registered", "Loaded", "Active"};
    static_assert(sizeof(Names) / sizeof(Names[0]) == GameFeatureStateCount);
    for (usize index = 0; index < GameFeatureStateCount; ++index) {
        const State state = static_cast<State>(index);
        CHECK(GameFeatureStateName(state) == Names[index]);
        const Optional<State> parsed = ParseGameFeatureState(Names[index]);
        CHECK(parsed.HasValue() && parsed.Value() == state);
    }

    CHECK(ParseGameFeatureState("active").HasValue());
    CHECK(!ParseGameFeatureState("").HasValue());
    CHECK(!ParseGameFeatureState("Activ").HasValue());
    CHECK(!ParseGameFeatureState("Active ").HasValue());
}

// 켤 때는 action 차례로, 끌 때는 역순으로 부른다. 실행 객체는 Registered에 만들고 Installed로 가며
// 없앤다. 답은 이른 프레임에 한 번 온다.
TEST(GameFeatureState_StepsInOrder) {
    FeatureGame game("steps");
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start());
    CHECK(game.features->Count() == 1);
    CHECK(game.IsAt("Fish", State::Installed));
    CHECK(!game.features->StateOf("Boat").HasValue());
    CHECK(!game.features->IsActive("Boat") && game.features->LastError("Boat").IsEmpty());

    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    // 요청만으로는 아무것도 일어나지 않는다.
    CHECK(game.log.Took(""));
    REQUIRE(game.Frame());
    CHECK(game.log.Took(""));
    CHECK(game.features->At(0).waiting && game.features->At(0).target == State::Active);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+make Fish.b+make Fish.a+reg Fish.b+reg Fish=Registered"));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+load Fish.b+load Fish=Loaded Fish.a+on Fish.b+on Fish=Active "
                        "up:ok"));
    CHECK(game.features->IsActive("Fish"));
    const GameFeatureInfo info = game.features->At(0);
    CHECK(info.name == "Fish" && info.state == State::Active && info.wanted == State::Active);
    CHECK(!info.waiting && info.lastError.IsEmpty());
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));

    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.b-on Fish.a-on Fish=Loaded Fish.b-load Fish.a-load Fish=Registered "
                        "Fish.b-reg Fish.a-reg Fish.b-make Fish.a-make Fish=Installed down:ok"));
    CHECK(!game.features->IsActive("Fish"));
}

// 네 상태에서 네 목표로 가는 열여섯 쌍이 지나는 단계만큼의 hook만 부르고 답은 한 번이다.
TEST(GameFeatureState_EveryTransition) {
    constexpr StringView Up[] = {"Fish.a+make Fish.a+reg Fish=Registered",
                                 "Fish.a+load Fish=Loaded", "Fish.a+on Fish=Active"};
    constexpr StringView Down[] = {"Fish.a-reg Fish.a-make Fish=Installed",
                                   "Fish.a-load Fish=Registered", "Fish.a-on Fish=Loaded"};
    FeatureGame game("pairs");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    for (usize from = 0; from < GameFeatureStateCount; ++from) {
        for (usize to = 0; to < GameFeatureStateCount; ++to) {
            REQUIRE(game.Reach("Fish", static_cast<State>(from)));
            game.log.Clear();
            REQUIRE(game.Go("Fish", static_cast<State>(to), "done") == ErrorCode::None);
            REQUIRE(game.Frame(FramesToActive + 1));
            StringBuilder<> expected(game.disk.env.allocator);
            for (usize step = from; step < to; ++step) {
                REQUIRE(expected.TryAppendFormat("{} ", Up[step]));
            }

            for (usize step = from; step > to; --step) {
                REQUIRE(expected.TryAppendFormat("{} ", Down[step - 1]));
            }

            REQUIRE(expected.TryAppend("done:ok"));
            CHECK(game.log.Took(expected.View()));
            CHECK(game.IsAt("Fish", static_cast<State>(to)));
        }
    }
}

// 가는 도중에 목표가 바뀐다: 읽는 중이면 취소하고, 앞 요청은 Cancelled를 받고, 한 프레임 안에 두 번
// 바꾸면 마지막만 남는다.
TEST(GameFeatureState_TargetChangesOnTheWay) {
    FeatureGame game("changes");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());

    // 데이터를 읽는 중에 내린다.
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame());
    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    CHECK(game.log.Took(""));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("up:Cancelled down:ok"));
    CHECK(!game.features->At(0).waiting);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("") && game.IsAt("Fish", State::Installed));

    // 에셋을 읽는 중에 내린다.
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    REQUIRE(game.IsAt("Fish", State::Registered));
    game.log.Clear();
    REQUIRE(game.Go("Fish", State::Registered, "stay") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("up:Cancelled stay:ok") && game.IsAt("Fish", State::Registered));

    // 취소한 뒤 다시 올라간다. 한 프레임 안의 앞 요청은 취소된다.
    REQUIRE(game.Go("Fish", State::Loaded, "first") == ErrorCode::None);
    REQUIRE(game.Go("Fish", State::Active, "second") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("first:Cancelled Fish.a+load Fish=Loaded Fish.a+on Fish=Active second:ok"));

    // 내렸다가 같은 프레임에 되돌리면 걸음이 없다.
    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Go("Fish", State::Active, "back") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("down:Cancelled back:ok"));
}

// 답의 규칙: 이미 그 상태여도 다음 프레임에 한 번, 받아들이지 않은 요청의 답은 부른 쪽에 남고,
// 엔진이 끝나면 ShuttingDown이다. 답 안에서 다시 요청해도 된다.
TEST(GameFeatureState_Answers) {
    FeatureGame game("answers");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Installed, "same") == ErrorCode::None);
    CHECK(game.log.Took(""));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("same:ok"));
    REQUIRE(game.Frame());
    CHECK(game.log.Took(""));

    GameFeatureCallback kept = game.log.Answer("kept");
    CHECK(game.features->SetTargetState("Boat", State::Active, Move(kept)).Error() ==
          ErrorCode::NotFound);
    CHECK(static_cast<bool>(kept));
    constexpr State BeyondActive = static_cast<State>(GameFeatureStateCount);
    CHECK(game.features->SetTargetState("Fish", BeyondActive, Move(kept)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(static_cast<bool>(kept));
    // 이름은 대소문자를 가린다(플러그인 이름과 같다).
    CHECK(game.Go("fish", State::Active) == ErrorCode::NotFound);

    // 답 안의 요청은 다음 프레임에 답을 받는다.
    auto again = GameFeatureCallback::TryCreate(
        game.disk.env.allocator, [&game](Result<void> result) noexcept {
            CHECK(result);
            game.log.Add("first");
            CHECK(game.Go("Fish", State::Installed, "second") == ErrorCode::None);
        });
    REQUIRE(again);
    REQUIRE(game.features->SetTargetState("Fish", State::Installed, Move(again.Value())));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("first"));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("second:ok"));

    REQUIRE(game.Reach("Fish", State::Registered));
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    game.log.Clear();
    REQUIRE(game.Stop());
    CHECK(game.log.Took("Fish.a-reg Fish.a-make Fish=Installed up:ShuttingDown"));
}

// 들어가는 hook 넷이 가운데 action에서 실패한다: 이미 성공한 action만 역순으로 되돌리고, 앞 상태에
// 남고, 알림과 답이 그 오류를 준다. 원인이 사라지면 다시 켜진다.
TEST(GameFeatureState_HookFailuresRollBack) {
    const struct {
        Hook hook;
        State before;
        State attempted;
        StringView words;
    } cases[] = {
        {Hook::Create, State::Installed, State::Registered,
         "Fish.a+make Fish.b+make Fish.a-make Fish!Registered:Busy up:Busy"},
        {Hook::Registering, State::Installed, State::Registered,
         "Fish.a+make Fish.b+make Fish.c+make Fish.a+reg Fish.b+reg Fish.a-reg Fish.c-make "
         "Fish.b-make Fish.a-make Fish!Registered:Busy up:Busy"},
        {Hook::Loading, State::Registered, State::Loaded,
         "Fish.a+load Fish.b+load Fish.a-load Fish!Loaded:Busy up:Busy"},
        {Hook::Activating, State::Loaded, State::Active,
         "Fish.a+on Fish.b+on Fish.a-on Fish!Active:Busy up:Busy"},
    };
    FeatureGame game("failures");
    REQUIRE(game.Add("Fish", "", "abc") != nullptr);
    REQUIRE(game.Start());
    for (const auto& one : cases) {
        REQUIRE(game.Reach("Fish", one.before));
        game.log.Clear();
        game.log.failAt = "Fish.b";
        game.log.failHook = one.hook;
        game.log.failure = ErrorCode::Busy;
        REQUIRE(game.Go("Fish", one.attempted, "up") == ErrorCode::None);
        REQUIRE(game.Frame(FramesToActive));
        CHECK(game.log.Took(one.words));
        CHECK(game.IsAt("Fish", one.before));
        CHECK(game.features->At(0).wanted == one.before && !game.features->At(0).waiting);
        CHECK(game.features->LastError("Fish").Contains("action 1"));
        // 저절로 다시 하지 않는다.
        REQUIRE(game.Frame(2));
        CHECK(game.log.Took(""));

        game.log.failure = ErrorCode::None;
        REQUIRE(game.Go("Fish", State::Active, "again") == ErrorCode::None);
        CHECK(game.features->LastError("Fish").IsEmpty());
        REQUIRE(game.Frame(FramesToActive));
        CHECK(game.features->IsActive("Fish"));
        CHECK(game.log.Text().EndsWith("again:ok"));
    }
}

// 데이터가 없거나 쓸 수 없으면 등록이 이유와 함께 실패한다.
TEST(GameFeatureState_UnusableData) {
    FeatureGame game("data");
    REQUIRE(game.Add("Fish") != nullptr);
    GameFeatureData* boat = game.Add("Boat");
    REQUIRE(boat != nullptr);
    REQUIRE(game.Action(*boat, 0)->problem.TryAssign("the sail is missing"));
    GameFeatureData* dock = game.Add("Dock", "", "ab");
    REQUIRE(dock != nullptr);
    game.Action(*dock, 1)->createNothing = true;
    game.OmitData("Fish");
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Active, "fish") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("Fish!Registered:NotFound fish:NotFound"));
    CHECK(game.features->LastError("Fish").Contains("/Fish/Fish was not found"));

    REQUIRE(game.Go("Boat", State::Active, "boat") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("Boat!Registered:InvalidArgument boat:InvalidArgument"));
    CHECK(game.features->LastError("Boat").Contains("the sail is missing"));

    REQUIRE(game.Go("Dock", State::Active, "dock") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took(
        "Dock.a+make Dock.a-make Dock!Registered:InvalidArgument dock:InvalidArgument"));
    CHECK(game.features->LastError("Dock").Contains("action 1"));
}

// action이 없는 기능도 켜지고 꺼진다(데이터의 미리 올릴 에셋만 쓰는 기능).
TEST(GameFeatureState_WithoutActions) {
    FeatureGame game("empty");
    REQUIRE(game.Add("Fish", "", "") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive));
    CHECK(game.log.Took("Fish=Registered Fish=Loaded Fish=Active up:ok"));
    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish=Loaded Fish=Registered Fish=Installed down:ok"));
}

// hook이 목표를 서로 뒤집어도 프레임이 끝난다(기능마다 여섯 걸음). 남은 일은 다음 프레임에 한다.
TEST(GameFeatureState_StepLimitEndsTheFrame) {
    FeatureGame game("limit");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    auto flip = Function<void(Hook, StringView)>::TryCreate(
        game.disk.env.allocator, [&game](Hook hook, StringView) noexcept {
            if (hook == Hook::Activating) {
                CHECK(game.Go("Fish", State::Loaded) == ErrorCode::None);
            } else if (hook == Hook::Deactivating) {
                CHECK(game.Go("Fish", State::Active) == ErrorCode::None);
            }
        });
    REQUIRE(flip);
    game.log.onHook = Move(flip.Value());
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+on Fish=Active Fish.a-on Fish=Loaded Fish.a+on Fish=Active "
                        "Fish.a-on Fish=Loaded Fish.a+on Fish=Active Fish.a-on Fish=Loaded"));
    game.log.onHook = {};
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+on Fish=Active"));
}

// 알림 안에서 목표를 바꿔도 된다.
TEST(GameFeatureState_NotificationsMayChangeTargets) {
    FeatureGame game("notify");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    const auto stop =
        game.features->stateChanged.TryAddLambda([&game](StringView, State, State state) noexcept {
            if (state == State::Loaded) {
                CHECK(game.Go("Fish", State::Registered, "down") == ErrorCode::None);
            }
        });
    REQUIRE(stop);
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(FramesToActive + 1));
    CHECK(game.log.Took("Fish.a+make Fish.a+reg Fish=Registered Fish.a+load Fish=Loaded "
                        "Fish.a-load Fish=Registered up:Cancelled down:ok"));
}

} // namespace game_feature_state_tests_file
