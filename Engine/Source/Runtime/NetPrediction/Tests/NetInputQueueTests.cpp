#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetClientTicks.h>
#include <NetPrediction/NetServerTicks.h>
#include <NetTransport/NetFrameReader.h>
#include <Object/TypeRegistry.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 입력 조각과 서버의 queue, 클라이언트의 입력 기록이다(Docs/Design/GameNetworking 9.19·9.20절).
namespace rocks::net::test {
namespace net_input_queue_tests_file {

namespace {

using reflection_fixture::InputFire;
using reflection_fixture::InputMove;
using reflection_fixture::InputPress;

struct Scene {
    Scene() noexcept : types(allocator), bindings(types, allocator) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
        REQUIRE(GeneratedType<reflection_fixture::ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<reflection_fixture::ReplicatedModel>::Register(types));
        REQUIRE(GeneratedType<InputPress>::Register(types));
        REQUIRE(GeneratedType<InputMove>::Register(types));
        REQUIRE(GeneratedType<InputFire>::Register(types));
        move = Make<InputMove>();
        fire = Make<InputFire>();
    }

    template <class T>
    SharedPtr<const NetInputSchema> Make() noexcept {
        auto lease = types.AcquireValueType(TypeIdOf<T>(), TypeKind::Struct);
        ROCKS_ASSERT(lease);
        auto made = NetInputSchema::TryMake(lease.Value());
        ROCKS_ASSERT(made);
        return Move(made.Value());
    }

    // 표본 하나를 조각으로 담는다.
    void Put(NetInputPieces& pieces, uint8 slot, const InputMove& input) noexcept {
        uint64 cells[64]{};
        const Span<uint8> state(reinterpret_cast<uint8*>(cells), move->StateSize());
        move->SetNeutral(state);
        REQUIRE(move->Capture(&input, state, context));
        REQUIRE(pieces.TryAdd(slot, *move, state, context));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
    SharedPtr<const NetInputSchema> move;
    SharedPtr<const NetInputSchema> fire;
    NetValueContext context;
};

InputMove Hold(float throttle) noexcept {
    InputMove input;
    input.throttle = throttle;
    return input;
}

InputMove Press(float throttle) noexcept {
    InputMove input = Hold(throttle);
    input.jump = true;
    return input;
}

// 서버의 queue 하나다. 도착과 스텝을 tick 번호로만 움직인다.
struct Queue {
    explicit Queue(Scene& fixture) noexcept : scene(fixture), timing(1'000, 1'000'000) {
        timing.Start(NetTick(lastRun));
        auto added = queue.TryAdd(scene.move);
        REQUIRE(added);
        slot = added.Value();
    }

    void Arrive(uint64 tick, const NetInputPieces& pieces) noexcept {
        uint8 bytes[2'200]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        pieces.Write(writer);
        REQUIRE(!writer.HasOverflowed());
        const NetBitReader reader(writer.View());
        queue.Receive(NetTick(tick), timing.Arrive(NetTick(tick), 1), NetTick(lastRun + 1), reader,
                      scene.context);
    }

    void Arrive(uint64 tick, const InputMove& input) noexcept {
        NetInputPieces pieces;
        scene.Put(pieces, slot, input);
        Arrive(tick, pieces);
    }

    // 다음 스텝의 입력이다.
    InputMove Step() noexcept {
        ++lastRun;
        (void)timing.Run(NetTick(lastRun), 1);
        queue.Run(NetTick(lastRun), scene.context);
        return Input();
    }

    InputMove Input(usize index = 0) noexcept {
        InputMove input;
        CHECK(scene.move->Store(queue.Group().StateOf(index), &input, scene.context));
        return input;
    }

    const NetInputGroup::Member& Member(usize index = 0) const noexcept {
        return queue.Group().At(index);
    }

    Scene& scene;
    NetInputTiming timing;
    NetInputQueue queue;
    uint64 lastRun = 100;
    uint8 slot = 0;
};

} // namespace

TEST(NetInputPieces_CarryEveryMember) {
    Scene scene;
    NetInputPieces sent;
    scene.Put(sent, 200, Press(1.5f));
    scene.Put(sent, 3, Hold(-2.0f));
    uint8 bytes[256]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(5, 3); // byte 경계에서 시작하지 않는다
    sent.Write(writer);
    const usize end = writer.BitPosition();
    writer.WriteBits(0x5A, 8);

    NetBitReader reader(writer.View());
    CHECK(reader.ReadBits(3) == 5);
    NetBitReader passing = reader;
    CHECK((NetInputPieces::Skip(passing) && passing.BitPosition() == end));
    NetInputPieces received;
    scene.Put(received, 9, Hold(0.0f)); // 앞의 것은 버린다
    REQUIRE(received.TryRead(reader));
    CHECK((reader.BitPosition() == end && reader.ReadBits(8) == 0x5A));
    REQUIRE(received.View().Size() == 2);

    uint64 cells[64]{};
    const Span<uint8> state(reinterpret_cast<uint8*>(cells), scene.move->StateSize());
    InputMove input;
    REQUIRE(received.ReadState(200, *scene.move, state, scene.context));
    REQUIRE(scene.move->Store(state, &input, scene.context));
    CHECK((input.jump && input.throttle == 1.5f));
    REQUIRE(received.ReadState(3, *scene.move, state, scene.context));
    REQUIRE(scene.move->Store(state, &input, scene.context));
    CHECK((!input.jump && input.throttle == -2.0f));
    CHECK(received.ReadState(9, *scene.move, state, scene.context).Error() == ErrorCode::NotFound);
}

TEST(NetInputPieces_SurviveAllocationFailures) {
    Scene scene;
    NetInputPieces sent;
    scene.Put(sent, 1, Hold(1.0f));
    scene.Put(sent, 2, Hold(2.0f));
    uint8 bytes[256]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    sent.Write(writer);
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 50 && !succeeded; ++attempt) {
        NetInputPieces received;
        NetBitReader reader(writer.View());
        failing.FailOnAttempt(attempt);
        const auto read = received.TryRead(reader);
        failing.DisableFailure();
        succeeded = static_cast<bool>(read);
        CHECK(received.View().Size() == (succeeded ? 2 : 0));
        CHECK((succeeded || read.Error() == ErrorCode::OutOfMemory));
    }

    CHECK((succeeded && system.Stats().liveAllocations == 0));
}

TEST(NetInputQueue_RepeatsWithoutPressesThenGoesNeutral) {
    Scene scene;
    Queue server(scene);
    // 첫 조각이 올 때까지 중립이다.
    CHECK((server.Step().throttle == 0.25f && server.Member().source == NetInputSource::Neutral));
    server.Arrive(102, Press(3.0f));
    InputMove input = server.Step();
    CHECK((input.jump && input.throttle == 3.0f));
    CHECK((server.Member().source == NetInputSource::Received &&
           server.Member().edgeTick == NetTick(102)));

    for (uint32 repeat = 0; repeat < NetInputGroup::DefaultMaxRepeat; ++repeat) {
        input = server.Step();
        CHECK((!input.jump && input.throttle == 3.0f));
        CHECK(server.Member().source == NetInputSource::Repeated);
    }

    input = server.Step();
    CHECK((!input.jump && input.throttle == 0.25f));
    CHECK(server.Member().source == NetInputSource::Neutral);
    CHECK((server.queue.Group().Counts().repeated == 6 &&
           server.queue.Group().Counts().neutral == 2));

    server.queue.SetMaxRepeat(0);
    server.Arrive(server.lastRun + 1, Hold(5.0f));
    CHECK(server.Step().throttle == 5.0f);
    CHECK(server.Step().throttle == 0.25f);
}

TEST(NetInputQueue_KeepsInputsThatWaitInAnyOrder) {
    Scene scene;
    Queue server(scene);
    for (uint64 tick = 116; tick > 100; --tick) {
        server.Arrive(tick, Hold(static_cast<float>(tick)));
    }

    // 너무 이른 것과 겹친 사본은 아무것도 바꾸지 않는다.
    server.Arrive(117, Hold(-1.0f));
    server.Arrive(101, Press(-1.0f));
    for (uint64 tick = 101; tick <= 116; ++tick) {
        const InputMove input = server.Step();
        CHECK((input.throttle == static_cast<float>(tick) && !input.jump));
    }

    CHECK(server.Step().throttle == 116.0f); // 117은 버려졌다
    // 이미 쓴 것의 사본이 다시 와도 눌림이 되살아나지 않는다.
    server.Arrive(116, Press(1.0f));
    CHECK((!server.Step().jump && server.queue.Group().Counts().movedEdges == 0));
}

TEST(NetInputQueue_MovesALatePressOnce) {
    Scene scene;
    Queue server(scene);
    server.Arrive(101, Hold(1.0f));
    (void)server.Step();
    (void)server.Step(); // 102를 잃었다
    (void)server.Step(); // 103도
    server.Arrive(103, Press(3.0f));
    server.Arrive(102, Press(2.0f));
    server.Arrive(104, Press(4.0f));
    // 104에는 제 눌림이 있다. 늦은 것은 오래된 것부터 그다음 스텝들에 하나씩 간다.
    InputMove input = server.Step();
    CHECK((input.jump && input.throttle == 4.0f && server.Member().edgeTick == NetTick(104)));
    server.Arrive(105, Hold(5.0f));
    input = server.Step();
    CHECK((input.jump && input.throttle == 5.0f && server.Member().edgeTick == NetTick(102)));
    input = server.Step();
    CHECK((input.jump && input.throttle == 5.0f && server.Member().edgeTick == NetTick(103)));
    CHECK(server.Member().source == NetInputSource::Repeated);
    CHECK(!server.Step().jump);
    CHECK((server.queue.Group().Counts().movedEdges == 2 &&
           server.queue.Group().Counts().lostEdges == 0));
}

TEST(NetInputQueue_DropsAPressThatIsTooLate) {
    Scene scene;
    Queue server(scene);
    for (uint32 step = 0; step < 6; ++step) {
        (void)server.Step(); // 101–106을 잃었다
    }

    server.Arrive(101, Press(1.0f)); // 다음 스텝에는 6 tick 늦다
    CHECK(server.Step().jump);
    server.Arrive(102, Hold(2.0f)); // 눌린 것이 없으면 잃을 것도 없다
    CHECK(server.queue.Group().Counts().lostEdges == 0);
    (void)server.Step();
    server.Arrive(103, Press(3.0f)); // 109에는 6 tick 늦다
    server.Arrive(104, Press(4.0f));
    CHECK(server.Step().jump); // 103의 것
    CHECK(server.Member().edgeTick == NetTick(103));
    server.Arrive(110, Press(9.0f)); // 104의 것은 이 스텝에도 쓰지 못한다
    CHECK(server.Step().throttle == 9.0f);
    CHECK(
        (server.Member().edgeTick == NetTick(110) && server.queue.Group().Counts().lostEdges == 0));
    CHECK(!server.Step().jump);
    CHECK(server.queue.Group().Counts().lostEdges == 1);
    server.Arrive(105, Press(5.0f)); // 오자마자 늦었다
    CHECK(server.queue.Group().Counts().lostEdges == 2);
    CHECK(!server.Step().jump);
}

// 줄곧 한 tick씩 늦어도 누르고 있는 값은 새것을 따른다.
TEST(NetInputQueue_FollowsTheNewestHeldValue) {
    Scene scene;
    Queue server(scene);
    (void)server.Step();
    for (uint64 tick = 101; tick < 120; ++tick) {
        server.Arrive(tick, Hold(static_cast<float>(tick)));
        CHECK(server.Step().throttle == static_cast<float>(tick));
        CHECK(server.Member().source == NetInputSource::Repeated);
    }

    // 낡은 것은 새것을 덮지 않는다.
    server.Arrive(122, Hold(122.0f));
    (void)server.Step();
    (void)server.Step();
    REQUIRE(server.Input().throttle == 122.0f);
    server.Arrive(121, Hold(-1.0f));
    CHECK(server.Step().throttle == 122.0f);
}

TEST(NetInputQueue_KeepsTheOthersWhenAMemberChanges) {
    Scene scene;
    Queue server(scene);
    auto weapon = server.queue.TryAdd(scene.move);
    REQUIRE((weapon && weapon.Value() == 1));
    NetInputPieces pieces;
    scene.Put(pieces, 1, Press(11.0f));
    scene.Put(pieces, 0, Hold(10.0f));
    server.Arrive(101, pieces);
    CHECK(server.Step().throttle == 10.0f);
    CHECK((server.Input(1).throttle == 11.0f && server.Input(1).jump));

    // 무기를 바꿨다. 이동의 입력은 이어지고 새 것은 첫 조각까지 중립이다.
    server.Arrive(102, pieces);
    CHECK((server.queue.Remove(1) && !server.queue.Remove(1)));
    auto next = server.queue.TryAdd(scene.move);
    REQUIRE((next && next.Value() == 2));
    CHECK(server.Step().throttle == 10.0f);
    CHECK((server.Member().source == NetInputSource::Received &&
           server.Member(1).source == NetInputSource::Neutral));
    CHECK(server.queue.Group().Counts().rejected == 0);

    // 번호는 한 바퀴 돌아도 쓰는 중인 것을 피한다.
    for (uint32 change = 0; change < 300; ++change) {
        REQUIRE(server.queue.Remove(server.Member(1).slot));
        auto added = server.queue.TryAdd(scene.move);
        REQUIRE(added);
        CHECK(added.Value() != 0);
    }
}

// 타입과 길이가 다른 조각은 그것만 버리고 센다.
TEST(NetInputQueue_RejectsOnlyThePieceThatDoesNotFit) {
    Scene scene;
    Queue server(scene);
    REQUIRE(server.queue.TryAdd(scene.move));
    NetInputPieces exact;
    scene.Put(exact, 0, Hold(7.0f));
    const uint64 length = exact.View()[0].bitLength;
    server.Arrive(101, exact);
    CHECK(server.Step().throttle == 7.0f);

    // 자리 0은 온전하고 자리 1은 1 bit 짧거나 길다.
    uint64 tick = 102;
    for (const uint64 broken : {length - 1, length + 1}) {
        uint8 bytes[256]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        exact.Write(writer);
        writer.PatchBits(0, 2, 5);
        writer.WriteBits(1, 8);
        writer.WriteBits(broken, 10);
        for (uint64 bit = 0; bit < broken; ++bit) {
            writer.WriteBool(false);
        }

        const NetBitReader reader(writer.View());
        NetBitReader whole = reader;
        CHECK(NetInputPieces::Skip(whole));
        server.queue.Receive(NetTick(tick), server.timing.Arrive(NetTick(tick), 1), NetTick(tick),
                             reader, scene.context);
        CHECK(server.Step().throttle == 7.0f);
        CHECK((server.Member().source == NetInputSource::Received &&
               server.Member(1).source == NetInputSource::Neutral));
        CHECK(server.queue.Group().Counts().rejected == tick - 101);
        ++tick;
    }
}

TEST(NetInputGroup_HoldsOnlyWhatFitsInAPacket) {
    Scene scene;
    NetInputGroup group;
    uint32 bits = 0;
    uint8 slot = 0;
    Result<void> added = Result<void>::Success();
    while (added) {
        added = group.TryAdd(slot, scene.fire);
        if (added) {
            bits += scene.fire->MaxBits();
            ++slot;
        }
    }

    CHECK(added.Error() == ErrorCode::CapacityExceeded);
    CHECK((group.Count() == slot && bits <= NetMaxInputTickBits));
    CHECK((slot == NetMaxInputMembers || bits + scene.fire->MaxBits() > NetMaxInputTickBits));
    CHECK(group.TryAdd(0, scene.move).Error() == ErrorCode::AlreadyExists);
    // 뺀 만큼 다시 들어간다.
    CHECK((group.Remove(0) && group.TryAdd(slot, scene.fire) && group.Count() == slot));
    CHECK((group.At(0).slot == 1 && group.Find(0) == group.Count()));
    group.Clear();
    CHECK((group.Count() == 0 && group.TryAdd(0, scene.fire)));
}

// Clock은 모든 구성원이 그 tick의 입력을 썼을 때만 그렇다고 알린다.
TEST(NetInputLink_TellsWhetherTheTickHadItsInputs) {
    constexpr uint64 TickNs = 10'000'000;
    constexpr uint64 Second = 1'000'000'000;
    Scene scene;
    NetClientTicks client({.clock = {.tickNs = TickNs}});
    client.OnServerTick(NetTick(100), Second);
    client.Start(0, 0, 0, Second);
    NetServerTicks server({.tickNs = TickNs});
    server.Start(NetTick(100));
    NetControlMember members[2];
    NetInputGroup group;
    for (NetControlMember& member : members) {
        auto slot = server.Inputs().TryAdd(scene.move);
        REQUIRE(slot);
        member = {.slot = slot.Value(), .object = {.object = NetObjectId(slot.Value() + 1, 1)}};
    }

    server.SetLayout(Span<const NetControlMember>(members));
    auto history = UniquePtr<NetInputHistory>::TryMake(NetAllocator());
    REQUIRE(history);
    // 첫 tick에는 하나만, 둘째에는 둘 다, 셋째에는 아무것도 보내지 않는다.
    for (uint64 step = 1; step <= 3; ++step) {
        const NetTick tick = client.TickAt(step);
        const uint64 now = Second + step * TickNs;
        if (step <= 2) {
            REQUIRE(group.TryAdd(members[2 - step].slot, scene.move));
            const InputMove input = Hold(0.5f);
            for (usize at = 0; at < group.Count(); ++at) {
                REQUIRE(group.Capture(at, tick, &input, scene.context));
            }

            REQUIRE(group.Record(history.Value()->Begin(tick), scene.context));
            client.Advance(step, 0.0);
            uint8 bytes[1'200]{};
            NetPacketWriter packet(Span<uint8>(bytes), 4);
            CHECK(!client.WriteInput(packet, now, 0, history.Value().Get()));
            NetFrameReader frames(packet.Body());
            NetFrameView frame;
            REQUIRE(frames.Next(frame));
            NetBitReader reader(frame.content);
            CHECK(server.ReadInput(reader, now, scene.context) == NetFrameOutcome::Accepted);
        }

        server.Run(tick, now, scene.context);
        server.SetState(tick, false, 1.0F);
        uint8 bytes[1'200]{};
        NetPacketWriter packet(Span<uint8>(bytes), 4);
        CHECK(!server.WriteClock(packet, now, Second));
        NetFrameReader frames(packet.Body());
        NetFrameView frame;
        REQUIRE(frames.Next(frame));
        NetBitReader reader(frame.content);
        CHECK(client.ReadClock(reader, now, now) == NetFrameOutcome::Accepted);
        CHECK((client.Control().tick == tick && client.Control().usedInput == (step == 2)));
    }
}

// 클라이언트가 쓴 것을 서버가 같은 tick에 같은 값으로 쓴다.
TEST(NetInputLink_TheServerStepsWithWhatTheClientUsed) {
    constexpr uint64 TickNs = 10'000'000;
    constexpr uint64 Second = 1'000'000'000;
    Scene scene;
    NetClientTicks client({.clock = {.tickNs = TickNs}});
    client.OnServerTick(NetTick(100), Second);
    client.Start(0, 0, 0, Second);
    NetServerTicks server({.tickNs = TickNs});
    server.Start(NetTick(100));
    auto slot = server.Inputs().TryAdd(scene.move);
    REQUIRE(slot);
    NetInputGroup group;
    REQUIRE(group.TryAdd(slot.Value(), scene.move));
    auto history = UniquePtr<NetInputHistory>::TryMake(NetAllocator());
    REQUIRE(history);

    InputMove used[61]{};
    uint32 jumps = 0;
    uint32 serverJumps = 0;
    for (uint64 step = 1; step <= 60; ++step) {
        const NetTick tick = client.TickAt(step);
        InputMove input =
            step % 7 == 0 ? Press(static_cast<float>(step)) : Hold(0.1f * static_cast<float>(step));
        input.forward = 0.01f * static_cast<float>(step);
        jumps += input.jump ? 1 : 0;
        REQUIRE(group.Capture(0, tick, &input, scene.context));
        REQUIRE(group.Record(history.Value()->Begin(tick), scene.context));
        REQUIRE(scene.move->Store(group.StateOf(0), &used[step], scene.context));

        client.Advance(step, 0.0);
        uint8 bytes[1'200]{};
        NetPacketWriter packet(Span<uint8>(bytes), 4);
        CHECK(!client.WriteInput(packet, Second + step * TickNs, 3, history.Value().Get()));
        // 셋 가운데 하나만 닿는다. 겹쳐 보낸 것이 나머지를 메운다.
        if (step % 3 == 0) {
            NetFrameReader frames(packet.Body());
            NetFrameView frame;
            while (frames.Next(frame)) {
                NetBitReader reader(frame.content);
                CHECK(server.ReadInput(reader, Second + step * TickNs, scene.context) ==
                      NetFrameOutcome::Accepted);
            }

            for (uint64 run = step - 2; run <= step; ++run) {
                server.Run(client.TickAt(run), Second + step * TickNs, scene.context);
                InputMove got;
                REQUIRE(scene.move->Store(server.Inputs().Group().StateOf(0), &got, scene.context));
                CHECK((got.jump == used[run].jump && got.forward == used[run].forward &&
                       got.throttle == used[run].throttle));
                CHECK(server.Inputs().Group().At(0).source == NetInputSource::Received);
                serverJumps += got.jump ? 1 : 0;
            }
        }
    }

    CHECK((jumps == 8 && serverJumps == 8 && server.Counts().missed == 0));

    // 기록으로 다시 돌려도 같은 입력이다.
    for (uint64 step = 40; step <= 60; ++step) {
        const NetTick tick = client.TickAt(step);
        group.Advance(tick, history.Value()->Find(tick), scene.context);
        InputMove again;
        REQUIRE(scene.move->Store(group.StateOf(0), &again, scene.context));
        CHECK((again.jump == used[step].jump && again.throttle == used[step].throttle));
    }

    CHECK(history.Value()->Find(NetTick(0)) == nullptr);
    CHECK(history.Value()->Find(client.TickAt(61)) == nullptr);
}

// 패킷에 다 들지 않는 입력이다. 처음 보내는 것은 나뉘어 모두 가고, 빠지는 것은 겹친 것뿐이다.
TEST(NetInputLink_SplitsWhatIsNewAndDropsOnlyTheRepeats) {
    Scene scene;
    NetClientTicks client({.clock = {.tickNs = 1'000}});
    client.OnServerTick(NetTick(100), 1);
    client.Start(0, 0, 0, 1);
    auto history = UniquePtr<NetInputHistory>::TryMake(NetAllocator());
    REQUIRE(history);
    const auto record = [&](uint64 step) noexcept {
        NetInputPieces& pieces = history.Value()->Begin(client.TickAt(step));
        for (uint8 slot = 0; slot < 4; ++slot) {
            scene.Put(pieces, slot, step == 1 ? Press(1.0f) : Hold(static_cast<float>(step)));
        }
    };
    NetServerTicks server({.tickNs = 1'000});
    server.Start(NetTick(100));
    REQUIRE(server.Inputs().TryAdd(scene.move));
    // 더 쓸 것이 있는지와 실은 tick의 수를 돌려준다.
    struct Written {
        bool more = false;
        uint64 newest = 0;
        uint64 count = 0;
    };
    const auto write = [&](usize capacity) noexcept {
        uint8 bytes[1'200]{};
        NetPacketWriter packet(Span<uint8>(bytes, capacity), 4);
        Written written{.more = client.WriteInput(packet, 1, 3, history.Value().Get())};
        if (!packet.Items().IsEmpty()) {
            written.newest = packet.Items()[0].first;
            written.count = packet.Items()[0].second;
        }

        NetFrameReader frames(packet.Body());
        NetFrameView frame;
        while (frames.Next(frame)) {
            NetBitReader reader(frame.content);
            CHECK(server.ReadInput(reader, 1, scene.context) == NetFrameOutcome::Accepted);
        }

        return written;
    };

    for (uint64 step = 1; step <= 10; ++step) {
        record(step);
    }

    client.Advance(10, 0.0);
    // 하나도 들지 않으면 다음 패킷을 기다린다.
    Written written = write(12);
    CHECK((written.more && written.count == 0));
    uint32 packets = 0;
    uint64 newest = 100;
    do {
        written = write(200);
        CHECK((written.newest > newest && written.count >= written.newest - newest));
        newest = written.newest;
        ++packets;
    } while (written.more && packets < 20);

    CHECK((packets > 1 && packets < 10 && newest == 110));
    for (uint64 step = 1; step <= 10; ++step) {
        server.Run(client.TickAt(step), 1, scene.context);
        CHECK(server.Inputs().Group().At(0).source == NetInputSource::Received);
        InputMove input;
        REQUIRE(scene.move->Store(server.Inputs().Group().StateOf(0), &input, scene.context));
        CHECK(input.jump == (step == 1));
    }

    CHECK((server.Counts().late == 0 && server.Counts().missed == 0));

    // 하나는 늘 들지만 겹친 셋까지는 들지 않는다.
    record(11);
    client.Advance(11, 0.0);
    written = write(120);
    CHECK((!written.more && written.newest == 111 && written.count >= 1 && written.count < 4));
    record(12);
    client.Advance(12, 0.0);
    written = write(1'200);
    CHECK((!written.more && written.newest == 112 && written.count == 4));
}

// 기억하는 것보다 낡은 사본은 몇 번 와도 세지 않는다.
TEST(NetInputQueue_IgnoresWhatIsTooOldToKnow) {
    Scene scene;
    Queue server(scene);
    for (uint32 step = 0; step < 64; ++step) {
        (void)server.Step();
    }

    server.Arrive(100, Press(1.0f));
    server.Arrive(100, Press(1.0f));
    CHECK(server.queue.Group().Counts().lostEdges == 0);
    server.Arrive(101, Press(1.0f));
    server.Arrive(101, Press(1.0f));
    CHECK(server.queue.Group().Counts().lostEdges == 1);
}

// 클라이언트가 앞 tick부터 다시 돌릴 때 뒤의 값이 섞이지 않는다.
TEST(NetInputGroup_NeverRepeatsAValueFromTheFuture) {
    Scene scene;
    NetInputGroup group;
    REQUIRE(group.TryAdd(0, scene.move));
    const InputMove input = Hold(9.0f);
    REQUIRE(group.Capture(0, NetTick(50), &input, scene.context));
    group.Advance(NetTick(45), nullptr, scene.context);
    CHECK(group.At(0).source == NetInputSource::Neutral);
}

// 입력이 없는 구성원도 자리를 갖는다. 그 자리의 조각은 보지 않는다.
TEST(NetInputQueue_KeepsASlotForAMemberWithoutInput) {
    Scene scene;
    NetInputQueue queue;
    const auto silent = queue.TryAdd({});
    const auto mover = queue.TryAdd(scene.move);
    REQUIRE((silent && mover && silent.Value() != mover.Value()));
    NetInputGroup group;
    REQUIRE((group.TryAdd(silent.Value(), {}) && group.TryAdd(mover.Value(), scene.move)));
    const InputMove input = Press(2.0f);
    REQUIRE(group.Capture(1, NetTick(5), &input, scene.context));
    NetInputPieces pieces;
    REQUIRE(group.Record(pieces, scene.context));
    scene.Put(pieces, silent.Value(), Press(9.0f));
    group.Advance(NetTick(6), &pieces, scene.context);
    group.AddLate(NetTick(5), NetTick(7), pieces, scene.context);
    CHECK((group.At(0).source == NetInputSource::Received && group.StateOf(0).IsEmpty()));
    CHECK((group.At(1).source == NetInputSource::Received && group.Counts().rejected == 0));
    CHECK((queue.Remove(silent.Value()) && queue.Group().Count() == 1));
}

TEST(NetInputGroup_LimitsTheRepeatsAndTheMembers) {
    Scene scene;
    Queue server(scene);
    server.queue.SetMaxRepeat(1'000);
    server.Arrive(101, Hold(3.0f));
    for (uint32 step = 0; step <= NetInputGroup::MostRepeat; ++step) {
        CHECK(server.Step().throttle == 3.0f);
    }

    CHECK(server.Step().throttle == 0.25f);

    NetInputGroup group;
    REQUIRE((NetMaxInputMembers + 1) * scene.move->MaxBits() <= NetMaxInputTickBits);
    for (uint8 slot = 0; slot < NetMaxInputMembers; ++slot) {
        CHECK(group.TryAdd(slot, scene.move));
    }

    CHECK(group.TryAdd(200, scene.move).Error() == ErrorCode::CapacityExceeded);
}

// 메모리가 모자란 입력은 잃은 것과 같다. 그 뒤의 것은 온전하다.
TEST(NetInputQueue_TreatsAShortageAsALoss) {
    Scene scene;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        NetInputPieces pieces;
        scene.Put(pieces, 0, Press(4.0f));
        bool succeeded = false;
        for (uint32 attempt = 1; attempt < 100 && !succeeded; ++attempt) {
            Queue server(scene);
            (void)server.Step();
            failing.FailOnAttempt(attempt);
            server.Arrive(101, pieces); // 늦은 것
            server.Arrive(102, pieces);
            failing.DisableFailure();
            (void)server.Step();
            (void)server.Step();
            const NetInputGroupCounts& counts = server.queue.Group().Counts();
            succeeded = counts.movedEdges == 1 && counts.repeated == 1;
            CHECK(counts.rejected == 0);
            server.Arrive(104, pieces);
            const InputMove input = server.Step();
            CHECK((input.jump && input.throttle == 4.0f));
        }

        CHECK(succeeded);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace net_input_queue_tests_file
} // namespace rocks::net::test
