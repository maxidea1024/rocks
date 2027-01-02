#include "NetGameRpcTestSupport.h"

#include <Core/Assert.h>
#include <Gameplay/NetStepSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <NetGame/NetGameStats.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>

// 클라이언트가 만든 입력으로 두 엔진이 같은 스텝을 도는지다(Docs/Design/GameNetworking
// 9.19–9.21절). 구성과 입력의 계산은 NetControl과 NetPrediction의 시험이 본다.

namespace rocks::net::test::net_host_control_tests_file {

using namespace net_game_rpc;
using reflection_fixture::InputMove;

namespace {

constexpr uint32 NoteCount = 512;

// 스텝 하나가 본 것이다.
struct StepNote {
    uint64 tick = 0;
    uint64 seed = 0;
    float forward = 0.0f;
    bool jump = false;
    NetStepFlags flags = NetStepFlags::None;
};

// 스텝마다 다른 입력을 만들고 쓴 것을 적는다.
struct StepNotes : public NetSteppable {
    NetInputType InputType() const noexcept override {
        return NetInputType::Of<InputMove>();
    }

    void ProduceInput(void* input) noexcept override {
        InputMove& move = *static_cast<InputMove*>(input);
        ++produced;
        move.forward = static_cast<float>(produced % 20) * 0.1f - 1.0f;
        move.jump = produced % 7 == 0;
    }

    void NetStep(const NetStepContext& context) noexcept override {
        const InputMove& move = context.Input<InputMove>();
        notes[context.tick % NoteCount] = {.tick = context.tick,
                                           .seed = context.randomSeed,
                                           .forward = move.forward,
                                           .jump = move.jump,
                                           .flags = context.flags};
        last = context.tick;
        if (leaves != nullptr) {
            leaves->Disconnect();
            leaves = nullptr;
        }

        if (kicks != nullptr) {
            CHECK(kicks->TryKick(kicked, "Enough"));
            kicks = nullptr;
        }
    }

    const StepNote* Find(uint64 tick) const noexcept {
        const StepNote& note = notes[tick % NoteCount];
        return note.tick == tick ? &note : nullptr;
    }

    StepNote notes[NoteCount];
    uint64 last = 0;
    uint32 produced = 0;
    NetHost* leaves = nullptr;
    NetHost* kicks = nullptr;
    uint32 kicked = 0;

protected:
    ~StepNotes() = default;
};

class SteppedPawn final : public Pawn, public StepNotes {
    ROCKS_NATIVE_TYPE(SteppedPawn, Pawn, 0x2f71c8e40ad95b36ull, 0xb84d06f3917ea2c5ull)

public:
    explicit SteppedPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }
};

class SteppedTool final : public Actor, public StepNotes {
    ROCKS_NATIVE_TYPE(SteppedTool, Actor, 0x63a90d5ef1724cb8ull, 0x9e15f7a2c84b603dull)

public:
    explicit SteppedTool(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }
};

Result<void> RegisterStepTypes(TypeRegistry& types) noexcept {
    CHECK(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
    CHECK(GeneratedType<InputMove>::Register(types));
    CHECK(RegisterNativeClass<SteppedPawn>(types));
    CHECK(RegisterNativeClass<SteppedTool>(types));
    return RegisterTestTypes(types);
}

struct ControlGames : public Games {
    ControlGames() noexcept : Games(GamesSetup{.registerTypes = &RegisterStepTypes}) {
        Join();
        rules = &server.state;
        pawn = SpawnReplicated<SteppedPawn>(server, {});
        CHECK(server.Current()->With<PlayerController>(
            ControllerAt(server, 0),
            [&](PlayerController& value) noexcept { return value.Possess(pawn); }));
        CHECK(RunUntil([&]() noexcept { return LastOf<SteppedPawn>(client, Remote(pawn)) != 0; }));
    }

    template <class T>
    uint64 LastOf(Table& table, ObjectHandle actor) noexcept {
        const auto last =
            table.Current()->With<T>(actor, [](T& value) noexcept { return value.last; });
        return last ? last.Value() : 0;
    }

    // 서버가 마지막으로 돌린 count tick을 두 쪽이 같은 입력으로 돌았는지다.
    template <class T>
    bool RanTheSame(ObjectHandle actor, uint32 count) noexcept {
        bool same = true;
        uint32 jumps = 0;
        CHECK(server.Current()->With<T>(actor, [&](T& theirs) noexcept {
            CHECK(client.Current()->With<T>(Remote(actor), [&](T& ours) noexcept {
                for (uint32 back = 0; back < count; ++back) {
                    const StepNote* there = theirs.Find(theirs.last - back);
                    const StepNote* here = ours.Find(theirs.last - back);
                    if (there == nullptr || here == nullptr) {
                        same = false;
                        continue;
                    }

                    same = same && there->forward == here->forward && there->jump == here->jump &&
                           there->seed == here->seed && there->seed != 0;
                    same = same && HasFlag(there->flags, NetStepFlags::Authority) &&
                           HasFlag(there->flags, NetStepFlags::InputReal) &&
                           !HasFlag(here->flags, NetStepFlags::Authority) &&
                           HasFlag(here->flags, NetStepFlags::InputReal);
                    jumps += there->jump ? 1 : 0;
                }

                CHECK(ours.produced != 0);
            }));
            // 서버는 접속자의 입력을 만들지 않는다.
            theirs.produced = 0;
        }));
        return same && jumps >= count / 8;
    }

    ObjectHandle pawn;
};

} // namespace

TEST(NetHostControl_ServerRunsTheInputsOfThePlayer) {
    ControlGames games;
    games.Run(5 * Second);
    CHECK(games.RanTheSame<SteppedPawn>(games.pawn, 2 * Second));
    games.Run(Second);
    CHECK(games.server.Current()->With<SteppedPawn>(
        games.pawn, [](SteppedPawn& value) noexcept { CHECK(value.produced == 0); }));
    const NetStatBlock* stats = nullptr;
    games.server.Host().ServerSession()->ForEachPlayer(
        [&](NetSessionPlayer& player) noexcept { stats = &player.Connection().Stats(); });
    REQUIRE(stats != nullptr);
    CHECK(stats->Total(StatInputLostEdges) == 0);

    // 조종을 놓으면 서버가 스스로 돌리고 클라이언트는 돌리지 않는다.
    CHECK(games.server.Current()->With<PlayerController>(
        ControllerAt(games.server, 0),
        [](PlayerController& value) noexcept { value.UnPossess(); }));
    games.Run(Second);
    const uint64 stopped = games.LastOf<SteppedPawn>(games.client, games.Remote(games.pawn));
    games.Run(Second);
    CHECK(games.LastOf<SteppedPawn>(games.client, games.Remote(games.pawn)) == stopped);
    CHECK(games.server.Current()->With<SteppedPawn>(
        games.pawn, [](SteppedPawn& value) noexcept { CHECK(value.produced != 0); }));
}

// 더한 Actor는 그것을 소유한 플레이어의 입력으로 돈다.
TEST(NetHostControl_OwnedActorsJoinTheGroup) {
    ControlGames games;
    NetHost& host = games.server.Host();
    rules = &games.server.state;
    const ObjectHandle tool =
        SpawnReplicated<SteppedTool>(games.server, ControllerAt(games.server, 0));
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(tool).IsNull(); }));
    games.Run(Second);
    CHECK(games.LastOf<SteppedTool>(games.client, games.Remote(tool)) == 0);

    CHECK(host.AddToPredictionGroup({}).Error() == ErrorCode::NotFound);
    CHECK(games.client.Host().AddToPredictionGroup(tool).Error() == ErrorCode::NotReady);
    CHECK((host.AddToPredictionGroup(tool) && host.AddToPredictionGroup(tool)));
    games.Run(5 * Second);
    CHECK(games.RanTheSame<SteppedTool>(tool, 2 * Second));
    CHECK(games.RanTheSame<SteppedPawn>(games.pawn, 2 * Second));

    host.RemoveFromPredictionGroup(tool);
    host.RemoveFromPredictionGroup(tool);
    games.Run(Second);
    const uint64 stopped = games.LastOf<SteppedTool>(games.client, games.Remote(tool));
    games.Run(Second);
    CHECK(games.LastOf<SteppedTool>(games.client, games.Remote(tool)) == stopped);
    CHECK(games.RanTheSame<SteppedPawn>(games.pawn, Second));
}

// Pawn을 바꾸면 새 Pawn이 그 자리에서 입력을 잇고, 앞의 Pawn은 서버가 스스로 돌린다.
TEST(NetHostControl_FollowsThePawnOfThePlayer) {
    ControlGames games;
    rules = &games.server.state;
    const ObjectHandle next = SpawnReplicated<SteppedPawn>(games.server, {});
    CHECK(games.server.Current()->With<PlayerController>(
        ControllerAt(games.server, 0),
        [&](PlayerController& value) noexcept { return value.Possess(next); }));
    REQUIRE(games.RunUntil([&]() noexcept {
        return games.LastOf<SteppedPawn>(games.client, games.Remote(next)) != 0;
    }));
    games.Run(5 * Second);
    CHECK(games.RanTheSame<SteppedPawn>(next, 2 * Second));
    const uint64 stopped = games.LastOf<SteppedPawn>(games.client, games.Remote(games.pawn));
    games.Run(Second);
    CHECK(games.LastOf<SteppedPawn>(games.client, games.Remote(games.pawn)) == stopped);
}

// 서버의 스텝이 그것을 조종하는 접속자를 내보내도 된다.
TEST(NetHostControl_AStepMayRemoveItsPlayer) {
    ControlGames games;
    uint32 player = 0;
    games.server.WithNetPlayer(0,
                               [&](NetPlayer& value) noexcept { player = value.ConnectionId(); });
    rules = &games.server.state;
    CHECK(games.server.Current()->With<SteppedPawn>(games.pawn, [&](SteppedPawn& value) noexcept {
        value.kicked = player;
        value.kicks = &games.server.Host();
    }));
    games.ExpectClosed(NetCloseReason::Kicked);
    games.Run(Second);
}

// 스텝 안에서 접속을 끊어도 그 스텝은 끝까지 돈다.
TEST(NetHostControl_AStepMayLeaveTheServer) {
    ControlGames games;
    rules = &games.client.state;
    CHECK(games.client.Current()->With<SteppedPawn>(
        games.Remote(games.pawn),
        [&](SteppedPawn& value) noexcept { value.leaves = &games.client.Host(); }));
    games.ExpectClosed(NetCloseReason::Quit, false);
}

} // namespace rocks::net::test::net_host_control_tests_file
