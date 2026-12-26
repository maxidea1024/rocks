#include "NetPlaceTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <NetBase/NetMemory.h>

// 붙을 곳을 기다리는 조각이 있는 채로 복제가 끝난 객체를 놓는 시험이다(Docs/Design/GameNetworking
// 6.35절 "기다림의 진단과 놓기").
namespace rocks::net::test {
namespace net_replication_part_place_release_tests_file {

using namespace reflection_fixture;

void AddPlaced(PlaceRig& rig, uint32 count) noexcept {
    for (uint32 made = 0; made < count; ++made) {
        (void)rig.Add(0, static_cast<int32>(10 + made));
    }

    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    rig.trace.Clear();
}

// 이쪽에 끝내 오지 않을 부모다. 생성은 잃은 채이고 서버는 곧 없앤다.
uint32 AddLostParent(PlaceRig& rig, TestPacket& lost) noexcept {
    const uint32 label = rig.Add();
    rig.Write(lost);
    return label;
}

void DestroyLostParent(PlaceRig& rig, uint32 label, const TestPacket& lost) noexcept {
    rig.Destroy(label);
    rig.Lose(lost);
    rig.Settle();
    CHECK(!rig.IsLive(label));
}

PlaceSpot Final(int32 value) noexcept {
    return PlaceSpot{.value = value + PlaceRig::FinalOffset};
}

// 시작하지 않은 조각은 없애고 시작한 것은 지금 자리에 둔다. 나머지는 그대로다.
TEST(NetPartPlace_WaitingPiecesAreGivenUp) {
    ReplicationTypes types;
    for (const bool started : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        uint32 piece = 0;
        if (started) {
            piece = rig.AddPiece(1, {.parent = 1, .value = 3});
            CHECK((rig.Exchange() == ErrorCode::None && rig.IsPiecePlaced(piece)));
        }

        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        if (started) {
            rig.MovePiece(piece, {.parent = parent, .value = 5});
        } else {
            piece = rig.AddPiece(1, {.parent = parent, .value = 5});
        }

        const uint32 other = rig.AddPiece(1, {.parent = 1, .value = 6});
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(1);
        DestroyLostParent(rig, parent, lost);
        rig.trace.Clear();
        LogCounter logs(types.allocator);
        CHECK((rig.Apply() == 1 && rig.Apply(PlaceRig::LimitMs - 1) == 1 && rig.Traced("")));
        CHECK((rig.Apply(1) == 0 && rig.IsReleased(1)));
        CHECK(rig.Traced(started ? "detach:1 " : "gone:1 detach:1 "));
        CHECK((rig.Local(1) == rig.Server(1) && rig.LocalPiece(other) == rig.ServerPiece(other)));
        CHECK((rig.IsPieceLive(piece) == started && rig.LocalPiece(piece).parent == 0));
        CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
        // 오래 기다린 것과 자리를 잡지 못한 것을 한 번씩 알린다.
        CHECK((logs.warnings == 2 && logs.errors == 0));
        CHECK(rig.client.replication.ObjectCount() == 0);
    }
}

// 루트도 기다리면 루트가 끝낼 때의 자리에 놓인 뒤에 조각을 한 번 더 해 본다.
TEST(NetPartPlace_RootsAreReleasedBeforeTheirPieces) {
    ReplicationTypes types;
    for (const bool onRoot : {false, true}) {
        PlaceRig rig(types);
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        const uint32 child = rig.Add(parent, 4);
        const uint32 piece = rig.AddPiece(child, {.parent = onRoot ? child : parent, .value = 5});
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(child);
        DestroyLostParent(rig, parent, lost);
        CHECK((rig.Apply() == 1 && rig.Traced("") && rig.Apply(PlaceRig::LimitMs) == 0));
        CHECK(rig.Traced(onRoot ? "final:2 finish:2 place:2 move:1 start:1 move:1 detach:2 "
                                : "final:2 finish:2 place:2 gone:1 detach:2 "));
        CHECK((rig.IsReleased(child) && rig.Local(child) == Final(4)));
        CHECK(rig.IsPieceLive(piece) == onRoot);
        CHECK((!onRoot || rig.LocalPiece(piece) == rig.ServerPiece(piece)));
    }
}

// 조각은 이미 있는 객체에 붙어 기다릴 것이 없어도, 그 객체가 시작해야 시작한다. 루트의 기다림이
// 끝이다.
TEST(NetPartPlace_ReadyPiecesDoNotKeepTheirObject) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 child = rig.Add(parent, 4);
    const uint32 piece = rig.AddPiece(child, {.parent = 1, .value = 5});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = child, .value = 6, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(rider); // 가리키는 쪽을 먼저 끝낸다
    rig.Stop(child);
    DestroyLostParent(rig, parent, lost);
    CHECK((rig.Apply() == 2 && rig.Traced("") && rig.Apply(PlaceRig::LimitMs) == 0));
    CHECK((rig.IsReleased(child) && rig.Local(child) == Final(4)));
    CHECK((rig.IsPieceLive(piece) && rig.LocalPiece(piece) == rig.ServerPiece(piece)));
    CHECK((rig.IsReleased(rider) && rig.Local(rider) == rig.Server(rider)));
}

// 놓을 것 둘의 사이에, 계속 복제되는 객체의 시작하지 않은 조각이 있다. 위의 것이 놓인 뒤에 조각이
// 시작하고 아래의 것은 거기에 붙는다.
TEST(NetPartPlace_ReleasedChainsWaitForLivePiecesBetween) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 top = rig.Add(parent, 4);
    const uint32 piece = rig.AddPiece(1, {.parent = top, .value = 5});
    const uint32 bottom = rig.Add();
    rig.MoveTo(bottom, {.parent = 1, .value = 6, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(1); // top을 끝내도 조각의 새 배치가 오지 않는다
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(bottom);
    rig.Stop(top);
    DestroyLostParent(rig, parent, lost);
    CHECK((rig.Apply() == 3 && rig.Traced("")));
    (void)rig.Apply(PlaceRig::LimitMs);
    CHECK((rig.IsReleased(top) && rig.Local(top) == Final(4)));
    CHECK((rig.Apply() == 0 && rig.IsReleased(bottom)));
    CHECK((rig.IsPieceStarted(piece) && rig.LocalPiece(piece) == rig.ServerPiece(piece)));
    CHECK(rig.Local(bottom) == rig.Server(bottom));
}

// 놓을 것 둘과 계속 복제되는 새 객체 하나가 옛 값으로 고리를 이룬다. 서로 미루지 않고 하나씩
// 놓는다.
TEST(NetPartPlace_CyclesThroughLiveObjectsAreReleased) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 first = rig.Add(0, 1);
    const uint32 live = rig.Add(0, 2);
    const uint32 second = rig.Add(first, 3);
    CHECK(rig.Exchange() == ErrorCode::None);
    // 범위 밖이 된 것의 새 값은 오지 않는다. 그래서 받은 값만 고리다.
    rig.Pause(second);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(second, 0, 4);
    rig.Move(live, second, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(live);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Move(live, 0, 6);
    rig.Move(first, live, 7);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Pause(first);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    rig.client.host.spawnError = ErrorCode::None;
    CHECK((rig.Apply() == 3 && rig.Traced("")));
    (void)rig.Apply(PlaceRig::LimitMs);
    CHECK(!rig.IsLive(first)); // 끝낼 때의 자리를 받지 못했다
    (void)rig.Apply();
    CHECK((!rig.IsLive(second) && rig.IsLive(live) && !rig.IsFinished(live)));
    CHECK(rig.Apply() == 1);
}

// 새 조각을 읽다 메모리가 떨어진 채 복제가 끝났다. 덜 받은 것은 다시 오지 않지만, 앞서 받은 조각은
// 부모가 오면 제자리에서 시작한다. 자리를 받지 못한 조각은 시작하지 않는다.
TEST(NetPartPlace_HalfReadPiecesDoNotHoldTheOthers) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 failures = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        const uint32 old = rig.AddPiece(1, {.parent = parent, .value = 3});
        CHECK(rig.Exchange() == ErrorCode::None);
        const uint32 half = rig.AddPiece(1, {.parent = 1, .value = 4});
        TestPacket packet;
        rig.Write(packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(rig.client, packet.Body());
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += error == ErrorCode::OutOfMemory ? 1 : 0;
        rig.Lose(lost);
        Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
        rig.Pause(1);
        rig.Settle();
        rig.Stop(1);
        rig.Settle();
        (void)rig.Apply();
        CHECK((rig.IsPlaced(parent) && rig.IsPieceStarted(old)));
        CHECK(rig.LocalPiece(old) == rig.ServerPiece(old));
        (void)rig.Apply(PlaceRig::LimitMs);
        CHECK((rig.Apply() == 0 && rig.IsReleased(1)));
        CHECK((!rig.IsPieceStarted(half) || rig.LocalPiece(half) == rig.ServerPiece(half)));
    }

    CHECK(failures > 0);
}

// 다른 조각의 자리를 받지 못한 채 복제가 끝나도, 앞서 받은 자리 없는 부분은 시작한다. 조각과 함께
// 포기하지 않는다.
TEST(NetPartPlace_PlainPartsOutliveHalfReadPieces) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    uint32 kept = 0; // 조각을 덜 받은 채 부분을 시작한 수
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        PlaceRig rig(types);
        AddPlaced(rig, 1);
        ObjectHandle plain;
        Optional<EncodePin> pin; // 값을 쓰지 못해 조각을 읽을 때까지 시작하지 않는다
        rig.onEvent = PlaceRig::Hook::CreateLambda([&](const PlaceEvent& event) noexcept {
            const ObjectHandle made = rig.client.host.lastMade;
            if (event.name == "made" && plain.IsNull() &&
                rig.client.registry.Resolve<PlaceRig::Writer>(rig.client.host.access, made)) {
                plain = made;
                auto held = rig.client.registry.PinForEncode(rig.client.host.access, made);
                CHECK(held);
                pin.Emplace(rocks::Move(held.Value()));
            }
        });
        rig.AddPlain(1);
        CHECK((rig.Exchange() == ErrorCode::None && pin.HasValue()));
        const NetObjectId id = rig.IdOf(1);
        const usize before = rig.client.replication.PartCount(id);
        (void)rig.AddPiece(1, {.parent = 1, .value = 4});
        TestPacket packet;
        rig.Write(packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(rig.client, packet.Body());
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const bool half =
            error != ErrorCode::None && rig.client.replication.PartCount(id) == before + 2;
        Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
        rig.Pause(1);
        rig.Settle();
        rig.Stop(1);
        rig.Settle();
        pin.Reset();
        (void)rig.Apply();
        CHECK((rig.Apply(PlaceRig::LimitMs) == 0 && rig.IsReleased(1)));
        CHECK(rig.client.registry.Resolve<PlaceRig::Writer>(rig.client.host.access, plain));
        kept += half ? 1 : 0;
    }

    CHECK(kept > 0);
}

// 고리 안의 객체마다 오지 않을 것을 기다리는 조각이 따로 있다. 그래서 고리에 매달린 것보다 많은
// 객체를 지난다. 그래도 고리 안의 것을 먼저 놓고, 매달린 것은 거기에 붙는다.
TEST(NetPartPlace_FollowersOfBusyCyclesStayAttached) {
    ReplicationTypes types;
    PlaceRig rig(types);
    rig.client.host.spawnError = ErrorCode::InvalidArgument;
    const uint32 missing = rig.Add();
    CHECK((rig.Exchange() == ErrorCode::None && !rig.IsLive(missing)));
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 follower = rig.Add(0, 1);
    const uint32 first = rig.Add(0, 2);
    const uint32 second = rig.Add(first, 3);
    // 조각이 기다리는 것도 두 단이다.
    const uint32 firstTop = rig.Add(missing, 4);
    const uint32 firstNext = rig.Add(firstTop, 5);
    const uint32 secondTop = rig.Add(missing, 6);
    const uint32 secondNext = rig.Add(secondTop, 7);
    const uint32 firstPiece = rig.AddPiece(first, {.parent = firstNext, .value = 8});
    const uint32 secondPiece = rig.AddPiece(second, {.parent = secondNext, .value = 9});
    rig.Move(follower, first, 10);
    rig.Settle();
    // 범위 밖이 된 것의 새 값은 오지 않는다. 그래서 받은 값만 고리다.
    rig.Pause(second);
    rig.Settle();
    rig.Move(second, 0, 11);
    rig.Move(first, second, 12);
    rig.Settle();
    rig.Stop(follower);
    rig.Stop(first);
    rig.Stop(second);
    rig.Settle();
    rig.client.host.spawnError = ErrorCode::None;
    CHECK((rig.Apply() == 7 && rig.Traced("")));
    CHECK(rig.Apply(PlaceRig::LimitMs) == 4);
    CHECK((rig.IsReleased(follower) && rig.IsReleased(first) && rig.IsReleased(second)));
    CHECK((rig.Local(follower) == PlaceSpot{.parent = first, .value = 10}));
    CHECK((rig.Local(first) == Final(12)));
    CHECK((rig.Local(second) == PlaceSpot{.parent = first, .value = 3}));
    CHECK((!rig.IsPieceLive(firstPiece) && !rig.IsPieceLive(secondPiece)));
}

// 곧 올 부모면 아무리 오래여도 기다린다. 값을 잃지 않는다.
TEST(NetPartPlace_BusyParentsAreWaitedFor) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 5});
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(1);
    rig.client.host.spawnError = ErrorCode::OutOfMemory;
    rig.Lose(lost);
    rig.Settle();
    for (uint32 round = 0; round < 3; ++round) {
        // 끝내며 보낸 마지막 값에 객체의 배치도 있다.
        CHECK((rig.Apply(PlaceRig::LimitMs) == 2 && rig.Traced(round == 0 ? "place:1 " : "")));
    }

    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK(rig.Traced("finish:2 place:2 move:1 start:1 move:1 detach:1 "));
    CHECK((rig.IsReleased(1) && rig.LocalPiece(piece) == rig.ServerPiece(piece)));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 0);
}

// 한 조각의 부모는 오지 않고 다른 조각의 부모는 곧 온다. 곧 올 것까지 포기하지 않는다.
TEST(NetPartPlace_OneBusyPieceKeepsTheObject) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    TestPacket lost;
    const uint32 never = AddLostParent(rig, lost);
    TestPacket late;
    const uint32 parent = AddLostParent(rig, late);
    const uint32 stuck = rig.AddPiece(1, {.parent = never, .value = 4});
    const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 5});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = 1, .value = 6, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(rider); // 가리키는 쪽을 먼저 끝낸다
    rig.Stop(1);
    rig.client.host.spawnError = ErrorCode::Busy;
    rig.Lose(late);
    DestroyLostParent(rig, never, lost);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK((rig.Apply(PlaceRig::LimitMs) == 3 && rig.Traced(round == 0 ? "place:1 " : "")));
    }

    rig.client.host.spawnError = ErrorCode::None;
    // 기다린 시간은 이미 넘었으므로 남은 조각만 포기한다.
    (void)rig.Apply();
    CHECK(rig.Apply(PlaceRig::LimitMs) == 0);
    CHECK((rig.IsReleased(1) && rig.IsReleased(rider) && !rig.IsPieceLive(stuck)));
    CHECK((rig.LocalPiece(piece) == rig.ServerPiece(piece)));
    CHECK((rig.Local(rider) == PlaceSpot{.parent = 1, .value = 6, .piece = piece}));
}

// 없앨 조각에 붙으려던 객체도 함께 놓는다.
TEST(NetPartPlace_RidersOfGivenUpPiecesAreReleased) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    TestPacket lost;
    const uint32 parent = AddLostParent(rig, lost);
    const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 5});
    const uint32 rider = rig.Add();
    rig.MoveTo(rider, {.parent = 1, .value = 6, .piece = piece});
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(rider); // 가리키는 쪽을 먼저 끝낸다
    rig.Stop(1);
    DestroyLostParent(rig, parent, lost);
    CHECK((rig.Apply() == 2 && rig.Apply(PlaceRig::LimitMs) == 0));
    CHECK((rig.IsReleased(1) && rig.IsReleased(rider) && !rig.IsPieceLive(piece)));
    CHECK((rig.Count("gone:1") == 1 && rig.Count("start:1") == 0));
    // 조각을 잃었으므로 그 객체의 루트에 붙는다.
    CHECK((rig.Local(rider) == PlaceSpot{.parent = 1, .value = 6}));
}

// 서로를 기다리는 새 객체들도 함께 놓을 수 있다.
TEST(NetPartPlace_CyclesOfNewObjectsAreReleased) {
    ReplicationTypes types;
    PlaceRig rig(types);
    AddPlaced(rig, 1);
    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 owner = rig.Add();
    const uint32 rider = rig.Add();
    const uint32 piece = rig.AddPiece(owner, {.parent = 1, .value = 5});
    rig.MoveTo(rider, {.parent = owner, .value = 6, .piece = piece});
    rig.Move(owner, rider, 7);
    CHECK(rig.Exchange() == ErrorCode::None);
    // 범위 밖에서 끝내면 마지막 값이 오지 않는다. 그래서 받은 값은 서로를 가리킨 채다.
    rig.Pause(rider);
    rig.Pause(owner);
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.Stop(rider);
    rig.Stop(owner);
    rig.Settle();
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);
    CHECK((rig.IsReleased(rider) && rig.Local(rider) == rig.Server(rider)));
    CHECK((rig.IsReleased(owner) && rig.Local(owner) == rig.Server(owner)));
    CHECK(rig.LocalPiece(piece) == rig.ServerPiece(piece));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 0);
}

// 비우면 기다리지 않고 놓는다. 실패 상태면 옮기지 않고, 시작하지 않은 조각은 없앤다.
TEST(NetPartPlace_ClearReleasesWaitingPieces) {
    ReplicationTypes types;
    for (const bool rejected : {false, true}) {
        PlaceRig rig(types);
        AddPlaced(rig, 2);
        const uint32 old = rig.AddPiece(1, {.parent = 1, .value = 3});
        CHECK((rig.Exchange() == ErrorCode::None && rig.IsPiecePlaced(old)));
        TestPacket lost;
        const uint32 parent = AddLostParent(rig, lost);
        rig.MovePiece(old, {.parent = parent, .value = 5});
        const uint32 piece = rig.AddPiece(1, {.parent = parent, .value = 6});
        const uint32 staying = rig.AddPiece(2, {.parent = parent, .value = 7}); // 객체째 없앤다
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.Stop(1);
        DestroyLostParent(rig, parent, lost);
        if (rejected) {
            CHECK(!rig.client.replication.ReadMessage(Span<const uint8>(), rig.client.context));
        }

        rig.client.replication.Clear(rig.client.context);
        CHECK((rig.IsReleased(1) && !rig.IsLive(2) && !rig.IsPieceLive(staying)));
        CHECK((rig.IsPieceLive(old) && rig.LocalPiece(old).parent == 0));
        CHECK((!rig.IsPieceLive(piece) && !rig.IsPieceStarted(piece)));
        CHECK((rig.client.replication.ObjectCount() == 0 &&
               rig.client.replication.Store().Count() == 0));
    }
}

// 자리의 값을 쓰지 못한 채 놓는다. 어디에 둘지 모르므로 조각을 없앤다.
TEST(NetPartPlace_PiecesWithoutTheirPlaceAreGivenUp) {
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
    rig.Stop(1);
    rig.Settle();
    CHECK((pin.HasValue() && rig.Apply() == 1));
    rig.client.replication.Clear(rig.client.context);
    CHECK((rig.IsReleased(1) && !rig.IsPieceStarted(piece) && rig.Count("start:1") == 0));
    CHECK(rig.client.stats.Total(StatReplDetachedUnfinished) == 1);
}

} // namespace net_replication_part_place_release_tests_file
} // namespace rocks::net::test
