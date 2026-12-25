#include "NetPlaceTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <NetBase/NetMemory.h>

// 실행 중에 더한 component의 자리를 맞추는 시험이다(Docs/Design/GameNetworking 6.35·6.36절).
// PlaceRig의 "조각"이 그런 component다. 떼어 내는 것은 NetReplicationPartPlaceReleaseTests가 본다.
namespace rocks::net::test {
namespace net_replication_part_place_tests_file {

using namespace reflection_fixture;

void AddPlaced(PlaceRig& rig, uint32 count) noexcept {
    for (uint32 made = 0; made < count; ++made) {
        (void)rig.Add(0, static_cast<int32>(10 + made));
    }

    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Apply() == 0);
    rig.trace.Clear();
}

// 제자리에서 시작한 조각이다.
uint32 AddPlacedPiece(PlaceRig& rig, uint32 owner, const PlaceSpot& spot) noexcept {
    const uint32 piece = rig.AddPiece(owner, spot);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 0 && rig.IsPiecePlaced(piece)));
    rig.trace.Clear();
    return piece;
}

uint32 AddDiscarded(PlaceRig& rig) noexcept {
    rig.client.host.spawnError = ErrorCode::InvalidArgument;
    const uint32 label = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.client.host.spawnError = ErrorCode::None;
    CHECK((!rig.IsLive(label) && rig.Apply() == 0));
    return label;
}

// 자리로 옮긴 뒤에 시작하고, 시작하는 동안 바뀌었을 수 있으므로 한 번 더 맞춘다.
TEST(NetPartPlace_NewPiecesMoveBeforeTheyStart) {
    ReplicationTypes types;
    for (const bool ownType : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 piece = rig.AddPiece(1, {.parent = 2, .value = 5}, ownType);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("move:1 start:1 move:1 "));
        CHECK((rig.IsPiecePlaced(piece) && rig.Apply() == 0 && rig.Traced("")));
        const auto type =
            rig.client.registry.AcquireType(rig.client.host.access, rig.PieceObject(piece));
        CHECK((type && type.Value().Id() == (ownType ? TypeIdOf<ReplicatedLinksChild>()
                                                     : TypeIdOf<ReplicatedLinks>())));

        // 새 객체와 함께 온 것은 그 객체가 자리를 잡은 뒤다.
        const uint32 owner = rig.Add(0, 3);
        const uint32 own = rig.AddPiece(owner, {.parent = owner, .value = 4}, ownType);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("finish:3 place:3 move:2 start:2 move:2 "));
        CHECK((rig.IsPiecePlaced(own) && rig.Apply() == 0));

        // 부분 2에도, 아무 데도 붙지 않을 수도 있다.
        rig.MovePiece(own, {.parent = 1, .value = 6}, true);
        rig.MovePiece(piece, {.value = 7});
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Count("move:1") == 1 && rig.Count("move:2") == 1));
        CHECK((rig.IsPiecePlaced(own) && rig.IsPiecePlaced(piece) && rig.Apply() == 0));
    }
}

// 붙을 곳이 오지 않았으면 시작하지 않는다. 그 객체의 다른 값은 기다리지 않는다.
TEST(NetPartPlace_NewPiecesWaitForTheirParent) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 parent = rig.Add(0, 3);
    TestPacket lost;
    rig.Write(lost);
    const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 5});
    rig.SetSpeed(1, 7);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 1 && rig.Traced("") && !rig.IsPieceStarted(piece)));
    CHECK(rig.client.Get<PlaceRig::Writer>(rig.IdOf(1))->speed == 7);
    CHECK(!rig.client.replication.IsPlacePending(rig.IdOf(1)));
    // 메모리를 기다리는 것이 아니다.
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 1.0);
    CHECK(rig.client.stats.Total(StatReplApplyRetry) == 0);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("finish:2 place:2 move:1 start:1 move:1 "));
    CHECK((rig.IsPiecePlaced(piece) && rig.Apply() == 0));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
}

// 한 객체의 조각끼리 붙으면 위의 것이 먼저 시작한다. 더한 순서와 무관하다.
TEST(NetPartPlace_PiecesStartFromTheTop) {
    ReplicationTypes types;
    for (const bool bottomFirst : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        const uint32 parent = rig.Add(0, 3);
        TestPacket lost;
        rig.Write(lost);
        const uint32 first = rig.AddPiece(1, {.parent = parent, .value = 5});
        const uint32 second = rig.AddPiece(1, {.parent = 1, .value = 6, .piece = first});
        if (bottomFirst) {
            rig.MovePiece(second, {.parent = parent, .value = 6});
            rig.MovePiece(first, {.parent = 1, .value = 5, .piece = second});
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == 1 && rig.Traced("")));
        rig.Lose(lost);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(bottomFirst ? "finish:2 place:2 move:2 start:2 move:1 move:2 start:1 "
                                       "move:1 move:2 "
                                     : "finish:2 place:2 move:1 start:1 move:1 move:2 start:2 "
                                       "move:1 move:2 "));
        CHECK((rig.IsPiecePlaced(first) && rig.IsPiecePlaced(second) && rig.Apply() == 0));
    }
}

// 있던 조각이 아직 없는 객체로 옮겨 가면 옛 부모를 따라가지 않는다. 한 번만 뗀다.
TEST(NetPartPlace_MovedPiecesLeaveTheOldParent) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 2, .value = 5});
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 next = rig.Add(0, 1);
    rig.MovePiece(piece, {.parent = next, .value = 6});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("drop:1 "));
    CHECK((rig.LocalPiece(piece) == PlaceSpot{.value = 5}));
    CHECK((rig.Apply() == 2 && rig.Traced("")));
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK((rig.Traced("finish:3 place:3 move:1 ") && rig.IsPiecePlaced(piece)));
}

// 같은 묶음에서 먼저 막혔다가 풀린 조각에 새 객체가 붙는다. 조각이 옮겨진 뒤의 자리에 붙는다.
TEST(NetPartPlace_ObjectsJoinMovedPieces) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 2, .value = 5});
    const uint32 next = rig.Add(0, 1);
    rig.MovePiece(piece, {.parent = next, .value = 6});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = 1, .value = 7, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("finish:3 place:3 move:1 finish:4 place:4 "));
    CHECK((rig.IsPlaced(rider) && rig.IsPiecePlaced(piece) && rig.Apply() == 0));
    CHECK(!rig.client.replication.WantsPartPlaces(rig.IdOf(1)));

    // 있던 객체와 다른 객체의 새 조각도 같다.
    rig.MovePiece(piece, {.parent = 2, .value = 8});
    rig.MoveTo(rider, {.parent = 1, .value = 9, .piece = piece});
    const uint32 late = rig.AddPiece(2, {.parent = 1, .value = 3, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.IsPlaced(rider) && rig.IsPiecePlaced(late) && rig.IsPiecePlaced(piece)));
    CHECK((rig.Count("move:1") == 1 && rig.Count("place:4") == 1 && rig.Apply() == 0));
}

// 대기열에서 붙을 새 객체나 조각이 앞이어도, 조각이 옮겨 갈 새 객체가 먼저 시작하고 조각이 옮겨진
// 뒤에 시작한다.
TEST(NetPartPlace_RidersWaitForPiecesThatCanMove) {
    ReplicationTypes types;
    for (const bool pieceRides : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 2, .value = 5});
        const uint32 rider = pieceRides ? 0 : rig.Add();
        const uint32 late =
            pieceRides ? rig.AddPiece(2, {.parent = 1, .value = 7, .piece = piece}) : 0;
        const uint32 next = rig.Add(0, 1);
        rig.MovePiece(piece, {.parent = next, .value = 6});
        if (!pieceRides) {
            rig.MoveTo(rider, {.parent = 1, .value = 7, .piece = piece});
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(pieceRides ? "move:2 finish:3 place:3 move:1 start:2 move:2 "
                                    : "finish:4 place:4 move:1 finish:3 place:3 "));
        CHECK((rig.IsPiecePlaced(piece) && rig.IsPlaced(next) && rig.Apply() == 0));
        CHECK((pieceRides ? rig.IsPiecePlaced(late) : rig.IsPlaced(rider)));
    }
}

// 옮기지 못한 조각을 끝없이 먼저 옮겨 보지 않는다. 거기에 붙는 것은 기다리지 않는다.
TEST(NetPartPlace_BlockedPiecesDoNotBlockTheirRiders) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 missing = AddDiscarded(rig);
    const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 2, .value = 5});
    rig.MovePiece(piece, {.parent = missing, .value = 6});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = 1, .value = 7, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("finish:4 place:4 drop:1 "));
    CHECK((rig.IsPlaced(rider) && rig.Apply() == 1));
}

// 막힌 조각이 기다리는 새 객체가 다른 막힌 조각의 승객이면 그 객체가 먼저다. 그러면 처음 조각이
// 옮겨지고, 거기에 붙을 것은 제자리에서 시작한다.
TEST(NetPartPlace_RidersWaitForWhatBlocksTheirPiece) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 missing = AddDiscarded(rig);
    const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 1, .value = 5});
    const uint32 stuck = AddPlacedPiece(rig, 2, {.parent = 2, .value = 6});
    const uint32 rider = rig.Add();
    const uint32 next = rig.Add();
    rig.MovePiece(piece, {.parent = next, .value = 7});
    rig.MovePiece(stuck, {.parent = missing, .value = 8});
    rig.MoveTo(rider, {.parent = 1, .value = 9, .piece = piece});
    rig.MoveTo(next, {.parent = 2, .value = 10, .piece = stuck});
    bool startedInPlace = false;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
        startedInPlace = startedInPlace || (event.Is("finish", rider) && rig.IsPiecePlaced(piece));
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((startedInPlace && rig.IsPlaced(rider) && rig.IsPlaced(next)));
    CHECK((rig.IsPiecePlaced(piece) && rig.Apply() == 1));
}

// 앞의 승객을 보내는 것이 뒤의 답을 바꾸지 않는다. 대기열의 순서와 무관하게, 옮겨질 조각의 승객은
// 제자리에서 시작한다.
TEST(NetPartPlace_RidersWaitWhateverTheOrder) {
    ReplicationTypes types;
    for (const bool blockerFirst : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 missing = AddDiscarded(rig);
        const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 1, .value = 5});
        const uint32 stuck = AddPlacedPiece(rig, 2, {.parent = 2, .value = 6});
        const uint32 first = rig.Add();
        const uint32 second = rig.Add();
        const uint32 next = blockerFirst ? first : second; // stuck의 승객이고 piece가 기다린다
        const uint32 rider = blockerFirst ? second : first;
        rig.MovePiece(piece, {.parent = next, .value = 7});
        rig.MovePiece(stuck, {.parent = missing, .value = 8});
        rig.MoveTo(rider, {.parent = 1, .value = 9, .piece = piece});
        rig.MoveTo(next, {.parent = 2, .value = 10, .piece = stuck});
        uint32 early = 0;
        rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
            early += event.Is("finish", rider) && !rig.IsPiecePlaced(piece) ? 1 : 0;
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((early == 0 && rig.IsPlaced(rider) && rig.IsPlaced(next)));
        CHECK((rig.IsPiecePlaced(piece) && rig.Apply() == 1));
    }
}

// 붙을 곳 위에 막힌 조각이 둘이다. 가까운 것은 끝내 옮겨지지 않아도, 더 위의 것이 곧 옮겨지면
// 기다린다.
TEST(NetPartPlace_RidersWaitForEveryPieceAbove) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    const uint32 missing = AddDiscarded(rig);
    const uint32 upper = AddPlacedPiece(rig, 2, {.parent = 2, .value = 5});
    const uint32 lower = AddPlacedPiece(rig, 1, {.parent = 2, .value = 6, .piece = upper});
    const uint32 stuck = AddPlacedPiece(rig, 3, {.parent = 3, .value = 7});
    const uint32 rider = rig.Add();
    const uint32 next = rig.Add();
    rig.MovePiece(lower, {.parent = missing, .value = 8});
    rig.MovePiece(stuck, {.parent = missing, .value = 9});
    rig.MovePiece(upper, {.parent = next, .value = 10});
    rig.MoveTo(rider, {.parent = 1, .value = 11, .piece = lower});
    rig.MoveTo(next, {.parent = 3, .value = 12, .piece = stuck});
    uint32 early = 0;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
        early += event.Is("finish", rider) && !rig.IsPiecePlaced(upper) ? 1 : 0;
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((early == 0 && rig.IsPlaced(rider) && rig.IsPlaced(next)));
    CHECK((rig.IsPiecePlaced(upper) && rig.Apply() == 2)); // lower와 stuck은 계속 기다린다
}

// 두 새 객체가 막힌 조각을 거쳐 서로를 기다린다: 조각마다 상대의 승객인 새 객체의 새 조각에 붙는다.
// 하나만 옛 자리에서 시작한다.
TEST(NetPartPlace_RidersOfPiecesWaitingForEachOtherStart) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    const uint32 left = AddPlacedPiece(rig, 1, {.parent = 3, .value = 5});
    const uint32 right = AddPlacedPiece(rig, 2, {.parent = 3, .value = 6});
    const uint32 one = rig.Add();
    const uint32 two = rig.Add();
    const uint32 onePiece = rig.AddPiece(one, {.parent = 3, .value = 7});
    const uint32 twoPiece = rig.AddPiece(two, {.parent = 3, .value = 8});
    rig.MovePiece(left, {.parent = one, .value = 9, .piece = onePiece});
    rig.MovePiece(right, {.parent = two, .value = 10, .piece = twoPiece});
    rig.MoveTo(one, {.parent = 2, .value = 11, .piece = right});
    rig.MoveTo(two, {.parent = 1, .value = 12, .piece = left});
    uint32 early = 0;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
        early += event.Is("finish", one) && !rig.IsPiecePlaced(right) ? 1 : 0;
        early += event.Is("finish", two) && !rig.IsPiecePlaced(left) ? 1 : 0;
    });
    LogCounter logs(types.allocator);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0 && early == 1));
    CHECK((rig.IsPlaced(one) && rig.IsPlaced(two)));
    for (const uint32 piece : {left, right, onePiece, twoPiece}) {
        CHECK(rig.IsPiecePlaced(piece));
    }

    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 한꺼번에 온 것이 많아도 묻는 횟수는 수에 비례한다. 제곱이면 접속할 때 멈춘다.
TEST(NetPartPlace_QuestionsGrowWithTheObjects) {
    ReplicationTypes types;
    enum class Shape : uint8 {
        Cycles, // 서로를 기다리는 새 객체 둘씩
        Riders, // 막힌 조각 하나의 승객들
    };
    for (const Shape shape : {Shape::Cycles, Shape::Riders}) {
        uint32 asked[2]{};
        usize run = 0;
        for (const uint32 count : {8u, 32u}) {
            PlaceRig rig(types);
            AddPlaced(rig, 1);
            const uint32 missing = AddDiscarded(rig);
            const uint32 stuck = AddPlacedPiece(rig, 1, {.parent = 1, .value = 5});
            rig.client.host.spawnError = ErrorCode::Busy; // 모두 온 뒤에 함께 만든다
            const uint32 firstLabel = missing + 1;
            if (shape == Shape::Riders) {
                rig.MovePiece(stuck, {.parent = missing, .value = 6});
            }

            for (uint32 made = 0; made < count; ++made) {
                const uint32 rider = rig.Add();
                if (shape == Shape::Riders) {
                    rig.MoveTo(rider, {.parent = 1, .value = 7, .piece = stuck});
                    continue;
                }

                const uint32 owner = rig.Add();
                const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 8});
                rig.MoveTo(rider, {.parent = owner, .value = 9, .piece = piece});
                rig.Move(owner, rider, 10);
            }

            rig.Settle();
            rig.client.host.spawnError = ErrorCode::None;
            rig.asked = 0;
            rig.askedParts = 0;
            LogCounter logs(types.allocator);
            CHECK(rig.Apply() == (shape == Shape::Riders ? 1u : 0u));
            asked[run++] = rig.asked + rig.askedParts;
            const uint32 objects = shape == Shape::Riders ? count : 2 * count;
            for (uint32 label = firstLabel; label < firstLabel + objects; ++label) {
                CHECK(rig.IsPlaced(label));
            }

            CHECK((logs.warnings == (shape == Shape::Cycles ? count : 0u) && logs.errors == 0));
        }

        CHECK((asked[0] != 0 && asked[1] < 6 * asked[0]));
    }
}

// 막힌 조각을 거쳐 서로를 기다리는 것도 짝마다 한 번에 푼다. 짝마다 하나만 옛 자리에서 시작한다.
TEST(NetPartPlace_QuestionsGrowWithTheBlockedPieces) {
    ReplicationTypes types;
    uint32 asked[2]{};
    usize run = 0;
    for (const uint32 count : {4u, 16u}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        struct Pair {
            uint32 left = 0; // 조각이고 다른 둘은 새 객체다
            uint32 right = 0;
            uint32 one = 0;
            uint32 two = 0;
        };
        Array<Pair> pairs(types.allocator);
        for (uint32 made = 0; made < count; ++made) {
            const uint32 leftOwner = rig.Add();
            const uint32 rightOwner = rig.Add();
            CHECK(pairs.TryPushBack(
                Pair{.left = rig.AddPiece(leftOwner, {.parent = 1, .value = 5}),
                     .right = rig.AddPiece(rightOwner, {.parent = 1, .value = 6})}));
        }

        rig.Settle();
        CHECK(rig.Apply() == 0);
        rig.client.host.spawnError = ErrorCode::Busy; // 모두 온 뒤에 함께 만든다
        for (Pair& pair : pairs) {
            pair.one = rig.Add();
            pair.two = rig.Add();
            const uint32 onePiece = rig.AddPiece(pair.one, {.parent = 1, .value = 7});
            const uint32 twoPiece = rig.AddPiece(pair.two, {.parent = 1, .value = 8});
            const uint32 rightOwner = rig.NodeOf(pair.right).label;
            const uint32 leftOwner = rig.NodeOf(pair.left).label;
            rig.MovePiece(pair.left, {.parent = pair.one, .value = 9, .piece = onePiece});
            rig.MovePiece(pair.right, {.parent = pair.two, .value = 10, .piece = twoPiece});
            rig.MoveTo(pair.one, {.parent = rightOwner, .value = 11, .piece = pair.right});
            rig.MoveTo(pair.two, {.parent = leftOwner, .value = 12, .piece = pair.left});
        }

        rig.Settle();
        rig.client.host.spawnError = ErrorCode::None;
        uint32 early = 0;
        rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
            for (const Pair& pair : pairs) {
                early += event.Is("finish", pair.one) && !rig.IsPiecePlaced(pair.right) ? 1 : 0;
                early += event.Is("finish", pair.two) && !rig.IsPiecePlaced(pair.left) ? 1 : 0;
            }
        });
        rig.asked = 0;
        rig.askedParts = 0;
        CHECK((rig.Apply() == 0 && early == count));
        asked[run++] = rig.asked + rig.askedParts;
        for (const Pair& pair : pairs) {
            CHECK((rig.IsPlaced(pair.one) && rig.IsPlaced(pair.two)));
            CHECK((rig.IsPiecePlaced(pair.left) && rig.IsPiecePlaced(pair.right)));
        }
    }

    CHECK((asked[0] != 0 && asked[1] < 6 * asked[0]));
}

// 이쪽 게임이 거꾸로 붙인 것이 막으면 그것을 받은 대로 되돌리고 옮긴다.
TEST(NetPartPlace_LocalAttachmentsYieldToReceivedOnes) {
    ReplicationTypes types;
    {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
        REQUIRE(rig.AttachLocallyTo(2, {.parent = 1, .piece = piece}));
        rig.MovePiece(piece, {.parent = 2, .value = 5});
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("place:2 move:1 "));
        CHECK((rig.IsPlaced(2) && rig.IsPiecePlaced(piece) && rig.Apply() == 0));
    }

    // 막는 것이 다른 객체의 조각이다.
    {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 first = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
        const uint32 second = AddPlacedPiece(rig, 2, {.parent = 2, .value = 4});
        REQUIRE(rig.AttachPieceLocally(second, {.parent = 1, .piece = first}));
        rig.MovePiece(first, {.parent = 2, .value = 5, .piece = second});
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("move:2 place:2 move:1 "));
        CHECK((rig.IsPiecePlaced(first) && rig.IsPiecePlaced(second) && rig.Apply() == 0));
    }

    // 같은 객체의 다른 조각이 오지 않을 것을 기다려도 고리는 푼다.
    {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 missing = AddDiscarded(rig);
        const uint32 stuck = AddPlacedPiece(rig, 1, {.parent = 1, .value = 1});
        const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 1, .value = 2});
        REQUIRE(rig.AttachLocallyTo(2, {.parent = 1, .piece = piece}));
        rig.MovePiece(stuck, {.parent = missing, .value = 5});
        rig.MovePiece(piece, {.parent = 2, .value = 6});
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced("place:2 move:2 drop:1 "));
        CHECK((rig.IsPiecePlaced(piece) && rig.IsPlaced(2) && rig.Apply() == 1));
    }
}

// 한 객체의 두 조각이 저마다 고리에 막혔다. 하나는 잃은 레코드를 기다려야 하고, 다른 하나는 지금 풀
// 수 있다. 앞의 것이 뒤의 것을 가리지 않는다.
TEST(NetPartPlace_EveryCycleOfAnObjectIsOpened) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    const uint32 first = AddPlacedPiece(rig, 1, {.parent = 1, .value = 1});
    const uint32 second = AddPlacedPiece(rig, 1, {.parent = 1, .value = 2});
    rig.MoveTo(2, {.parent = 1, .value = 3, .piece = first});
    CHECK((rig.Exchange() == ErrorCode::None && rig.IsPlaced(2)));
    REQUIRE(rig.AttachLocallyTo(3, {.parent = 1, .piece = second}));
    rig.Move(2, 0, 4);
    TestPacket lost;
    rig.Write(lost);
    rig.MovePiece(first, {.parent = 2, .value = 5});
    rig.MovePiece(second, {.parent = 3, .value = 6});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.IsPlaced(3) && rig.IsPiecePlaced(second) && !rig.IsPiecePlaced(first)));
    CHECK(rig.Apply() == 1);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 0 && rig.IsPlaced(2) && rig.IsPiecePlaced(first)));
}

// 되돌릴 조각이 있는 객체의 다른 조각이 오지 않을 것을 기다리고 있어도 되돌린다.
TEST(NetPartPlace_WaitingPiecesDoNotHideMisplacedOnes) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 missing = AddDiscarded(rig);
    const uint32 first = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
    const uint32 second = AddPlacedPiece(rig, 2, {.parent = 2, .value = 4});
    const uint32 stuck = AddPlacedPiece(rig, 2, {.parent = 2, .value = 5});
    rig.MovePiece(stuck, {.parent = missing, .value = 6});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1));
    REQUIRE(rig.AttachPieceLocally(second, {.parent = 1, .piece = first}));
    rig.MovePiece(first, {.parent = 2, .value = 7, .piece = second});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1));
    CHECK((rig.IsPiecePlaced(first) && rig.IsPiecePlaced(second)));
}

// 한 객체 안에서 위아래가 바뀐다. 한 번에 맞춘다.
TEST(NetPartPlace_SwappedPiecesSettleAtOnce) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 top = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
    const uint32 bottom = AddPlacedPiece(rig, 1, {.parent = 1, .value = 4, .piece = top});
    rig.MovePiece(top, {.parent = 1, .value = 5, .piece = bottom});
    rig.MovePiece(bottom, {.parent = 1, .value = 6});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("move:2 move:1 "));
    CHECK((rig.IsPiecePlaced(top) && rig.IsPiecePlaced(bottom) && rig.Apply() == 0));
}

// 한쪽 레코드를 잃어 받은 값끼리 고리다. 남은 값이 올 때까지 떨어진 채 기다린다.
TEST(NetPartPlace_LostRecordsMayMakeCycles) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 second = AddPlacedPiece(rig, 2, {.parent = 2, .value = 4});
    const uint32 first = AddPlacedPiece(rig, 1, {.parent = 2, .value = 3, .piece = second});
    TestPacket lost;
    rig.MovePiece(first, {.parent = 1, .value = 5});
    rig.Write(lost);
    rig.MovePiece(second, {.parent = 1, .value = 6, .piece = first});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("drop:1 ") && rig.Apply() == 1 && rig.Traced("")));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 1.0);
    rig.Lose(lost);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 0 && rig.IsPiecePlaced(first) && rig.IsPiecePlaced(second)));
}

// 새 객체들이 서로의 조각을 거쳐 서로를 기다린다. 하나가 먼저 시작해 푼다.
TEST(NetPartPlace_NewObjectsMayWaitForEachOther) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 owner = rig.Add();
    const uint32 rider = rig.Add();
    const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 5});
    rig.MoveTo(rider, {.parent = owner, .value = 6, .piece = piece});
    rig.Move(owner, rider, 7);
    const uint32 follower = rig.Add(rider, 8); // 고리 밖이다. 먼저 시작하지 않는다
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.trace.View().StartsWith("finish:2 move:1 start:1 move:1 finish:3 place:3 "));
    CHECK((rig.IsPlaced(owner) && rig.IsPlaced(rider) && rig.IsPlaced(follower)));
    CHECK((rig.IsPiecePlaced(piece) && rig.Apply() == 0));
    CHECK((logs.warnings == 1 && logs.errors == 0));
}

// 고리에 붙으려는 것이 대기열의 앞에 있어도 고리 안의 것이 먼저 시작한다.
TEST(NetPartPlace_FollowersOfCyclesDoNotStartFirst) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 follower = rig.Add();
    const uint32 owner = rig.Add();
    const uint32 rider = rig.Add();
    const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 5});
    rig.MoveTo(rider, {.parent = owner, .value = 6, .piece = piece});
    rig.Move(owner, rider, 7);
    rig.Move(follower, rider, 8);
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.trace.View().StartsWith("finish:3 move:1 start:1 move:1 "));
    CHECK((rig.IsPlaced(owner) && rig.IsPlaced(rider) && rig.IsPlaced(follower)));
    CHECK((rig.Apply() == 0 && logs.warnings == 1 && logs.errors == 0));
}

// 시작해도 풀리지 않는 것은 시작하지 않는다. 기본 자리에 나타나 있기만 한다.
TEST(NetPartPlace_CyclesThatStartingCannotOpenWait) {
    ReplicationTypes types;
    enum class Case : uint8 {
        PieceWaits, // 고리를 잇는 조각이 오지 않은 것을 기다린다
        PieceOnRoot,
        Limb, // 기본 부분은 루트에 딸렸다
        OtherOwnerWaits,
    };
    for (const Case kind :
         {Case::PieceWaits, Case::PieceOnRoot, Case::Limb, Case::OtherOwnerWaits}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        const uint32 missing = AddDiscarded(rig);
        const uint32 owner = rig.Add();
        const uint32 rider = rig.Add();
        const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 5});
        uint32 other = 0;
        rig.Move(owner, rider, 7);
        rig.MoveTo(rider, {.parent = owner, .value = 6, .piece = piece});
        if (kind == Case::PieceWaits) {
            rig.MovePiece(piece, {.parent = missing, .value = 5});
        } else if (kind == Case::PieceOnRoot) {
            rig.MovePiece(piece, {.parent = owner, .value = 5});
        } else if (kind == Case::Limb) {
            rig.MoveTo(rider, {.parent = owner, .value = 6}, true);
        } else {
            // 조각끼리는 풀리지만 다른 객체의 루트가 오지 않은 것을 기다린다.
            other = rig.Add(missing, 8);
            const uint32 far = rig.AddPiece(other, {.parent = 1, .value = 9});
            rig.MovePiece(piece, {.parent = other, .value = 5, .piece = far});
        }

        LogCounter logs(types.allocator);
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == (other != 0 ? 3u : 2u) && rig.Traced("")));
        CHECK((!rig.IsFinished(owner) && !rig.IsFinished(rider) && !rig.IsPieceStarted(piece)));
        CHECK((logs.warnings == 0 && logs.errors == 0));

        rig.MovePiece(piece, {.parent = 1, .value = 10});
        rig.Move(owner, 0, 11);
        if (other != 0) {
            rig.Move(other, 0, 12);
        }

        CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
        CHECK((rig.IsPlaced(owner) && rig.IsPlaced(rider) && rig.IsPiecePlaced(piece)));
        CHECK(logs.warnings == 0);
    }
}

// 새 객체 둘이 서로의 새 조각에 붙는다. 조각은 모두 다른 데 있어 고리가 아니다.
TEST(NetPartPlace_CyclesThroughTwoOwnersOpen) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 first = rig.Add();
    const uint32 second = rig.Add();
    const uint32 near = rig.AddPiece(first, {.parent = 1, .value = 5});
    const uint32 far = rig.AddPiece(second, {.parent = 1, .value = 6});
    rig.MoveTo(first, {.parent = second, .value = 7, .piece = far});
    rig.MoveTo(second, {.parent = first, .value = 8, .piece = near});
    LogCounter logs(types.allocator);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((rig.IsPlaced(first) && rig.IsPlaced(second)));
    CHECK((rig.IsPiecePlaced(near) && rig.IsPiecePlaced(far)));
    CHECK((logs.warnings == 1 && logs.errors == 0));
}

// 고리 둘이 얽혀 하나만 먼저 시작해서는 풀리지 않는다. 이어서 다른 것도 먼저 시작한다.
TEST(NetPartPlace_TangledCyclesOpenOneByOne) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 3);
    const uint32 first = rig.Add();
    const uint32 second = rig.Add();
    const uint32 firstFree = rig.AddPiece(first, {.parent = 1, .value = 1});
    const uint32 secondFree = rig.AddPiece(second, {.parent = 1, .value = 2});
    const uint32 firstPiece =
        rig.AddPiece(first, {.parent = second, .value = 3, .piece = secondFree});
    const uint32 secondPiece =
        rig.AddPiece(second, {.parent = first, .value = 4, .piece = firstFree});
    const uint32 left = rig.AddPiece(2, {.parent = first, .value = 5, .piece = firstPiece});
    const uint32 right = rig.AddPiece(3, {.parent = second, .value = 6, .piece = secondPiece});
    rig.MoveTo(first, {.parent = 2, .value = 7, .piece = left});
    rig.MoveTo(second, {.parent = 3, .value = 8, .piece = right});
    LogCounter logs(types.allocator);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((rig.IsPlaced(first) && rig.IsPlaced(second)));
    for (const uint32 piece : {firstFree, secondFree, firstPiece, secondPiece, left, right}) {
        CHECK(rig.IsPiecePlaced(piece));
    }

    CHECK((logs.warnings == 2 && logs.errors == 0));
}

// 고리처럼 보여도 끝이 오지 않은 객체면 아무것도 먼저 시작하지 않는다.
TEST(NetPartPlace_WaitsThatEndElsewhereAreNotCycles) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 missing = AddDiscarded(rig);
    const uint32 waiting = rig.AddPiece(1, {.parent = missing, .value = 1});
    const uint32 rider = rig.Add();
    // 객체로 뭉쳐 보면 rider와 1이 서로를 기다린다.
    rig.MoveTo(rider, {.parent = 1, .value = 2, .piece = waiting});
    const uint32 other = rig.AddPiece(1, {.parent = rider, .value = 3});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 2 && rig.Traced("")));
    CHECK((!rig.IsFinished(rider) && !rig.IsPieceStarted(other)));
    rig.MovePiece(waiting, {.parent = 1, .value = 4});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 0 && rig.IsPlaced(rider) && rig.IsPiecePlaced(other)));
}

// 옮기는 동안 게임 코드가 다시 옮겨도 되풀이가 끝난다. 부탁하면 받은 자리로 맞춘다.
TEST(NetPartPlace_RequestsPlaceAgain) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 piece = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
    rig.onEvent = PlaceRig::Hook::CreateLambda([&rig](const PlaceEvent& event) noexcept {
        if (event.Is("move", 1)) {
            CHECK(rig.AttachPieceLocally(1, {.value = 99}));
        }
    });
    rig.MovePiece(piece, {.parent = 2, .value = 5});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Traced("move:1 ") && rig.Apply() == 0 && rig.Traced("")));
    CHECK((rig.LocalPiece(piece) == PlaceSpot{.value = 99}));
    rig.onEvent = {};

    NetClientReplication& client = rig.client.replication;
    CHECK(!client.WantsPartPlaces(rig.IdOf(1)));
    client.RequestPlaceParts(rig.IdOf(1));
    client.RequestPlaceParts(rig.IdOf(1));
    CHECK((client.WantsPartPlaces(rig.IdOf(1)) && !client.IsPlacePending(rig.IdOf(1))));
    CHECK((rig.Apply() == 0 && rig.Traced("move:1 ") && rig.IsPiecePlaced(piece)));
    CHECK(!client.WantsPartPlaces(rig.IdOf(1)));

    // 조각이 없거나, 모르거나, 이쪽 게임이 없앤 객체에는 할 일이 없다.
    client.RequestPlaceParts(rig.IdOf(2));
    client.RequestPlaceParts(NetObjectId{});
    client.RequestPlaceParts(NetObjectId(500, 3));
    CHECK((rig.Apply() == 0 && rig.Traced("")));
    rig.KillLocally(1);
    client.RequestPlaceParts(rig.IdOf(1));
    CHECK((rig.Apply() == 0 && rig.Traced("")));

    // 아직 끝내지 않은 객체도 그렇다. 끝낼 때 모두 옮긴다.
    const uint32 missing = AddDiscarded(rig);
    const uint32 waiting = rig.Add(missing, 1);
    const uint32 own = rig.AddPiece(waiting, {.parent = waiting, .value = 2});
    CHECK(rig.Exchange() == ErrorCode::None);
    client.RequestPlaceParts(rig.IdOf(waiting));
    CHECK((rig.Apply() == 1 && rig.Traced("") && !rig.IsPieceStarted(own)));
}

// 시작하지 못한 조각에 붙는 것은 그 객체의 루트에 붙는다.
TEST(NetPartPlace_LostPiecesLeaveTheRoot) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    rig.client.host.unstartableType = TypeIdOf<ReplicatedLinksChild>();
    const uint32 lost = rig.AddPiece(1, {.parent = 1, .value = 3}, true); // 부분 3, 자리는 4
    const uint32 piece = rig.AddPiece(1, {.parent = 1, .value = 4, .piece = lost});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = 1, .value = 5, .piece = lost});
    LogCounter logs(types.allocator);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((logs.errors == 1 && !rig.IsPieceLive(lost)));
    CHECK((rig.IsPieceStarted(piece) && rig.IsFinished(rider)));
    CHECK((rig.LocalPiece(piece) == PlaceSpot{.parent = 1, .value = 4}));
    CHECK((rig.Local(rider) == PlaceSpot{.parent = 1, .value = 5}));

    // 자리에는 참조가 둘이다. 어느 쪽을 잃었는지 필드로 묻는다.
    const NetClientReplication& client = rig.client.replication;
    const NetObjectId id = rig.IdOf(1);
    CHECK((client.IsPlacementPartLost(rig.IdOf(rider)) && !client.IsPlacementPartLost(id)));
    CHECK((client.IsPlacementPartLost(id, 4, rig.SelfField(lost)) &&
           !client.IsPlacementPartLost(id, 4, rig.ParentField(lost))));
    CHECK((client.IsPlacementPartLost(id, 6, rig.ParentField(piece)) &&
           !client.IsPlacementPartLost(id, 6, rig.SelfField(piece))));
    CHECK((client.IsPlacementPartLost(id, 6) && !client.IsPlacementPartLost(id, 6, Guid{1, 2}) &&
           !client.IsPlacementPartLost(id, 99)));

    // 잃은 조각을 서버가 또 옮겨도 할 일이 없다.
    rig.MovePiece(lost, {.parent = 1, .value = 8});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((rig.Count("move:1") == 1 && logs.errors == 1));
}

// 시작한 조각을 이쪽 게임이 없앴다.
TEST(NetPartPlace_KilledPiecesLeaveTheRoot) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 2);
    const uint32 killed = AddPlacedPiece(rig, 1, {.parent = 1, .value = 3});
    const uint32 piece = AddPlacedPiece(rig, 2, {.parent = 1, .value = 4, .piece = killed});
    rig.KillPiece(killed);
    CHECK((rig.LocalPiece(piece).parent == 0 && rig.Apply() == 0));
    rig.MovePiece(killed, {.parent = 2, .value = 5});
    rig.MovePiece(piece, {.parent = 1, .value = 6, .piece = killed});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((rig.Traced("move:2 ") && !rig.IsPieceLive(killed)));
    CHECK((rig.LocalPiece(piece) == PlaceSpot{.parent = 1, .value = 6}));
}

// 조각이나 그 자리를 만들지 못했다.
TEST(NetPartPlace_RefusedPartsDoNotWait) {
    ReplicationTypes types;
    for (const bool withoutPlace : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        rig.client.host.refusedType =
            withoutPlace ? TypeIdOf<ReplicatedReferences>() : TypeIdOf<ReplicatedLinks>();
        LogCounter logs(types.allocator);
        const uint32 piece = rig.AddPiece(1, {.parent = 2, .value = 3});
        CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
        // 자리가 없으면 클래스가 정한 자리에서 시작한다. 받을 것이 없다.
        CHECK(rig.Traced(withoutPlace ? "start:1 " : ""));
        CHECK((logs.errors == 1 && rig.IsPieceLive(piece) == withoutPlace));
        rig.MovePiece(piece, {.parent = 1, .value = 4});
        CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0 && rig.Traced("")));
        CHECK(logs.errors == 1);
    }
}

// 기다리던 조각을 서버가 빼면 객체가 대기열에서 나간다. 자리만 빼면 지금 자리에 남는다.
TEST(NetPartPlace_RemovedPartsLeaveTheQueue) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    const uint32 missing = AddDiscarded(rig);
    const uint32 waiting = rig.AddPiece(1, {.parent = missing, .value = 3});
    const uint32 staying = rig.AddPiece(1, {.parent = 1, .value = 4});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1));
    rig.trace.Clear();
    rig.RemovePiece(waiting);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK((rig.Traced("gone:1 ") && !rig.IsPieceLive(waiting)));
    rig.MovePiece(staying, {.parent = missing, .value = 5});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1 && rig.Traced("drop:2 ")));
    rig.RemovePiecePlace(staying);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0 && rig.Traced("")));
    CHECK((rig.IsPieceLive(staying) && rig.LocalPiece(staying) == PlaceSpot{.value = 4}));
}

// 옮기거나 시작하는 동안 게임 코드가 객체나 부모나 조각을 없앤다.
TEST(NetPartPlace_NoticesMayEndTheOthers) {
    ReplicationTypes types;
    for (const bool starting : {false, true}) {
        for (const uint32 victim : {1u, 2u, 3u}) { // 3은 첫 조각이다
            PlaceRig rig(types);
            AddPlaced(rig, 2);
            bool once = true;
            const auto kill = [&](const PlaceEvent& event) noexcept {
                if (!once || !event.Is(starting ? "start" : "move", 1)) {
                    return;
                }

                once = false;
                if (victim == 3) {
                    rig.KillPiece(1);
                } else {
                    rig.KillLocally(victim);
                }
            };
            const uint32 first = rig.AddPiece(1, {.parent = 1, .value = 3});
            const uint32 second = rig.AddPiece(1, {.parent = 2, .value = 4});
            rig.onEvent = PlaceRig::Hook::CreateLambda(
                [&kill](const PlaceEvent& event) noexcept { kill(event); });
            CHECK(rig.Exchange() == ErrorCode::None);
            // 없앤 부모를 가리키는 조각만 기다린다.
            CHECK(rig.Apply() == (victim == 2 ? 1u : 0u));
            CHECK((!once && rig.IsPieceLive(first) == (victim == 2)));
            CHECK(rig.IsPiecePlaced(second) == (victim == 3));
        }
    }
}

// 메모리가 없어 옮기지 못한 새 조각은 시작하지 않는다. 시작하면 엉뚱한 자리에 나타난다.
TEST(NetPartPlace_PiecesThatCannotMoveDoNotStart) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    rig.placeFails = true;
    const uint32 piece = rig.AddPiece(1, {.parent = 1, .value = 3});
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 1 && rig.Count("stuck:1") > 0 && !rig.IsPieceStarted(piece)));
    CHECK(rig.client.stats.Value(StatReplWaitingParent) == 0.0);
    CHECK(rig.client.stats.Total(StatReplApplyRetry) > 0);
    CHECK((rig.Apply(PlaceRig::LimitMs) == 1 && logs.warnings == 1 && logs.errors == 0));
    rig.placeFails = false;
    rig.trace.Clear();
    CHECK((rig.Apply() == 0 && rig.Traced("move:1 start:1 move:1 ") && rig.IsPiecePlaced(piece)));

    // 있던 조각은 다시 할 뿐이다.
    rig.placeFails = true;
    rig.MovePiece(piece, {.parent = 1, .value = 5});
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1 && !rig.IsPiecePlaced(piece)));
    rig.placeFails = false;
    CHECK((rig.Apply() == 0 && rig.IsPiecePlaced(piece)));
}

// 자리의 값을 아직 쓰지 못했으면 조각은 시작하지 않는다.
TEST(NetPartPlace_PiecesWaitForTheirWrittenPlace) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    Optional<EncodePin> pin;
    rig.onEvent = PlaceRig::Hook::CreateLambda([&rig, &pin](const PlaceEvent& event) noexcept {
        const ObjectHandle made = rig.client.host.lastMade;
        if (event.name == "made" &&
            rig.client.registry.Resolve<PlaceRig::Refs>(rig.client.host.access, made)) {
            auto held = rig.client.registry.PinForEncode(rig.client.host.access, made);
            CHECK(held);
            pin.Emplace(rocks::Move(held.Value()));
        }
    });
    const uint32 piece = rig.AddPiece(1, {.parent = 1, .value = 3});
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((pin.HasValue() && rig.Apply() == 1 && rig.Traced("")));
    CHECK((!rig.IsPieceStarted(piece) && rig.client.stats.Value(StatReplWaitingParent) == 0.0));
    pin.Reset();
    CHECK((rig.Apply() == 0 && rig.Traced("move:1 start:1 move:1 ") && rig.IsPiecePlaced(piece)));
}

// 5초 넘게 기다리면 까닭을 한 번 알린다. 그 조각에 붙으려는 객체의 까닭도 끝은 같다.
TEST(NetPartPlace_LongWaitsAreReportedOnce) {
    ReplicationTypes types;
    for (const bool discarded : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        uint32 parent = 0;
        TestPacket unread;
        if (discarded) {
            parent = AddDiscarded(rig);
        } else {
            parent = rig.Add();
            rig.Write(unread);
        }

        const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 3});
        const uint32 rider = rig.Add();
        rig.MoveTo(rider, {.parent = 1, .value = 4, .piece = piece});
        CHECK(rig.Exchange() == ErrorCode::None);
        LogCounter logs(types.allocator);
        CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs - 1) == 2));
        CHECK((logs.warnings == 0 && logs.errors == 0));
        CHECK(rig.Apply(1) == 2);
        CHECK((logs.warnings == (discarded ? 0u : 1u) && logs.errors == (discarded ? 1u : 0u)));
        CHECK(rig.Apply(PlaceRig::LimitMs) == 2);
        CHECK(logs.warnings + logs.errors == 1);
        rig.MovePiece(piece, {.parent = 1, .value = 5});
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK((rig.Apply() == 0 && rig.IsPiecePlaced(piece) && rig.IsPlaced(rider)));
    }
}

// 할당이 어디서 실패해도 다시 하면 제자리에 놓이고, 조각은 한 번만, 자리를 잡은 뒤에 시작한다.
TEST(NetPartPlace_FailedAllocationsStillSettle) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    for (const bool persistent : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint32 attempt = 1; failed; ++attempt) {
            SystemAllocator objects;
            rocks::test::NFailAllocator objectsFailing(objects);
            PlaceRig rig(types, &objectsFailing);
            AddPlaced(rig, 2);
            const uint32 old = AddPlacedPiece(rig, 1, {.parent = 2, .value = 3});
            const uint32 parent = rig.Add(0, 4);
            rig.MovePiece(old, {.parent = parent, .value = 5});
            const uint32 piece = rig.AddPiece(1, {.parent = 1, .value = 6, .piece = old}, true);
            const uint32 rider = rig.Add();
            rig.MoveTo(rider, {.parent = 1, .value = 7, .piece = piece});
            rig.onEvent = PlaceRig::Hook::CreateLambda([&rig](const PlaceEvent& event) noexcept {
                CHECK((!event.Is("start", 2) || rig.LocalPiece(2).value == 6));
            });
            TestPacket packet;
            rig.Write(packet);
            if (persistent) {
                failing.FailFromAttempt(attempt);
                objectsFailing.FailFromAttempt(attempt);
            } else {
                failing.FailOnAttempt(attempt);
                objectsFailing.FailOnAttempt(attempt);
            }

            const ErrorCode error = ReadPacket(rig.client, packet.Body());
            failed = failing.Attempts() >= attempt || objectsFailing.Attempts() >= attempt;
            failing.DisableFailure();
            objectsFailing.DisableFailure();
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            failures += error == ErrorCode::OutOfMemory ? 1 : 0;
            Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
            rig.Settle();
            (void)rig.Apply(); // NetPlace_FailedAllocationsStillSettle과 같다
            CHECK(rig.Apply() == 0);
            CHECK((rig.IsPlaced(parent) && rig.IsPlaced(rider)));
            CHECK((rig.IsPiecePlaced(old) && rig.IsPiecePlaced(piece)));
            CHECK((rig.Count("start:2") == 1 && rig.Count("finish:4") == 1));
        }

        CHECK(failures > 0);
    }
}

// 서로를 기다리는 새 객체들도 할당이 어디서 실패하든 다시 하면 풀린다.
TEST(NetPartPlace_CyclesSurviveFailedAllocations) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    for (const bool persistent : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint32 attempt = 1; failed; ++attempt) {
            PlaceRig rig(types);
            AddPlaced(rig, 1);
            const uint32 owner = rig.Add();
            const uint32 rider = rig.Add();
            const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 5});
            rig.MoveTo(rider, {.parent = owner, .value = 6, .piece = piece});
            rig.Move(owner, rider, 7);
            TestPacket packet;
            rig.Write(packet);
            if (persistent) {
                failing.FailFromAttempt(attempt);
            } else {
                failing.FailOnAttempt(attempt);
            }

            const ErrorCode error = ReadPacket(rig.client, packet.Body());
            failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            failures += error == ErrorCode::OutOfMemory ? 1 : 0;
            Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
            rig.Settle();
            (void)rig.Apply(); // NetPlace_FailedAllocationsStillSettle과 같다
            CHECK(rig.Apply() == 0);
            CHECK((rig.IsPlaced(owner) && rig.IsPlaced(rider) && rig.IsPiecePlaced(piece)));
            CHECK((rig.Count("finish:2") == 1 && rig.Count("finish:3") == 1));
            CHECK(rig.Count("start:1") == 1);
        }

        CHECK(failures > 0);
    }
}

// 새 조각을 읽다 메모리가 떨어진 채 범위를 나가고 복제가 끝나도 객체를 놓는다.
TEST(NetPartPlace_HalfReadPiecesDoNotKeepTheirObject) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 failures = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        (void)rig.AddPiece(1, {.parent = 2, .value = 3});
        TestPacket packet;
        rig.Write(packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(rig.client, packet.Body());
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += error == ErrorCode::OutOfMemory ? 1 : 0;
        Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
        rig.Pause(1);
        rig.Settle();
        rig.Stop(1);
        rig.Settle();
        (void)rig.Apply();
        CHECK((rig.Apply() == 0 && rig.IsReleased(1)));
    }

    CHECK(failures > 0);
}

} // namespace net_replication_part_place_tests_file
} // namespace rocks::net::test
