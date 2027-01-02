#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 레벨의 명단을 글로 쓰고 읽는 것과, 그것으로 쓴 보고다(Docs/Design/GameNetworking 7.58절).
namespace rocks::net::test {
namespace net_level_roster_tests_file {
namespace {

NetLevelRosterItem Item(uint64 key, StringView name) noexcept {
    NetLevelRosterItem item;
    item.key = Guid{0x4c56, key};
    CHECK(item.name.TryAssign(name));
    item.memberCount = static_cast<uint32>(key * 3);
    item.rosterHash = 0xFEDC'BA98'7654'3210 + key;
    return item;
}

void Fill(NetLevelRoster& roster) noexcept {
    roster.run = 0xFFFF'FFFF'FFFF'FFFE; // double에 담기지 않는다
    roster.worldNumber = 0xFFFF'FFFF;
    roster.sequence = 17;
    roster.isComplete = true;
    roster.waitingLevels = 3;
    NetLevelRosterItem first = Item(1, "Main");
    first.isPersistent = true;
    NetLevelRosterItem second = Item(2, "칸 \"둘\"\n\\");
    second.isPlaced = true;
    second.place = {.location = {1.0 / 3.0, -2.5e8, 0.0},
                    .rotation = {0.1, 0.2, 0.3, 0.927},
                    .scale = {1.0, 1e-3, 2.0}};
    REQUIRE(roster.levels.TryPushBack(Move(first)));
    REQUIRE(roster.levels.TryPushBack(Move(second)));
}

bool AreSame(const NetLevelRoster& left, const NetLevelRoster& right) noexcept {
    bool isSame = left.run == right.run && left.worldNumber == right.worldNumber &&
                  left.sequence == right.sequence && left.isComplete == right.isComplete &&
                  left.waitingLevels == right.waitingLevels &&
                  left.levels.Size() == right.levels.Size();
    for (usize index = 0; isSame && index < left.levels.Size(); ++index) {
        const NetLevelRosterItem& ours = left.levels[index];
        const NetLevelRosterItem& theirs = right.levels[index];
        isSame = ours.key == theirs.key && ours.name.View() == theirs.name.View() &&
                 ours.memberCount == theirs.memberCount && ours.rosterHash == theirs.rosterHash &&
                 ours.isPersistent == theirs.isPersistent && ours.isPlaced == theirs.isPlaced;
        for (usize axis = 0; axis < 3; ++axis) {
            isSame = isSame && ours.place.location[axis] == theirs.place.location[axis] &&
                     ours.place.scale[axis] == theirs.place.scale[axis];
        }

        for (usize part = 0; part < 4; ++part) {
            isSame = isSame && ours.place.rotation[part] == theirs.place.rotation[part];
        }
    }

    return isSame;
}

ErrorCode Read(StringView text) noexcept {
    NetLevelRoster roster;
    auto read = ReadNetLevelRoster(text, roster);
    return read ? ErrorCode::None : read.Error();
}

} // namespace

TEST(NetLevelRoster_ReadsWhatItWrote) {
    NetLevelRoster roster;
    Fill(roster);
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetLevelRoster(roster, text));
    NetLevelRoster read;
    REQUIRE(ReadNetLevelRoster(text.View(), read));
    CHECK(AreSame(roster, read));

    // 앞의 것이 남지 않는다.
    NetLevelRoster empty;
    text.Clear();
    REQUIRE(WriteNetLevelRoster(empty, text));
    REQUIRE(ReadNetLevelRoster(text.View(), read));
    CHECK(AreSame(empty, read));
}

// 서버가 올리는 레벨의 수에는 상한이 없다. 셀이 많은 월드의 명단도 읽혀야 한다.
TEST(NetLevelRoster_ReadsMoreThanOnePlayerLoads) {
    NetLevelRoster roster;
    for (uint64 key = 1; key <= NetMaxLoadedLevels + 1; ++key) {
        REQUIRE(roster.levels.TryPushBack(Item(key, "Cell")));
        roster.levels.Last().memberCount = 1;
    }

    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetLevelRoster(roster, text));
    NetLevelRoster read;
    REQUIRE(ReadNetLevelRoster(text.View(), read));
    CHECK(AreSame(roster, read));
}

TEST(NetLevelRoster_RefusesWrongText) {
    constexpr StringView Head = R"({"v":1,"run":"0000000000000001","world":1,"sequence":1,)"
                                R"("complete":true,"waiting":0,"levels":)";
    constexpr StringView Level =
        R"({"key":"00000000-0000-4c56-0000-000000000001","name":"A","members":1,)"
        R"("hash":"00000000000000ff","persistent":false})";
    constexpr StringView Later =
        R"({"key":"00000000-0000-4c56-0000-000000000002","name":"A","members":1,)"
        R"("hash":"00000000000000ff","persistent":false})";
    const auto with = [&](std::initializer_list<StringView> parts) noexcept {
        StringBuilder<> text(NetAllocator());
        CHECK(text.TryAppend(Head));
        for (const StringView part : parts) {
            CHECK(text.TryAppend(part));
        }

        CHECK(text.TryAppend("}"));
        return Read(text.View());
    };
    CHECK(with({"[]"}) == ErrorCode::None);
    CHECK(with({"[", Level, ",", Later, "]"}) == ErrorCode::None);
    CHECK(with({"[", Later, ",", Level, "]"}) == ErrorCode::CorruptData); // 차례가 다르다
    CHECK(with({"[", Level, ",", Level, "]"}) == ErrorCode::CorruptData);
    CHECK(with({"[1]"}) == ErrorCode::CorruptData);
    CHECK(with({"{}"}) == ErrorCode::CorruptData);
    CHECK(Read("") == ErrorCode::CorruptData);
    CHECK(Read("[]") == ErrorCode::CorruptData);
    CHECK(Read("{}") == ErrorCode::CorruptData);

    // 칸마다 하나씩 어긴다.
    const struct {
        StringView from;
        StringView to;
    } breaks[] = {
        {R"("v":1)", R"("v":2)"},
        {R"("run":"0000000000000001")", R"("run":"000000000000001")"},
        {R"("run":"0000000000000001")", R"("run":"000000000000000G")"},
        {R"("run":"0000000000000001")", R"("run":1)"},
        {R"("world":1)", R"("world":4294967296)"},
        {R"("world":1)", R"("world":-1)"},
        {R"("sequence":1)", R"("sequence":1.5)"},
        {R"("complete":true)", R"("complete":1)"},
        {R"("waiting":0)", R"("wait":0)"},
        {"00000000-0000-4c56-0000-000000000001", "00000000-0000-0000-0000-000000000000"},
        {"00000000-0000-4c56-0000-000000000001", "00000000"},
        {R"("name":"A")", R"("name":1)"},
        {R"("members":1)", R"("members":16777216)"},
        {R"("hash":"00000000000000ff")", R"("hash":255)"},
        {R"("persistent":false)", R"("persistent":null)"},
        {R"("persistent":false)", R"("persistent":false,"place":{})"},
        {R"("persistent":false)",
         R"("persistent":false,"place":{"location":[0,0],"rotation":[0,0,0,1],"scale":[1,1,1]})"},
    };
    StringBuilder<> good(NetAllocator());
    REQUIRE((good.TryAppend(Head) && good.TryAppend("[") && good.TryAppend(Level) &&
             good.TryAppend("]}")));
    REQUIRE(Read(good.View()) == ErrorCode::None);
    for (const auto& change : breaks) {
        const usize begin = good.View().Find(change.from);
        REQUIRE(begin != StringView::NotFound);
        StringBuilder<> bad(NetAllocator());
        REQUIRE(bad.TryAppend(StringView(good.View().Data(), begin)));
        REQUIRE(bad.TryAppend(change.to));
        const usize end = begin + change.from.ByteCount();
        REQUIRE(bad.TryAppend(StringView(good.View().Data() + end, good.View().ByteCount() - end)));
        CHECK(Read(bad.View()) == ErrorCode::CorruptData);
    }

    // 어디에서 잘려도 온전한 것으로 읽히지 않는다.
    for (usize bytes = 0; bytes < good.View().ByteCount(); ++bytes) {
        CHECK(Read(StringView(good.View().Data(), bytes)) == ErrorCode::CorruptData);
    }
}

TEST(NetLevelRoster_SurvivesAllocationFailure) {
    NetLevelRoster roster;
    Fill(roster);
    StringBuilder<> text(NetAllocator());
    REQUIRE(WriteNetLevelRoster(roster, text));
    rocks::test::NFailAllocator allocator(NetAllocator());
    const ScopedNetAllocatorOverride scope(allocator);
    bool isRead = false;
    for (uint64 attempt = 1; attempt < 200 && !isRead; ++attempt) {
        NetLevelRoster read;
        allocator.FailFromAttempt(attempt);
        auto done = ReadNetLevelRoster(text.View(), read);
        allocator.DisableFailure();
        isRead = static_cast<bool>(done);
        CHECK((isRead ? AreSame(roster, read) : done.Error() == ErrorCode::OutOfMemory));
    }

    CHECK(isRead);
}

// 서버가 내보낸 것만 key 순으로 나온다. 그것으로 쓴 보고를 서버가 같은 레벨로 받는다.
TEST(NetLevelRoster_ReportsAreTheServersOwn) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 256, .worldEpoch = 5});
    NetLevelPlace place;
    place.location[1] = 1234.5;
    rig.Open(9, {.members = 2, .hash = 0x99});
    rig.Open(3, {.members = 4, .place = &place});
    rig.Open(5, {.publish = false});
    rig.Open(7);
    rig.Shut(7);
    NetServerLevels& levels = rig.server.replication.Levels();
    Array<NetLevelRosterItem> listed(NetAllocator());
    REQUIRE(listed.TryPushBack(Item(1, "Old")));
    REQUIRE(levels.TryListPublished(listed));
    REQUIRE(listed.Size() == 2);
    CHECK(listed[0].key == LevelRig::KeyOf(3) && listed[1].key == LevelRig::KeyOf(9));
    CHECK(listed[0].isPlaced && listed[0].place.location[1] == 1234.5);
    CHECK(!listed[1].isPlaced && listed[1].memberCount == 2 && listed[1].rosterHash == 0x99);

    // 월드 번호는 하위 4 bit만 간다.
    constexpr uint32 World = 0x15;
    uint8 bytes[NetLevelReportBytes]{};
    uint32 serial = 0;
    for (const NetLevelRosterItem& level : listed) {
        NetBitWriter writer{Span<uint8>(bytes)};
        REQUIRE(WriteLevelLoadedReport(World, ++serial, level, writer));
        CHECK(levels.ReadReport(rig.connection, writer.View(), nullptr) ==
              NetFrameOutcome::Accepted);
        CHECK(levels.LinkOf(rig.connection, level.key) == NetLevelLink::Waiting);
    }

    CHECK(levels.MismatchOf(rig.connection) == nullptr && !levels.IsReady(rig.connection));
    NetBitWriter ready{Span<uint8>(bytes)};
    REQUIRE(WriteLevelsReadyReport(World, ready));
    CHECK(levels.ReadReport(rig.connection, ready.View(), nullptr) == NetFrameOutcome::Accepted);
    CHECK(levels.IsReady(rig.connection));
    NetBitWriter unload{Span<uint8>(bytes)};
    REQUIRE(WriteLevelUnloadedReport(World, 1, unload));
    CHECK(levels.ReadReport(rig.connection, unload.View(), nullptr) == NetFrameOutcome::Accepted);
    // 다른 월드의 것은 아무 일도 하지 않는다.
    NetBitWriter other{Span<uint8>(bytes)};
    REQUIRE(WriteLevelUnloadedReport(World + 1, 2, other));
    CHECK(levels.ReadReport(rig.connection, other.View(), nullptr) == NetFrameOutcome::Accepted);
    CHECK(levels.LinkOf(rig.connection, listed[1].key) == NetLevelLink::Waiting);

    uint8 small[8]{};
    NetBitWriter tooSmall{Span<uint8>(small)};
    CHECK(!WriteLevelLoadedReport(World, 3, listed[0], tooSmall));
}

TEST(NetLevelRoster_ReadsReloads) {
    // 읽지 않은 것은 가려지는 수로 남는다.
    constexpr uint32 Unread = 0xFFFF'FFFF;
    const auto read = [](std::initializer_list<uint8> bytes, uint32 world) noexcept {
        uint32 serial = 0;
        return ReadLevelReload(Span<const uint8>(bytes.begin(), bytes.size()), world, serial)
                   ? serial
                   : Unread;
    };
    constexpr uint8 Kind = NetLevelReloadMessageKind;
    CHECK(read({Kind, 5, 7, 0, 0, 0}, 0x15) == 7);
    CHECK(read({Kind, 5, 7, 0, 0, 0}, 0x16) == Unread);
    CHECK(read({Kind, 5, 0, 0, 0, 0}, 0x15) == Unread);
    CHECK(read({Kind, 5, 7, 0, 0}, 0x15) == Unread);
    CHECK(read({Kind, 5, 7, 0, 0, 0, 0}, 0x15) == Unread);
    CHECK(read({Kind, 0x15, 7, 0, 0, 0}, 0x15) == Unread);
    CHECK(read({NetLevelClosedMessageKind, 5, 7, 0, 0, 0}, 0x15) == Unread);
    CHECK(read({}, 0) == Unread);
}

} // namespace net_level_roster_tests_file
} // namespace rocks::net::test
