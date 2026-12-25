#include "NetPlaceTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>

// 여럿을 아무렇게나 붙이고 떼고 없애고 끝내는 동안 손실, 만들기와 옮기기의 실패, 이쪽 게임의
// 개입이 있어도, 멈추면 모두 서버와 같은 자리인지 본다(Docs/Design/GameNetworking 6.36절).
namespace rocks::net::test {
namespace net_place_random_tests_file {

constexpr usize MaxLive = 7;
// 번호를 곧 다시 쓰게 적게 둔다.
constexpr uint32 MaxSlots = 11;

struct Seen {
    uint32 lost = 0;
    uint32 waiting = 0;
    uint32 held = 0;
    uint32 failed = 0;
    uint32 final = 0;
    uint32 released = 0;
    uint32 killed = 0;
    uint32 undone = 0; // 이쪽 게임이 붙인 것을 되돌렸다
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed, Seen& seen) noexcept
        : random_(seed), seen_(seen), rig_(types, nullptr, {.maxObjects = MaxSlots}) {
        rig_.onEvent = PlaceRig::Hook::CreateLambda(
            [this](const PlaceEvent& event) noexcept { OnEvent(event); });
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps && healthy_; ++step) {
            for (uint32 count = 1 + random_.NextUInt32Below(3); count != 0; --count) {
                Change();
            }

            rig_.client.host.spawnError = Chance(15) ? ErrorCode::Busy : ErrorCode::None;
            rig_.placeFails = Chance(10);
            TestPacket packet;
            rig_.Write(packet);
            if (Chance(30)) {
                ++seen_.lost;
                rig_.Lose(packet);
            } else {
                Expect(rig_.Read(packet) == ErrorCode::None, "A good frame was rejected");
            }

            Interfere();
            // 가끔 오래 멈춘다. 떼어 낼 객체가 부모를 포기하는 시간을 넘긴다.
            seen_.waiting += rig_.Apply(Chance(10) ? PlaceRig::LimitMs : 100) != 0 ? 1 : 0;
            Check();
            rig_.trace.Clear();
        }
    }

    bool Settle() noexcept {
        rig_.client.host.spawnError = ErrorCode::None;
        rig_.placeFails = false;
        // 이쪽 게임이 옮긴 것은 다음에 받을 때 맞춰진다.
        for (usize index = 0; index < liveCount_; ++index) {
            const PlaceSpot spot = rig_.Server(live_[index]);
            rig_.Move(live_[index], spot.parent, spot.value + 1);
        }

        rig_.Settle();
        (void)rig_.Apply();
        Expect(rig_.Apply(2 * PlaceRig::LimitMs) == 0, "Objects still wait");
        for (usize index = 0; index < liveCount_; ++index) {
            Expect(rig_.IsPlaced(live_[index]), "An object is not where the server has it");
        }

        Check();
        return healthy_;
    }

    // 기다리는 것이 남은 채로 비운다. 남기기로 한 것만 남는다.
    bool ClearInTheMiddle() noexcept {
        rig_.placeFails = false;
        rig_.client.replication.Clear(rig_.client.context);
        for (usize index = 0; index < liveCount_; ++index) {
            Expect(!rig_.IsLive(live_[index]), "An object outlived Clear");
        }

        Expect(rig_.client.replication.ObjectCount() == 0 &&
                   rig_.client.replication.Store().Count() == 0,
               "Clear left state behind");
        return healthy_;
    }

private:
    bool Chance(uint32 percent) noexcept {
        return random_.NextUInt32Below(100) < percent;
    }

    void Expect(bool condition, StringView otherwise) noexcept {
        if (!condition && healthy_) {
            healthy_ = false;
            Log::Error(LogCategory{"NetTest"}, "{Problem}, step trace {Trace}", otherwise,
                       rig_.trace.View());
        }
    }

    // 붙지 않는 것이면 0이다.
    uint32 PickParent(uint32 child) noexcept {
        if (liveCount_ == 0 || Chance(30)) {
            return 0;
        }

        const uint32 parent = live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
        for (uint32 at = parent; at != 0; at = rig_.Server(at).parent) {
            if (at == child) {
                return 0; // 서버에는 고리가 없다
            }
        }

        return parent;
    }

    // 서버가 더 복제하지 않는 부모에는 붙일 수 없다.
    void Leave(usize index) noexcept {
        const uint32 label = live_[index];
        live_[index] = live_[--liveCount_];
        for (usize other = 0; other < liveCount_; ++other) {
            if (rig_.Server(live_[other]).parent == label) {
                rig_.Move(live_[other], 0, ++lastValue_);
            }
        }
    }

    void Change() noexcept {
        const uint32 kind = random_.NextUInt32Below(100);
        if (liveCount_ == 0 || (kind < 25 && liveCount_ < MaxLive)) {
            // 자리가 모자라면 이번에는 만들지 않는다.
            if (liveCount_ + rig_.server.replication.AwaitingReuse() < MaxSlots - 1) {
                live_[liveCount_++] = rig_.Add(PickParent(0), ++lastValue_);
            }

            return;
        }

        const usize index = random_.NextUInt32Below(static_cast<uint32>(liveCount_));
        const uint32 label = live_[index];
        if (kind < 80) {
            const uint32 parent = PickParent(label);
            rig_.Move(label, parent, ++lastValue_, parent != 0 && Chance(30));
        } else if (kind < 90) {
            rig_.Stop(label, Chance(80));
            Leave(index);
        } else {
            rig_.Destroy(label);
            Leave(index);
        }
    }

    // 이쪽 게임이 붙이거나 없앤다. 없앤 것은 서버도 없앤다. 그러지 않으면 거기 붙는 것이 끝내
    // 자리를 잡지 못한다.
    void Interfere() noexcept {
        if (liveCount_ == 0 || !Chance(25)) {
            return;
        }

        const usize index = random_.NextUInt32Below(static_cast<uint32>(liveCount_));
        const uint32 label = live_[index];
        const uint32 other = live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
        if (!rig_.IsLive(label) || !rig_.IsFinished(label)) {
            return;
        }

        if (Chance(25)) {
            ++seen_.killed;
            rig_.KillLocally(label);
            rig_.Destroy(label);
            Leave(index);
        } else if (rig_.IsLive(other) && rig_.IsFinished(other) &&
                   rig_.AttachLocally(label, other, 0) && Chance(50)) {
            ++seen_.undone;
            rig_.client.replication.RequestPlace(rig_.IdOf(label));
        }
    }

    void OnEvent(const PlaceEvent& event) noexcept {
        seen_.held += event.name == "hold" ? 1 : 0;
        seen_.failed += event.name == "fail" ? 1 : 0;
        seen_.final += event.name == "final" ? 1 : 0;
        seen_.released += event.name == "detach" ? 1 : 0;
        // 시작한 것은 부모가 먼저 시작했다.
        const uint32 parent = event.name == "place" ? rig_.Local(event.label).parent : 0;
        Expect(parent == 0 || (rig_.IsLive(parent) && rig_.IsFinished(parent)),
               "An object joined a parent that is not there");
    }

    void Check() noexcept {
        for (usize index = 0; index < liveCount_; ++index) {
            const uint32 label = live_[index];
            const uint32 parent = rig_.IsLive(label) ? rig_.Local(label).parent : 0;
            Expect(parent == 0 || rig_.IsLive(parent), "An object follows a dead parent");
        }
    }

    RandomStream random_;
    Seen& seen_;
    PlaceRig rig_;
    uint32 live_[MaxLive]{};
    usize liveCount_ = 0;
    int32 lastValue_ = 0;
    bool healthy_ = true;
};

TEST(NetPlace_RandomTreesSettleLikeTheServer) {
    ReplicationTypes types;
    Seen seen;
    for (uint64 seed = 1; seed <= 150; ++seed) {
        Simulation simulation(types, seed, seen);
        simulation.Run(40);
        const bool settled = simulation.Settle();
        simulation.Run(10);
        const bool cleared = simulation.ClearInTheMiddle();
        if (!settled || !cleared) {
            Log::Error(LogCategory{"NetTest"}, "Seed {Seed} failed", seed);
        }

        REQUIRE((settled && cleared));
    }

    // 다루려는 일이 실제로 일어났다.
    CHECK((seen.lost > 100 && seen.waiting > 100 && seen.held > 20 && seen.failed > 100));
    CHECK((seen.final > 20 && seen.released > 100 && seen.killed > 20 && seen.undone > 20));
}

} // namespace net_place_random_tests_file
} // namespace rocks::net::test
