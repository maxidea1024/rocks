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
constexpr usize MaxLivePieces = 8;

struct Seen {
    uint32 lost = 0;
    uint32 waiting = 0;
    uint32 held = 0;
    uint32 failed = 0;
    uint32 final = 0;
    uint32 released = 0;
    uint32 killed = 0;
    uint32 undone = 0; // 이쪽 게임이 붙인 것을 되돌렸다
    // 조각이다.
    uint32 started = 0;
    uint32 dropped = 0;
    uint32 stuck = 0;
    uint32 gone = 0;
    uint32 ridden = 0; // 객체가 조각에 붙었다
    uint32 early = 0;  // 자리를 모르는 채 먼저 시작했다
};

class Simulation {
public:
    // withPieces면 실행 중에 더한 component도 붙이고 옮기고 뺀다. interferes가 아니면 이쪽 게임이
    // 개입하지 않고, 멈춘 뒤 값을 다시 보내지 않아도 모두 제자리여야 한다.
    Simulation(ReplicationTypes& types, uint64 seed, Seen& seen, bool withPieces,
               bool interferes) noexcept
        : random_(seed), seen_(seen), rig_(types, nullptr, {.maxObjects = MaxSlots}),
          withPieces_(withPieces), interferes_(interferes) {
        rig_.onEvent = PlaceRig::Hook::CreateLambda(
            [this](const PlaceEvent& event) noexcept { OnEvent(event); });
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps && healthy_; ++step) {
            for (uint32 count = 1 + random_.NextUInt32Below(3); count != 0; --count) {
                if (withPieces_ && Chance(50)) {
                    ChangePiece();
                } else {
                    Change();
                }
            }

            // 한번 실패하면 이어진다. 그동안 온 새 객체가 한꺼번에 생겨 서로를 기다린다.
            busySteps_ = busySteps_ != 0 ? busySteps_ - 1 : (Chance(10) ? 1 + Below(6) : 0);
            rig_.client.host.spawnError = busySteps_ != 0 ? ErrorCode::Busy : ErrorCode::None;
            rig_.placeFails = Chance(10);
            Send();

            if (interferes_) {
                Interfere();
            }

            if (interferes_ && withPieces_) {
                InterfereWithPieces();
            }

            // 가끔 오래 멈춘다. 떼어 낼 객체가 부모를 포기하는 시간을 넘긴다.
            seen_.waiting += rig_.Apply(Chance(10) ? PlaceRig::LimitMs : 100) != 0 ? 1 : 0;
            Check();
            rig_.trace.Clear();
        }
    }

    bool Settle() noexcept {
        Learn(0);
        rig_.client.host.spawnError = ErrorCode::None;
        rig_.placeFails = false;
        // 이쪽 게임이 옮긴 것은 다음에 받을 때 맞춰진다.
        for (usize index = 0; interferes_ && index < liveCount_; ++index) {
            PlaceSpot spot = rig_.Server(live_[index]);
            ++spot.value;
            rig_.MoveTo(live_[index], spot);
        }

        for (usize index = 0; interferes_ && index < pieceCount_; ++index) {
            PlaceSpot spot = rig_.ServerPiece(pieces_[index]);
            ++spot.value;
            rig_.MovePiece(pieces_[index], spot);
        }

        rig_.Settle();
        (void)rig_.Apply();
        Expect(rig_.Apply(2 * PlaceRig::LimitMs) == 0, "Objects still wait");
        for (usize index = 0; index < liveCount_; ++index) {
            Expect(rig_.IsPlaced(live_[index]), "An object is not where the server has it");
        }

        for (usize index = 0; index < pieceCount_; ++index) {
            Expect(rig_.IsPiecePlaced(pieces_[index]), "A piece is not where the server has it");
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
    // 보낸 패킷이다. 받았는지를 서버는 나중에, 보낸 순서로 안다.
    struct Flight {
        TestPacket packet;
        bool arrived = false;
    };

    static constexpr uint32 MaxFlights = 4;

    // 앞의 것을 잃은 줄 모르는 동안 다음 것을 보낸다. 그래서 붙을 객체보다 붙는 값이 먼저 온다.
    void Send() noexcept {
        Flight& flight = flights_[(firstFlight_ + flightCount_++) % MaxFlights];
        rig_.Write(flight.packet);
        flight.arrived = !Chance(30);
        if (flight.arrived && flight.packet.bytes != 0) {
            Expect(ReadPacket(rig_.client, flight.packet.Body()) == ErrorCode::None,
                   "A good frame was rejected");
        }

        seen_.lost += flight.arrived ? 0 : 1;
        Learn(Below(MaxFlights));
    }

    // left개만 남기고 결과를 알린다.
    void Learn(usize left) noexcept {
        while (flightCount_ > left) {
            const Flight& flight = flights_[firstFlight_];
            if (flight.packet.bytes != 0) {
                Resolve(rig_.server, rig_.connection, flight.packet, flight.arrived);
            }

            firstFlight_ = (firstFlight_ + 1) % MaxFlights;
            --flightCount_;
        }
    }

    uint32 Below(uint32 bound) noexcept {
        return random_.NextUInt32Below(bound);
    }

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

    PlaceSpot SpotOnServer(PlaceNode node) const noexcept {
        return node.piece != 0 ? rig_.ServerPiece(node.piece) : rig_.Server(node.label);
    }

    // node가 붙을 곳이다. 객체의 루트나 조각이고, 붙지 않을 수도 있다.
    PlaceSpot PickSpot(PlaceNode node) noexcept {
        PlaceSpot spot{.value = ++lastValue_};
        const auto count = static_cast<uint32>(liveCount_ + pieceCount_);
        if (count == 0 || Chance(25)) {
            return spot;
        }

        const uint32 pick = random_.NextUInt32Below(count);
        const PlaceNode target = pick < liveCount_ ? PlaceNode{.label = live_[pick]}
                                                   : rig_.NodeOf(pieces_[pick - liveCount_]);
        // 객체의 루트는 자기 조각에 붙지 않는다.
        if (node.piece == 0 && target.label == node.label) {
            return spot;
        }

        for (PlaceNode at = target; at.label != 0;) {
            if (at == node) {
                return spot; // 서버에는 고리가 없다
            }

            const PlaceSpot above = SpotOnServer(at);
            at = PlaceNode{.label = above.parent, .piece = above.piece};
        }

        spot.parent = target.label;
        spot.piece = target.piece;
        seen_.ridden += node.label != 0 && node.piece == 0 && target.piece != 0 ? 1 : 0;
        return spot;
    }

    // 없앨 조각이나 객체에 붙은 것을 서버가 먼저 뗀다. piece가 0이면 label의 모든 것이다.
    void Clear(uint32 label, uint32 piece) noexcept {
        const auto uses = [label, piece](const PlaceSpot& spot) noexcept {
            return spot.parent == label && (piece == 0 || spot.piece == piece);
        };
        for (usize index = 0; index < liveCount_; ++index) {
            if (uses(rig_.Server(live_[index]))) {
                rig_.MoveTo(live_[index], {.value = ++lastValue_});
            }
        }

        for (usize index = 0; index < pieceCount_; ++index) {
            if (uses(rig_.ServerPiece(pieces_[index]))) {
                rig_.MovePiece(pieces_[index], {.value = ++lastValue_});
            }
        }
    }

    void RemovePieceAt(usize index) noexcept {
        const PlaceNode node = rig_.NodeOf(pieces_[index]);
        pieces_[index] = pieces_[--pieceCount_];
        Clear(node.label, node.piece);
        rig_.RemovePiece(node.piece);
    }

    void ChangePiece() noexcept {
        const uint32 kind = random_.NextUInt32Below(100);
        if (liveCount_ != 0 && (pieceCount_ == 0 || (kind < 30 && pieceCount_ < MaxLivePieces))) {
            const uint32 owner = live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
            // 인자의 평가 순서에 기대지 않는다. 같은 seed는 어디서나 같다.
            const PlaceSpot spot = PickSpot({});
            pieces_[pieceCount_++] = rig_.AddPiece(owner, spot, Chance(50));
        } else if (pieceCount_ != 0) {
            const usize index = random_.NextUInt32Below(static_cast<uint32>(pieceCount_));
            const uint32 piece = pieces_[index];
            if (kind < 80) {
                rig_.MovePiece(piece, PickSpot(rig_.NodeOf(piece)));
            } else if (kind < 90 && liveCount_ != 0) {
                const uint32 rider =
                    live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
                rig_.MoveTo(rider, PickSpot(PlaceNode{.label = rider}));
            } else {
                RemovePieceAt(index);
            }
        }
    }

    void InterfereWithPieces() noexcept {
        if (pieceCount_ == 0 || !Chance(25)) {
            return;
        }

        const usize index = random_.NextUInt32Below(static_cast<uint32>(pieceCount_));
        const uint32 piece = pieces_[index];
        const uint32 owner = rig_.NodeOf(piece).label;
        if (!rig_.IsPieceLive(piece) || !rig_.IsPieceStarted(piece)) {
            return;
        }

        const uint32 other = live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
        if (Chance(25)) {
            rig_.KillPiece(piece);
            RemovePieceAt(index);
        } else if (rig_.IsLive(other) && rig_.IsFinished(other)) {
            // 객체를 조각에 붙이거나 조각을 객체에 붙인다.
            const bool attached =
                Chance(50) && other != owner
                    ? rig_.AttachLocallyTo(other, {.parent = owner, .piece = piece})
                    : rig_.AttachPieceLocally(piece, {.parent = other});
            if (attached && Chance(50)) {
                rig_.client.replication.RequestPlace(rig_.IdOf(other));
                rig_.client.replication.RequestPlaceParts(rig_.IdOf(owner));
            }
        }
    }

    // 붙지 않는 것이면 0이다.
    uint32 PickParent(uint32 child) noexcept {
        if (liveCount_ == 0 || Chance(30)) {
            return 0;
        }

        const uint32 parent = live_[random_.NextUInt32Below(static_cast<uint32>(liveCount_))];
        for (PlaceNode at{.label = parent}; at.label != 0;) {
            if (at == PlaceNode{.label = child}) {
                return 0; // 서버에는 고리가 없다
            }

            const PlaceSpot above = SpotOnServer(at);
            at = PlaceNode{.label = above.parent, .piece = above.piece};
        }

        return parent;
    }

    // 서버가 더 복제하지 않는 부모에는 붙일 수 없다.
    void Leave(usize index) noexcept {
        const uint32 label = live_[index];
        live_[index] = live_[--liveCount_];
        for (usize piece = pieceCount_; piece != 0; --piece) {
            if (rig_.NodeOf(pieces_[piece - 1]).label == label) {
                pieces_[piece - 1] = pieces_[--pieceCount_]; // 객체와 함께 끝난다
            }
        }

        if (withPieces_) {
            Clear(label, 0);
            return;
        }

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
                const uint32 made = rig_.Add(PickParent(0), ++lastValue_);
                live_[liveCount_++] = made;
                if (withPieces_ && Chance(60)) {
                    rig_.MoveTo(made, PickSpot(PlaceNode{.label = made}));
                }
            }

            return;
        }

        const usize index = random_.NextUInt32Below(static_cast<uint32>(liveCount_));
        const uint32 label = live_[index];
        if (kind < 80) {
            if (withPieces_ && Chance(50)) {
                rig_.MoveTo(label, PickSpot(PlaceNode{.label = label}));
                return;
            }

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
        seen_.started += event.name == "start" ? 1 : 0;
        seen_.dropped += event.name == "drop" ? 1 : 0;
        seen_.stuck += event.name == "stuck" ? 1 : 0;
        seen_.gone += event.name == "gone" ? 1 : 0;
        seen_.early += event.name == "finish" && !rig_.CanPlace(event.label) ? 1 : 0;
        if (event.name == "start" || event.name == "move") {
            // 조각은 받은 자리에서 시작한다. 서버의 값은 0이 아니다.
            const PlaceSpot spot = rig_.LocalPiece(event.label);
            Expect(spot.value != 0, "A piece started before it was placed");
            Expect(spot.parent == 0 || (rig_.IsLive(spot.parent) && rig_.IsFinished(spot.parent)),
                   "A piece joined a parent that is not there");
            Expect(spot.piece == 0 ||
                       (rig_.IsPieceLive(spot.piece) && rig_.IsPieceStarted(spot.piece)),
                   "A piece joined a piece that is not there");
        }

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
    bool withPieces_ = false;
    bool interferes_ = false;
    uint32 busySteps_ = 0;
    Flight flights_[MaxFlights];
    usize firstFlight_ = 0;
    usize flightCount_ = 0;
    uint32 pieces_[MaxLivePieces]{};
    usize pieceCount_ = 0;
    bool healthy_ = true;
};

TEST(NetPlace_RandomTreesSettleLikeTheServer) {
    ReplicationTypes types;
    Seen seen;
    for (uint64 seed = 1; seed <= 150; ++seed) {
        Simulation simulation(types, seed, seen, false, true);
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

TEST(NetPartPlace_RandomPiecesSettleLikeTheServer) {
    ReplicationTypes types;
    Seen seen;
    for (uint64 seed = 1; seed <= 200; ++seed) {
        Simulation simulation(types, seed, seen, true, true);
        simulation.Run(40);
        const bool settled = simulation.Settle();
        simulation.Run(10);
        const bool cleared = simulation.ClearInTheMiddle();
        if (!settled || !cleared) {
            Log::Error(LogCategory{"NetTest"}, "Seed {Seed} failed", seed);
        }

        REQUIRE((settled && cleared));
    }

    CHECK((seen.started > 100 && seen.dropped > 20 && seen.stuck > 50 && seen.gone > 50));
    CHECK((seen.ridden > 100 && seen.final > 10 && seen.killed > 20));
}

// 받은 값만으로 제자리에 간다. 값을 다시 보내 맞추면 잘못 놓인 것이 가려진다.
TEST(NetPartPlace_RandomPiecesSettleWithoutNewValues) {
    ReplicationTypes types;
    Seen seen;
    for (const bool withPieces : {false, true}) {
        for (uint64 seed = 1; seed <= 200; ++seed) {
            Simulation simulation(types, seed, seen, withPieces, false);
            simulation.Run(40);
            const bool settled = simulation.Settle();
            if (!settled) {
                Log::Error(LogCategory{"NetTest"}, "Seed {Seed} failed", seed);
            }

            REQUIRE(settled);
        }
    }

    CHECK((seen.started > 100 && seen.ridden > 100 && seen.held > 20 && seen.early > 0));
}

} // namespace net_place_random_tests_file
} // namespace rocks::net::test
