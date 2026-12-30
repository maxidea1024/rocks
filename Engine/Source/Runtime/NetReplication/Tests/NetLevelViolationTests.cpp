#include "../Private/NetLevelWire.h"
#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 레벨 메시지의 위반이다(Docs/Design/GameNetworking 6.51절). 규칙마다 하나씩 어기고, 잘린 것과
// 임의로 바꾼 것도 넣는다.
namespace rocks::net::test::net_level_violation_tests_file {

namespace {

constexpr usize Capacity = 4096;

struct Made {
    uint8 bytes[Capacity]{};
    usize size = 0;

    Span<const uint8> View() const noexcept {
        return Span<const uint8>(bytes, size);
    }
};

// 서버의 메시지 하나를 손으로 쓴다.
template <class Write>
Made MakeMessage(uint8 kind, uint32 serial, Write&& write) noexcept {
    Made made;
    NetBitWriter writer(Span<uint8>(made.bytes, Capacity));
    WriteLevelHeader(writer, kind, 0);
    writer.WriteBits(serial, NetLevelSerialBits);
    write(writer);
    writer.AlignToByte();
    CHECK(!writer.HasOverflowed());
    made.size = writer.View().Size();
    return made;
}

Made MakeRoster(uint32 serial, std::initializer_list<NetLevelRun> runs, bool last = true) noexcept {
    return MakeMessage(NetLevelBlockMessageKind, serial, [&](NetBitWriter& writer) noexcept {
        writer.WriteBool(false);
        writer.WriteBool(last);
        WriteLevelRuns(writer, Span<const NetLevelRun>(runs.begin(), runs.size()));
        writer.WriteBool(false); // 끝난 것이 없다
        writer.WriteBool(true);  // 모두 저장된 그대로다
    });
}

// 끝난 것이면 index가 0이다.
Made MakeLate(uint32 serial, uint32 index, const Guid& entity, uint32 schema = 0,
              bool last = true) noexcept {
    return MakeMessage(NetLevelBlockMessageKind, serial, [&](NetBitWriter& writer) noexcept {
        writer.WriteBool(true);
        writer.WriteBool(last);
        const NetLevelRun run{.first = index, .length = 1, .generation = 0};
        WriteLevelRuns(writer, Span<const NetLevelRun>(&run, index != 0 ? 1 : 0));
        WriteGuid(writer, entity);
        if (index != 0) {
            writer.WriteBits(0x99, NetLevelHashBits);
            writer.WriteBounded(0, NetMaxObjectParts - 1);
            writer.WriteBounded(schema, 8);
        }
    });
}

Made MakeClosed(uint32 serial, uint8 kind = NetLevelClosedMessageKind) noexcept {
    return MakeMessage(kind, serial, [](NetBitWriter&) noexcept {});
}

ErrorCode Read(LevelRig& rig, const Made& message) noexcept {
    auto read = rig.client.replication.ReadMessage(message.View(), rig.client.context);
    return read ? ErrorCode::None : read.Error();
}

// 구성원 둘인 레벨을 알린 받는 쪽이다. 서버는 레벨이 없다.
struct Listener {
    explicit Listener(ReplicationTypes& types) noexcept : rig(types), serial(rig.Load(1, Two)) {
        rig.Report();
    }

    static constexpr LevelOptions Two{.members = 2};
    LevelRig rig;
    uint32 serial;
};

Made MakeReport(std::initializer_list<NetLevelReportItem> items) noexcept {
    Made made;
    NetBitWriter writer(Span<uint8>(made.bytes, Capacity));
    WriteLevelHeader(writer, NetLevelReportMessageKind, 0);
    writer.WriteBool(false);
    writer.WriteBits(items.size(), NetLevelItemCountBits);
    for (const NetLevelReportItem& item : items) {
        WriteLevelReportItem(writer, item);
    }

    writer.AlignToByte();
    CHECK(!writer.HasOverflowed());
    made.size = writer.View().Size();
    return made;
}

NetLevelReportItem Loaded(uint32 serial, uint64 key) noexcept {
    return NetLevelReportItem{.serial = serial, .loaded = true, .key = LevelRig::KeyOf(key)};
}

// 서버의 레벨과 내용이 같다고 한다.
NetLevelReportItem LoadedAs(uint32 serial, uint64 key, const LevelOptions& options) noexcept {
    NetLevelReportItem item = Loaded(serial, key);
    item.memberCount = options.members;
    item.rosterHash = options.hash;
    return item;
}

} // namespace

TEST(NetLevel_BadBlocksCloseTheConnection) {
    ReplicationTypes types;
    const auto refused = [&](const Made& first, const Made& second,
                             bool firstIsGood = true) noexcept {
        Listener listener(types);
        CHECK((Read(listener.rig, first) == ErrorCode::None) == firstIsGood);
        CHECK(Read(listener.rig, second) == ErrorCode::CorruptData);
        // 실패한 뒤에는 아무것도 읽지 않는다.
        CHECK(Read(listener.rig, MakeRoster(1, {{.first = 1, .length = 2}})) ==
              ErrorCode::CorruptData);
        return true;
    };
    const auto refusedAlone = [&](const Made& message) noexcept {
        Listener listener(types);
        CHECK(Read(listener.rig, message) == ErrorCode::CorruptData);
        CHECK(listener.rig.client.host.bound == 0);
        CHECK(listener.rig.client.replication.ObjectCount() == 0);
    };
    const Made good = MakeRoster(1, {{.first = 1, .length = 2}});
    {
        Listener listener(types);
        CHECK(Read(listener.rig, good) == ErrorCode::None);
        CHECK(listener.rig.StateOf(1) == NetClientLevelState::Bound);
    }

    refusedAlone(MakeRoster(2, {{.first = 1, .length = 2}}));        // 모르는 번호
    refusedAlone(MakeRoster(0, {{.first = 1, .length = 2}}));        // 빈 번호
    refusedAlone(MakeRoster(1, {}));                                 // 빈 조각
    refusedAlone(MakeRoster(1, {{.first = 1, .length = 3}}));        // 구성원보다 많다
    refusedAlone(MakeRoster(1, {{.first = 1, .length = 1}}));        // 모자라는데 마지막이다
    refusedAlone(MakeRoster(1, {{.first = 1, .length = 2}}, false)); // 다 왔는데 마지막이 아니다
    refusedAlone(MakeRoster(1, {{.first = 0, .length = 2}}));        // 0번 자리
    refusedAlone(MakeRoster(1, {{.first = 1, .length = 0}, {.first = 1, .length = 2}}));
    refusedAlone(MakeRoster(1, {{.first = 5, .length = 1}, {.first = 5, .length = 1}})); // 겹친다
    refusedAlone(MakeRoster(1, {{.first = 1'048'575, .length = 2}})); // 자리의 끝을 넘는다
    refusedAlone(MakeLate(1, 5, LevelRig::EntityOf(1, 100)));         // 명단보다 먼저 왔다
    refusedAlone(MakeClosed(2));
    refusedAlone(MakeClosed(0));
    refusedAlone(MakeClosed(1, NetLevelReloadMessageKind)); // 닫지 않았다
    refusedAlone(MakeClosed(2, NetLevelReloadMessageKind)); // 준 적이 없는 번호다
    refusedAlone(MakeClosed(1, NetLevelReportMessageKind)); // 이쪽이 보내는 것이다

    CHECK(refused(good, MakeRoster(1, {{.first = 8, .length = 2}}))); // 명단은 한 번이다
    CHECK(refused(MakeRoster(1, {{.first = 1, .length = 1}}, false),
                  MakeRoster(1, {{.first = 1, .length = 1}}))); // 이미 쓰는 번호다
    CHECK(refused(good, MakeLate(1, 2, LevelRig::EntityOf(1, 100))));
    CHECK(refused(good, MakeLate(1, 5, Guid{})));
    CHECK(refused(good, MakeLate(1, 0, Guid{})));
    CHECK(refused(good, MakeLate(1, 5, LevelRig::EntityOf(1, 100), 0, false)));
    CHECK(refused(good, MakeLate(1, 5, LevelRig::EntityOf(1, 0)))); // 이미 이어진 객체다
    CHECK(refused(good, MakeLate(1, 0, LevelRig::EntityOf(1, 0)))); // 이어진 채로 끝날 수 없다
    CHECK(refused(MakeClosed(1), good));
    CHECK(refused(MakeClosed(1), MakeClosed(1)));

    // 내린 레벨의 번호도 겹치면 안 된다.
    Listener listener(types);
    listener.rig.Unload(1);
    CHECK(Read(listener.rig, good) == ErrorCode::None);
    CHECK(Read(listener.rig, MakeLate(1, 2, LevelRig::EntityOf(1, 100))) == ErrorCode::CorruptData);
}

// 알리지 않은 레벨의 말은 있을 수 없다.
TEST(NetLevel_MessagesAboutUnreportedLevelsAreRefused) {
    ReplicationTypes types;
    for (const uint8 kind : {NetLevelClosedMessageKind, NetLevelReloadMessageKind}) {
        LevelRig rig(types);
        const uint32 serial = rig.Load(1);
        CHECK(Read(rig, MakeClosed(serial, kind)) == ErrorCode::CorruptData);
    }

    LevelRig rig(types);
    const uint32 serial = rig.Load(1, Listener::Two);
    CHECK(Read(rig, MakeRoster(serial, {{.first = 1, .length = 2}})) == ErrorCode::CorruptData);
}

// 어디에서 잘리거나 뒤에 무엇이 붙어도 아무것도 하지 않는다.
TEST(NetLevel_TruncatedMessagesDoNothing) {
    ReplicationTypes types;
    const Made messages[] = {MakeRoster(1, {{.first = 1, .length = 1}, {.first = 7, .length = 1}}),
                             MakeClosed(1)};
    for (const Made& message : messages) {
        for (usize size = 0; size <= message.size + 1; ++size) {
            if (size == message.size) {
                continue;
            }

            Listener listener(types);
            Made cut = message;
            cut.size = size;
            CHECK(Read(listener.rig, cut) == ErrorCode::CorruptData);
            CHECK(listener.rig.client.host.bound == 0);
            CHECK(listener.rig.StateOf(1) == NetClientLevelState::Waiting);
        }
    }

    const Made report = MakeReport({Loaded(1, 1), Loaded(2, 2)});
    for (usize size = 0; size <= report.size + 1; ++size) {
        LevelRig rig(types);
        const NetFrameOutcome outcome = rig.server.replication.Levels().ReadReport(
            rig.connection, Span<const uint8>(report.bytes, size), nullptr);
        CHECK(outcome ==
              (size == report.size ? NetFrameOutcome::Accepted : NetFrameOutcome::Rejected));
        CHECK(rig.LinkOf(1) == (size == report.size ? NetLevelLink::Waiting : NetLevelLink::None));
    }
}

TEST(NetLevel_BadReportsAreRefused) {
    ReplicationTypes types;
    const auto hears = [&](std::initializer_list<NetLevelReportItem> first,
                           std::initializer_list<NetLevelReportItem> second) noexcept {
        LevelRig rig(types);
        NetServerLevels& levels = rig.server.replication.Levels();
        CHECK(levels.ReadReport(rig.connection, MakeReport(first).View(), nullptr) ==
              NetFrameOutcome::Accepted);
        return levels.ReadReport(rig.connection, MakeReport(second).View(), nullptr);
    };
    const NetLevelReportItem gone{.serial = 1};
    CHECK(hears({}, {Loaded(1, 1)}) == NetFrameOutcome::Accepted);
    CHECK(hears({Loaded(1, 1)}, {gone, Loaded(2, 1)}) == NetFrameOutcome::Accepted);
    CHECK(hears({Loaded(1, 1)}, {Loaded(5, 2)}) == NetFrameOutcome::Accepted);
    CHECK(hears({}, {gone}) == NetFrameOutcome::Rejected);
    CHECK(hears({Loaded(1, 1)}, {gone, gone}) == NetFrameOutcome::Rejected);
    CHECK(hears({Loaded(1, 1)}, {Loaded(1, 2)}) == NetFrameOutcome::Rejected); // 번호가 늘지 않는다
    CHECK(hears({Loaded(2, 1)}, {Loaded(1, 2)}) == NetFrameOutcome::Rejected);
    CHECK(hears({Loaded(1, 1)}, {Loaded(2, 1)}) == NetFrameOutcome::Rejected); // 두 번 올렸다
    CHECK(hears({}, {Loaded(0, 1)}) == NetFrameOutcome::Rejected);
    CHECK(hears({}, {NetLevelReportItem{.serial = 1, .loaded = true}}) ==
          NetFrameOutcome::Rejected);

    LevelRig rig(types);
    const Made message = MakeReport({Loaded(1, 1)});
    CHECK(rig.server.replication.Levels().ReadReport(rig.connection + 1, message.View(), nullptr) ==
          NetFrameOutcome::Rejected);
}

// 연결 하나가 올릴 수 있는 레벨의 수에는 끝이 있다.
TEST(NetLevel_LoadedLevelsAreBounded) {
    ReplicationTypes types;
    LevelRig rig(types);
    NetServerLevels& levels = rig.server.replication.Levels();
    for (uint32 serial = 1; serial <= NetMaxLoadedLevels; ++serial) {
        REQUIRE(levels.ReadReport(rig.connection, MakeReport({Loaded(serial, serial)}).View(),
                                  nullptr) == NetFrameOutcome::Accepted);
    }

    const uint32 next = NetMaxLoadedLevels + 1;
    CHECK(levels.ReadReport(rig.connection, MakeReport({Loaded(next, next)}).View(), nullptr) ==
          NetFrameOutcome::Rejected);
    CHECK(levels.ReadReport(rig.connection, MakeReport({{.serial = 1}, Loaded(next, next)}).View(),
                            nullptr) == NetFrameOutcome::Accepted);

    for (uint32 count = 0; count < NetMaxLoadedLevels; ++count) {
        REQUIRE(rig.client.replication.Levels().TryAdd({.key = LevelRig::KeyOf(count + 1)}));
    }

    CHECK(rig.client.replication.Levels().TryAdd({.key = LevelRig::KeyOf(0)}).Error() ==
          ErrorCode::CapacityExceeded);
}

// 닫음을 확인하지 않는 연결은 항목이 다 차면 기다린다. 확인하면 이어 간다.
TEST(NetLevel_UnconfirmedLevelsAreBounded) {
    ReplicationTypes types;
    LevelRig rig(types);
    NetServerLevels& levels = rig.server.replication.Levels();
    const auto hear = [&](uint32 serial) noexcept {
        // 하나를 내리고 하나를 올린다.
        return serial <= NetMaxLoadedLevels
                   ? levels.ReadReport(rig.connection, MakeReport({Loaded(serial, serial)}).View(),
                                       nullptr)
                   : levels.ReadReport(rig.connection,
                                       MakeReport({{.serial = serial - NetMaxLoadedLevels},
                                                   Loaded(serial, serial)})
                                           .View(),
                                       nullptr);
    };
    uint32 next = 1;
    for (; next <= 2 * NetMaxLoadedLevels; ++next) {
        REQUIRE(hear(next) == NetFrameOutcome::Accepted);
    }

    CHECK(hear(next) == NetFrameOutcome::Retry);
    CHECK(hear(next) == NetFrameOutcome::Retry);
    rig.Speak();
    CHECK(rig.down.Count() > 100);
    // 절반이 되지 않아 지운 항목이 아직 남아 있다. 그만큼만 더 받는다.
    for (uint32 confirmed = 0; confirmed < 100; ++confirmed) {
        rig.server.replication.OnMessageDelivered(rig.connection, rig.down.FrontSequence());
        rig.down.Pop();
    }

    for (uint32 more = 0; more < 100; ++more, ++next) {
        CHECK(hear(next) == NetFrameOutcome::Accepted);
    }

    CHECK(hear(next) == NetFrameOutcome::Retry);
}

TEST(NetLevel_WrongRegistrationsAreRefused) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 8});
    NetClientLevels& client = rig.client.replication.Levels();
    CHECK(client.TryAdd({}).Error() == ErrorCode::InvalidArgument);
    const TypeId unknown[] = {TypeId{1, 2}};
    const NetClientLevelMember members[] = {{.parts = unknown}};
    CHECK(client.TryAdd({.key = LevelRig::KeyOf(1), .members = members}).Error() ==
          ErrorCode::NotFound);
    CHECK(client.Count() == 0);
    (void)rig.Load(1);
    CHECK(client.TryAdd({.key = LevelRig::KeyOf(1)}).Error() == ErrorCode::AlreadyExists);

    NetServerLevels& server = rig.server.replication.Levels();
    CHECK(server.TryAdd({}).Error() == ErrorCode::InvalidArgument);
    CHECK(server.TryAdd({.key = LevelRig::KeyOf(1), .memberCount = 8}).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(server.Find(LevelRig::KeyOf(1)).IsNull());
    ServerLevel& level = rig.Open(1);
    CHECK(server.TryAdd({.key = LevelRig::KeyOf(1)}).Error() == ErrorCode::AlreadyExists);
    const LevelMember extra = rig.MakeMember(0);
    const NetObjectDesc desc{.root = extra.Root()};
    CHECK(server.Register(level.id, 0, desc, rig.server.context).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(server.Register(level.id, 4, desc, rig.server.context).Error() ==
          ErrorCode::InvalidArgument);
    const NetServerLevelId old = level.id;
    rig.Shut(1);
    CHECK((server.Find(LevelRig::KeyOf(1)).IsNull() && !server.Publish(old)));
    CHECK(server
              .AddLate(old, {.entity = LevelRig::EntityOf(1, 100), .object = desc},
                       rig.server.context)
              .Error() == ErrorCode::InvalidArgument);
    server.Remove(old);
}

// 레벨에 놓인 객체의 번호로 새 객체를 만들라고 한다. 이어져 있든 버리는 중이든 틀린 것이다.
TEST(NetLevel_CreatingAPlacedObjectIsRefused) {
    ReplicationTypes types;
    for (const uint32 state : {0u, 1u, 2u}) {
        Listener listener(types);
        CHECK(Read(listener.rig, MakeRoster(1, {{.first = 1, .length = 2}})) == ErrorCode::None);
        if (state == 1) {
            listener.rig.Unload(1);
        } else if (state == 2) {
            // 닫은 뒤의 번호는 다시 쓸 수 있다.
            CHECK(Read(listener.rig, MakeClosed(1)) == ErrorCode::None);
        }

        ServerSide source(types, {.maxObjects = 16});
        auto connection = source.replication.AddConnection(0);
        const auto object = source.Make<reflection_fixture::ReplicatedWriter>();
        auto id = source.replication.Register({.root = object.Handle()}, source.context);
        REQUIRE((connection && id && id.Value().Index() == 1));
        source.Pass();
        TestPacket packet;
        WritePacket(source, connection.Value(), packet);
        CHECK(ReadPacket(listener.rig.client, packet.Body()) ==
              (state == 2 ? ErrorCode::None : ErrorCode::CorruptData));
        CHECK(listener.rig.client.host.spawned == (state == 2 ? 1u : 0u));
        CHECK(listener.rig.client.host.destroyed == 0);
    }
}

// 보고의 가운데에서 메모리가 모자라면 같은 메시지를 다시 넣는다. 앞의 항목을 두 번 치지 않는다.
TEST(NetLevel_ReportsResumeWhereTheyStopped) {
    ReplicationTypes types;
    SystemAllocator system;
    uint32 retries = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        rocks::test::NFailAllocator failing(system);
        const ScopedNetAllocatorOverride memory(failing);
        LevelRig rig(types);
        NetServerLevels& levels = rig.server.replication.Levels();
        const Made first = MakeReport({Loaded(1, 1), Loaded(2, 2)});
        CHECK(levels.ReadReport(rig.connection, first.View(), nullptr) ==
              NetFrameOutcome::Accepted);
        const Made second = MakeReport({{.serial = 1},
                                        Loaded(3, 1),
                                        Loaded(4, 4),
                                        Loaded(5, 5),
                                        Loaded(6, 6),
                                        Loaded(7, 7),
                                        {.serial = 2},
                                        Loaded(8, 2)});
        failing.FailOnAttempt(attempt);
        NetFrameOutcome outcome = levels.ReadReport(rig.connection, second.View(), nullptr);
        failed = failing.Attempts() >= attempt;
        if (outcome == NetFrameOutcome::Retry) {
            ++retries;
            outcome = levels.ReadReport(rig.connection, second.View(), nullptr);
        }

        CHECK(outcome == NetFrameOutcome::Accepted);
        for (const uint64 key : {1u, 2u, 4u, 5u, 6u, 7u}) {
            CHECK(rig.LinkOf(key) == NetLevelLink::Waiting);
        }
    }

    CHECK(retries != 0);
}

// 받는 쪽의 객체가 레벨의 것과 다르다.
TEST(NetLevel_HostErrorsDecideTheConnection) {
    ReplicationTypes types;
    {
        Listener listener(types);
        listener.rig.client.host.bindError = ErrorCode::TypeMismatch;
        CHECK(Read(listener.rig, MakeRoster(1, {{.first = 1, .length = 2}})) == ErrorCode::None);
        CHECK(listener.rig.client.replication.HasTypeMismatch());
    }

    {
        Listener listener(types);
        listener.rig.client.host.bindError = ErrorCode::AlreadyExists;
        CHECK(Read(listener.rig, MakeRoster(1, {{.first = 1, .length = 2}})) ==
              ErrorCode::CorruptData);
        CHECK(!listener.rig.client.replication.HasTypeMismatch());
    }

    for (const ErrorCode error : {ErrorCode::OutOfMemory, ErrorCode::Busy}) {
        Listener listener(types);
        // 둘째에서 실패하면 첫째도 되돌린다.
        listener.rig.client.host.onCallUser = &listener.rig.client.host;
        static ErrorCode next = ErrorCode::None;
        next = error;
        listener.rig.client.host.onCall = [](void* user, HostCall call, NetObjectId) noexcept {
            if (call == HostCall::Bind) {
                static_cast<RegistryHost*>(user)->bindError = next;
            }
        };
        const Made roster = MakeRoster(1, {{.first = 1, .length = 2}});
        CHECK(Read(listener.rig, roster) == ErrorCode::OutOfMemory);
        CHECK((listener.rig.client.host.bound == 1 && listener.rig.client.host.unbound == 1));
        CHECK(listener.rig.client.replication.ObjectCount() == 0);
        listener.rig.client.host.onCall = nullptr;
        listener.rig.client.host.bindError = ErrorCode::None;
        CHECK(Read(listener.rig, roster) == ErrorCode::None);
        CHECK(listener.rig.client.replication.ObjectCount() == 2);
        CHECK(listener.rig.StateOf(1) == NetClientLevelState::Bound);
    }
}

// 바꾼 메시지는 받아들이거나 거절한다. 어느 쪽이든 그 뒤에도 비울 수 있다.
TEST(NetLevel_RandomBytesAreSafe) {
    ReplicationTypes types;
    RandomStream random(71);
    LogCounter logs(types.allocator);
    uint32 accepted = 0;
    uint32 blocks = 0;
    for (uint32 round = 0; round < 1'500; ++round) {
        Listener listener(types);
        (void)listener.rig.Place(1, 1, 100);
        const Made sources[] = {MakeRoster(1, {{.first = 1, .length = 2}}),
                                MakeLate(1, 5, LevelRig::EntityOf(1, 100)), MakeClosed(1)};
        for (Made message : sources) {
            if (random.NextUInt32Below(3) != 0) {
                const uint32 bit =
                    random.NextUInt32Below(static_cast<uint32>(message.size) * NetBitsPerByte);
                message.bytes[bit / NetBitsPerByte] ^=
                    static_cast<uint8>(1u << (bit % NetBitsPerByte));
            }

            accepted += Read(listener.rig, message) == ErrorCode::None ? 1 : 0;
        }

        listener.rig.client.replication.Clear(listener.rig.client.context);
        CHECK(listener.rig.client.replication.ObjectCount() == 0);

        LevelRig server(types, {.maxObjects = 16});
        (void)server.Open(1, Listener::Two);
        Made report = round % 2 == 0 ? MakeReport({LoadedAs(1, 1, Listener::Two), Loaded(2, 2)})
                                     : MakeReport({LoadedAs(1, 1, Listener::Two), {.serial = 1}});
        const uint32 bit =
            random.NextUInt32Below(static_cast<uint32>(report.size) * NetBitsPerByte);
        report.bytes[bit / NetBitsPerByte] ^= static_cast<uint8>(1u << (bit % NetBitsPerByte));
        const NetFrameOutcome outcome = server.server.replication.Levels().ReadReport(
            server.connection, report.View(), nullptr);
        CHECK(outcome != NetFrameOutcome::Retry);
        server.Speak();
        blocks += server.down.Count() != 0 ? 1 : 0;
    }

    CHECK(blocks > 500);
    CHECK((accepted > 1'000 && accepted < 4'500));
}

} // namespace rocks::net::test::net_level_violation_tests_file
