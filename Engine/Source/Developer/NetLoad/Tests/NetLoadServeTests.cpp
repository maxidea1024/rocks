#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <NetBase/NetTime.h>
#include <NetBots/NetBotCrowd.h>
#include <NetGame/NetHost.h>
#include <NetLoad/NetLoadActors.generated.h>
#include <NetLoad/NetLoadActors.h>
#include <NetLoad/NetLoadServe.h>
#include <NetSession/NetSessionServer.h>
#include <NetSocket/NetSocket.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 부하 장면의 서버만 띄우는 길이다(Docs/Design/GameNetworking 7.59절). OS 소켓을 쓰므로 실제 시간이
// 흐른다. 시한은 시험이 멈추지 않게 할 뿐이다.
using namespace rocks;
using namespace rocks::net;

namespace net_load_serve_tests_file {

constexpr uint64 PatientNs = 60'000'000'000;

// 정원이 찰 때까지 봇을 붙이고, Act가 참을 돌려줄 때까지 돈다.
class Scene : public EngineLoopHooks {
public:
    explicit Scene(NetLoadScene scene) noexcept {
        desc.scene = scene;
        desc.connections = 2;
        desc.actors = 50;
        desc.movers = 10;
        desc.neighbors = 10;
        desc.crowdActors = 20;
        desc.crowdMovers = 5;
        serve.port = 0;
        serve.context = this;
        serve.configure = [](void* context, EngineConfig& engine, TimeStepPolicy&) noexcept {
            engine.hooks = static_cast<Scene*>(context);
        };
        serve.onStarted = [](void* context, NetHost& host, World& world) noexcept {
            auto& self = *static_cast<Scene*>(context);
            self.host = &host;
            self.world = &world;
            self.Join();
        };
    }

    Result<void> Serve() noexcept {
        beginNs_ = platform::MonotonicNanoseconds();
        auto served = ServeNetLoad(rocks::test::ProcessModules(), desc, serve);
        for (NetBotCrowd& crowd : crowds_) {
            crowd.Stop();
        }

        return served;
    }

    void PumpEvents(Engine& engine) noexcept override {
        platform::SleepFor(1);
        if (host == nullptr) {
            return; // 아직 시작하는 중이다
        }

        ++frames;
        isLate = platform::MonotonicNanoseconds() - beginNs_ > PatientNs;
        if (isLate || Act()) {
            engine.RequestExit();
        }
    }

    virtual bool Act() noexcept = 0;

    void Join() noexcept {
        NetSessionServer& session = *host->ServerSession();
        NetBotTarget target;
        target.address = session.Endpoint().LocalAddress();
        target.publicKey = session.Endpoint().PublicKey();
        target.schemaHash = session.SchemaHash();
        target.contentHash = session.ContentHash();
        NetBotCrowdDesc bots;
        bots.count = desc.connections;
        bots.joinRate = 100;
        ++joins_;
        CHECK(Crowd().TryStart(Move(bots), target));
    }

    // 마지막으로 붙인 무리다.
    NetBotCrowd& Crowd() noexcept {
        return crowds_[joins_ - 1];
    }

    bool AreAllPlaying() noexcept {
        return Crowd().Status().playing == desc.connections;
    }

    // 접속자의 Pawn이 있는 자리다.
    usize ReadPlaces(Vec3d (&places)[4]) noexcept {
        usize count = 0;
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            auto read = world->With<NetLoadPawn>(
                actor, [](const NetLoadPawn& pawn) noexcept { return pawn.ActorLocation(); });
            if (read && !world->IsPendingDestroy(actor) && count < 4) {
                places[count++] = read.Value();
            }
        });
        return count;
    }

    NetLoadDesc desc;
    NetLoadServeDesc serve;
    NetHost* host = nullptr;
    World* world = nullptr;
    uint32 frames = 0;
    bool isLate = false;

private:
    uint64 beginNs_ = 0;
    // 무리는 한 번만 시작한다.
    NetBotCrowd crowds_[2];
    uint32 joins_ = 0;
};

// 나간 접속자의 자리를 다음 접속자가 쓴다. Crowd의 접속자는 서 있으므로 자리로 안다.
TEST(NetLoad_ServeGivesTheSeatsOfTheGoneToTheNext) {
    class Turnover final : public Scene {
    public:
        Turnover() noexcept : Scene(NetLoadScene::Crowd) {
        }

        bool Act() noexcept override {
            if (!isSecond) {
                if (!hasLeft && AreAllPlaying() && ReadPlaces(first) == 2) {
                    Crowd().Leave();
                    hasLeft = true;
                }

                if (hasLeft && Crowd().Status().IsOver() && host->PlayerCount() == 0) {
                    Join();
                    isSecond = true;
                }

                return false;
            }

            return AreAllPlaying() && ReadPlaces(second) == 2;
        }

        Vec3d first[4];
        Vec3d second[4];
        bool hasLeft = false;
        bool isSecond = false;
    };

    Turnover scene;
    CHECK(scene.Serve());
    REQUIRE((!scene.isLate && scene.isSecond));
    CHECK(!(scene.first[0] == scene.first[1]));
    CHECK(((scene.first[0] == scene.second[0] && scene.first[1] == scene.second[1]) ||
           (scene.first[0] == scene.second[1] && scene.first[1] == scene.second[0])));
}

// 접속자의 Pawn을 장면이 걷게 한다.
TEST(NetLoad_ServeWalksThePlayers) {
    class Walk final : public Scene {
    public:
        explicit Walk(NetLoadScene scene) noexcept : Scene(scene) {
        }

        bool Act() noexcept override {
            if (startFrame == 0) {
                if (AreAllPlaying() && ReadPlaces(before) == 2) {
                    startFrame = frames;
                }

                return false;
            }

            return frames == startFrame + 10 && ReadPlaces(after) == 2;
        }

        uint32 startFrame = 0;
        Vec3d before[4];
        Vec3d after[4];
    };

    for (const NetLoadScene kind : {NetLoadScene::Steady, NetLoadScene::Mixed}) {
        Walk scene(kind);
        CHECK(scene.Serve());
        REQUIRE(!scene.isLate);
        CHECK(!(scene.before[0] == scene.after[0]) && !(scene.before[1] == scene.after[1]));
    }
}

class Unused final : public Scene {
public:
    explicit Unused(NetLoadScene scene) noexcept : Scene(scene) {
    }

    bool Act() noexcept override {
        return true;
    }
};

TEST(NetLoad_ServeRefusesWrongValues) {
    for (const NetLoadScene kind :
         {NetLoadScene::Burst, NetLoadScene::Busy, NetLoadScene::Upstream}) {
        Unused scene(kind);
        CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    }

    Unused scene(NetLoadScene::Steady);
    scene.serve.address = NetAddress::Memory(1);
    CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    scene.serve.address = {};
    CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    scene.serve.address = NetAddress::Ipv4Loopback(0);
    scene.desc.roundTripMs = 100;
    CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    scene.desc.roundTripMs = 0;
    scene.desc.lossPercent = 2;
    CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    scene.desc.lossPercent = 0;
    scene.desc.connections = 0;
    CHECK(scene.Serve().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.host == nullptr);
}

// 이미 쓰이는 포트면 시작하지 못했다고 돌려준다. 엔진만 혼자 돌지 않는다.
TEST(NetLoad_ServeFailsWithoutItsPort) {
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto taken = NetSocket::TryOpen(desc);
    REQUIRE(taken);
    Unused scene(NetLoadScene::Steady);
    scene.serve.port = taken.Value().LocalAddress().Port();
    CHECK(!scene.Serve());
    CHECK(scene.host == nullptr);
}

} // namespace net_load_serve_tests_file
