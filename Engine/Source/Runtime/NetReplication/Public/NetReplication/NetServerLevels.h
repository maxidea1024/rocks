#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <NetReplication/NetLevelPlace.h>
#include <NetReplication/NetServerLevelId.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetConnection.h>

namespace rocks::net {

struct NetLevelReportItem;
struct NetObjectTextOptions;

struct NetServerLevelDesc {
    // 두 쪽이 같은 레벨에 같은 값을 갖는다.
    Guid key{};
    // 로그에 쓴다.
    StringView name{};
    // 명단의 구성원 수와, 그 차례와 구성의 해시다.
    uint32 memberCount = 0;
    uint64 rosterHash = 0;
    // 이쪽이 모르는 타입이라 건너뛴 객체다. 해시가 다를 때 오류에 함께 적는다.
    uint32 skippedObjects = 0;
    // 모든 연결이 올리는 레벨이다(월드의 주 Level).
    bool persistent = false;
    // 인스턴스로 올린 레벨이면 place가 그 자리다.
    bool placed = false;
    NetLevelPlace place{};
};

// 실행 중에 복제를 켠 레벨의 객체다.
struct NetLateMemberDesc {
    static constexpr uint32 NotInRoster = 0xFFFF'FFFF;

    // 레벨 안에서 객체를 찾는 ID다.
    Guid entity{};
    // 기본 부분의 구성이다. 받는 쪽이 자기 것과 견준다.
    uint64 partsHash = 0;
    // 명단의 자리다.
    uint32 member = NotInRoster;
    NetObjectDesc object{};
};

// 연결 하나가 레벨 하나를 어디까지 아는지다(Docs/Design/GameNetworking 6.52절).
enum class NetLevelLink : uint8 {
    None,    // 보고받지 않았다
    Waiting, // 이쪽에 그 레벨이 없거나 아직 보내지 않았다
    Sending, // 보낸 번호가 다 도착했는지 모른다
    Open,
    Closing,
};

// 상대의 레벨이 이쪽의 것과 다르다. 연결을 ContentMismatch로 닫아야 한다.
struct NetLevelMismatch {
    Guid key{};
    uint32 serverMembers = 0;
    uint32 clientMembers = 0;
    uint64 serverHash = 0;
    uint64 clientHash = 0;
};

// 권한 쪽에서 레벨에 놓인 객체를 다룬다(Docs/Design/GameNetworking 6.50–6.53절). 두 쪽이 이미 갖고
// 있는 객체이므로 만들라고 보내지 않는다. 레벨을 올렸다고 보고한 연결에 명단 순의 번호를 보내고,
// 그것이 도착한 뒤에 구성원의 상태를 보낸다. NetServerReplication이 만들어 갖는다(Levels()).
//
// 객체의 설정을 바꾸고 끝내는 것은 다른 객체와 같다. 번호는 MemberId가 준다. 구성원은
// keepWhenOutOfScope가 언제나 참이다.
//
// 사용 예:
//   auto level = replication.Levels().TryAdd({.key = key, .name = "Cell_1", .memberCount = 2,
//                                             .rosterHash = hash});
//   auto door = replication.Levels().Register(level.Value(), 0, {.root = door.Handle()}, context);
//   replication.Levels().SkipMember(level.Value(), 1, NetMemberEnd::Destroyed); // 이미 없다
//   replication.Levels().Publish(level.Value());
//   ...
//   // LevelReport를 받으면
//   return replication.Levels().ReadReport(connection, message, stats);
//   // 송신 때마다, SendLargeRecords 앞에
//   replication.Levels().SendMessages(connection, sender, stats);
//   if (replication.Levels().MismatchOf(connection) != nullptr) { /* 연결을 닫는다 */ }
class NetServerLevels {
public:
    explicit NetServerLevels(NetServerReplication& owner) noexcept;
    ROCKS_NETREPLICATION_API ~NetServerLevels();
    NetServerLevels(const NetServerLevels&) = delete;
    NetServerLevels& operator=(const NetServerLevels&) = delete;

    // 구성원의 번호를 모두 잡는다. 아직 아무 연결에도 가지 않는다. 실패하면 아무것도 바뀌지 않는다.
    // 오류: 빈 key나 너무 많은 구성원이면 InvalidArgument, 같은 key가 있으면 AlreadyExists, 번호가
    // 모자라면 CapacityExceeded, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<NetServerLevelId>
    TryAdd(const NetServerLevelDesc& desc) noexcept;

    // 구성원 하나의 복제를 시작한다. 실패하면 그 구성원만 등록되지 않은 채 남으므로 다시 불러도
    // 된다. 오류: 옛 번호, 없는 구성원, 이미 등록했거나 끝난 구성원, origin이 있는 객체면
    // InvalidArgument, 그 밖은 NetServerReplication::Register와 같다.
    ROCKS_NETREPLICATION_API Result<void> Register(NetServerLevelId level, uint32 member,
                                                   const NetObjectDesc& desc,
                                                   const NetValueContext& context) noexcept;

    // 등록하지 않고 끝난 것으로 둔다. end는 None이 아니다. 옛 번호이거나 등록했거나 끝난 구성원이면
    // 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void SkipMember(NetServerLevelId level, uint32 member,
                                             NetMemberEnd end) noexcept;

    // 구성원을 모두 등록했거나 끝냈으면 연결에 보내기 시작하고 참이다. 앞에 뺀 같은 레벨을 아직
    // 내리지 않은 연결에는 내렸다 다시 올리라고 한다.
    ROCKS_NETREPLICATION_API bool Publish(NetServerLevelId level) noexcept;

    // 레벨이 없어진다. 등록이 모두 풀린다. 구성원의 끝을 하나씩 보내지 않는다. 번호는 알던 연결이
    // 모두 확인한 뒤에 다시 쓴다. 메모리를 쓰지 않는다. 옛 번호면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void Remove(NetServerLevelId level) noexcept;

    // 없으면 null이다. 뺀 것은 없는 것이다.
    ROCKS_NETREPLICATION_API NetServerLevelId Find(const Guid& key) const noexcept;

    // 등록해서 살아 있는 구성원의 번호다. 아니면 null이다.
    ROCKS_NETREPLICATION_API NetObjectId MemberId(NetServerLevelId level,
                                                  uint32 member) const noexcept;

    // 실행 중에 복제를 켠 객체다. 명단에 있던 것이면 앞의 복제가 Detached로 끝났어야 한다. 실패하면
    // 아무것도 바뀌지 않는다. 오류: 아직 복제하면 AlreadyExists, 파괴로 끝냈거나 옛 번호면
    // InvalidArgument, 그 밖은 NetServerReplication::Register와 같다.
    ROCKS_NETREPLICATION_API Result<NetObjectId> AddLate(NetServerLevelId level,
                                                         const NetLateMemberDesc& desc,
                                                         const NetValueContext& context) noexcept;

    // 지금 복제하지 않는 객체가 없어졌다. 받는 쪽에서도 없앤다. 저장에서 이미 없어졌거나, 앞의
    // 복제가 Detached로 끝난 뒤에 없어진 것이다. member는 명단의 자리다(NetLateMemberDesc와 같다).
    // 실패하면 아무것도 바뀌지 않는다. 오류: 아직 복제하거나 이미 파괴로 끝냈으면 AlreadyExists,
    // 옛 번호, 빈 ID, 다른 자리면 InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void>
    AddEndedLate(NetServerLevelId level, const Guid& entity,
                 uint32 member = NetLateMemberDesc::NotInRoster) noexcept;

    // LevelReport 하나를 처리한다. Retry면 같은 메시지를 다시 넣는다. 반영한 곳 다음부터 잇는다.
    // 다른 월드의 것은 버리고 Accepted다.
    ROCKS_NETREPLICATION_API NetFrameOutcome ReadReport(uint32 connection,
                                                        Span<const uint8> message,
                                                        NetStatBlock* stats) noexcept;

    // key의 레벨을 이쪽과 같은 내용으로 serial번째로 올렸다는 LevelReport를 적는다. 콘텐츠 없이
    // 접속하는 봇이 낸다(7.34절). 내보낸 레벨이 아니거나 자리가 모자라면 거짓이다.
    ROCKS_NETREPLICATION_API bool WriteMatchingReport(const Guid& key, uint32 serial,
                                                      NetBitWriter& writer) const noexcept;

    // serial번째로 올린 레벨을 내렸다는 LevelReport를 적는다. 자리가 모자라면 거짓이다.
    ROCKS_NETREPLICATION_API bool WriteUnloadReport(uint32 serial,
                                                    NetBitWriter& writer) const noexcept;

    // 보낼 메시지를 자리가 있는 만큼 넣는다. 남은 것은 다음에 부를 때 잇는다. BeginPass 뒤에
    // 부른다.
    ROCKS_NETREPLICATION_API void SendMessages(uint32 connection, NetMessageSender& sender,
                                               NetStatBlock* stats) noexcept;

    // 이 연결이 지금 올릴 레벨을 모두 보고했는지다.
    ROCKS_NETREPLICATION_API bool IsReady(uint32 connection) const noexcept;

    // 이 연결에 보낼 메시지가 남았는지다. 거짓이면 번호를 보낼 수 있는 레벨은 모두 보냈고, 그
    // 도착은 아직 모를 수 있다. 상대가 올렸지만 이쪽에 없는 레벨은 세지 않는다. SendMessages 뒤에
    // 묻는다.
    ROCKS_NETREPLICATION_API bool HasUnsent(uint32 connection) const noexcept;

    // null이 아니면 이 연결에는 더 보내지 않는다. 연결이 있는 동안 유효하다.
    ROCKS_NETREPLICATION_API const NetLevelMismatch* MismatchOf(uint32 connection) const noexcept;

    // 이 연결이 가장 뒤에 올린 것의 상태다.
    ROCKS_NETREPLICATION_API NetLevelLink LinkOf(uint32 connection, const Guid& key) const noexcept;

    // 레벨마다 구성원의 수와, 연결마다의 상태를 적는다(net.levels). options.connection이 0이면 아직
    // 열리지 않은 연결만 적는다. label과 nowNs는 보지 않는다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> Describe(const NetObjectTextOptions& options,
                                                   StringBuilderBase& out) const noexcept;

    // 연결에 보내기 시작한(Publish) 레벨의 수다.
    uint32 PublishedCount() const noexcept {
        return publishedCount_;
    }

private:
    friend class NetServerReplication;

    // Slot::entry에 이 bit가 서면 Level::lates의 자리다.
    static constexpr uint32 LateEntry = uint32{1} << 31;

    struct Member {
        uint32 index = 0; // 복제의 자리다
        uint32 late = 0;  // Level::lates의 자리 + 1이다
        // 마지막 끝이다. 추가 block으로 다시 켰다 끝낸 것도 여기 적는다.
        NetMemberEnd end = NetMemberEnd::None;
        bool registered = false;
    };

    // 실행 중에 복제를 켠 객체다. 레벨이 있는 동안 남는다.
    struct Late {
        Guid entity{};
        uint64 partsHash = 0;
        // 켜고 끝낼 때마다 오른다. 1부터다.
        uint32 revision = 0;
        // 마지막에 켰을 때의 자리다. 끝난 뒤에 파괴로 바꿨으면 0이다.
        uint32 index = 0;
        uint32 member = NetLateMemberDesc::NotInRoster;
        NetMemberEnd end = NetMemberEnd::None;
    };

    struct Level {
        explicit Level(Allocator& allocator) noexcept
            : name(allocator), members(allocator), lates(allocator), lateOf(allocator) {
        }

        Guid key{};
        String name;
        uint64 rosterHash = 0;
        NetLevelPlace place{};
        Array<Member> members;
        Array<Late> lates;
        HashMap<Guid, uint32> lateOf;
        uint32 serial = 0;
        uint32 skippedObjects = 0;
        uint32 unregistered = 0;
        // 이 번호를 보냈고 아직 닫음을 확인하지 않은 항목의 수다.
        uint32 holders = 0;
        bool placed = false;
        bool persistent = false;
        bool published = false;
        bool removed = false;
        // 이 레벨을 기다려 주는 연결이 있을 수 있다(Peer::awaited).
        bool isAwaited = false;
        bool hasWaitStart = false;
        NetWatchedTime waitStart{};
    };

    // 연결이 추가 block 하나에 관해 들은 것이다.
    struct HeardLate {
        uint32 revision = 0; // 여기까지 들었다
        // 이 연결이 아는 자리다. 닫는 중이면 닫음이 도착할 때까지 놓지 않으려고 쥔 자리다.
        uint32 index = 0;
    };

    // 연결이 올렸다고 한 레벨 하나다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : heard(allocator) {
        }

        Guid key{};
        uint64 rosterHash = 0;
        NetLevelPlace place{};
        Array<HeardLate> heard; // Level::lates의 순서다
        uint32 serial = 0;
        uint32 memberCount = 0;
        uint32 level = 0; // 번호를 보낸 레벨이다
        uint32 nextMember = 0;
        uint32 linkTick = 0; // link가 이렇게 된 서버 tick이다
        NetLevelLink link = NetLevelLink::Waiting;
        bool placed = false;
        bool dirty = true; // 보낼 것이 있을 수 있다
        bool rosterSent = false;
        bool told = false; // 명단이나 추가 block을 하나라도 넣었다
        bool unloaded = false;
        bool closeSent = false;
        bool closeDelivered = false;
        bool reloadWanted = false;
        bool reloadSent = false;
        bool finished = false; // 지울 것이다(EraseEntry)
    };

    enum class MessageKind : uint8 {
        Roster, // 마지막 조각
        Late,
        Closed,
    };

    // 도착을 기다리는 메시지다.
    struct SentMessage {
        uint32 sequence = 0;
        uint32 serial = 0;
        uint32 late = 0;
        MessageKind kind = MessageKind::Roster;
    };

    struct Peer {
        explicit Peer(Allocator& allocator) noexcept
            : entries(allocator), serialOf(allocator), awaited(allocator), byKey(allocator),
              sent(allocator), toldPlaces(allocator) {
        }

        Array<Entry> entries; // serial 순서다. 끝난 것이 섞여 있다
        usize finishedCount = 0;
        // levels_의 자리마다, 그 번호를 보냈고 닫지 않은 항목의 serial이다.
        Array<uint32> serialOf;
        // levels_의 자리마다, 이쪽이 새로 올린 것을 상대가 올릴 때까지 기다려 주는 중인지다.
        Array<bool> awaited;
        // 상대가 올려 둔 레벨의 serial이다.
        HashMap<Guid, uint32> byKey;
        Array<SentMessage> sent;
        // 다른 자리에 올렸다고 알린 레벨이다.
        Array<Guid> toldPlaces;
        NetLevelMismatch mismatch{};
        uint32 lastSerial = 0;
        // Retry로 멈춘 보고에서 이미 반영한 항목의 수다.
        uint32 appliedItems = 0;
        bool ready = false;
        bool mismatched = false;
        bool dirty = false;
    };

    // NetServerReplication이 부른다.

    // 이 번호의 연결을 다룰 자리를 만든다.
    Result<void> TryAddPeer(uint32 connection) noexcept;
    // 기록을 모두 잊은(Forget) 뒤에 부른다.
    void RemovePeer(uint32 connection) noexcept;
    // 구성원의 복제가 끝난다. 연결에 알리기 전에 부른다.
    void NoteEnd(uint32 index, NetMemberEnd end) noexcept;
    // 연결이 이 자리를 잊는다. 자리를 놓기 전에 부른다.
    void NoteForgotten(uint32 connection, uint32 index) noexcept;
    void OnMessageDelivered(uint32 connection, uint32 sequence) noexcept;
    bool IsSettled(uint32 connection) const noexcept;
    bool IsPersistent(uint32 level) const noexcept;
    void ReportStats(NetStatBlock& stats) const noexcept;
    // 연결이 levels를 모두 갖고 있는가(7.20절). 내보내지 않은 것은 세지 않는다. isKept면 기다려
    // 주는 것도 갖고 있는 것으로 친다.
    bool HasCells(uint32 connection, Span<const NetServerLevelId> levels,
                  bool isKept) const noexcept;
    // HasCells를 거짓으로 만드는 레벨인가.
    bool IsMissing(Peer& peer, NetServerLevelId id, bool isKept) const noexcept;
    // 기다려 주는 시간이 지난 레벨을 그만 기다린다. 판정 앞에 부른다.
    void AdvanceWaits(NetWatchedTime watched) noexcept;

    // 상대가 이 레벨을 올려 두었고 이쪽이 닫지 않았다. 번호를 다 받았는지는 보지 않는다.
    static bool Holds(Peer& peer, const Guid& key) noexcept;
    // 내보낸 레벨의 번호다. 없으면 0이다.
    uint32 PublishedNumber(const Guid& key) const noexcept;
    // 연결이 가진 셀이 바뀌었다. 다음 판정을 처음부터 한다.
    void NoteCells(uint32 connection) noexcept;

    Level* LevelOf(NetServerLevelId id) const noexcept;
    Peer* PeerOf(uint32 connection) const noexcept;
    static Entry* FindEntry(Peer& peer, uint32 serial) noexcept;
    // 이 레벨의 번호를 보냈고 닫지 않은 항목이다.
    static Entry* OpenEntry(Peer& peer, uint32 level) noexcept;
    // 두 쪽이 다 내린 항목을 지운다. 표시만 하고, 절반이 그러면 한꺼번에 걷어 낸다. 항목을 가리키던
    // 포인터는 그 뒤에 쓰지 않는다.
    static void EraseEntry(Peer& peer, Entry& entry) noexcept;
    Result<void> TryTakeSlots(uint32 number, Level& level, uint32 count) noexcept;
    void TryRelease(uint32 number) noexcept;
    void MarkDirty(uint32 number) noexcept;
    void SetLink(Entry& entry, NetLevelLink link) noexcept;
    // 글로 쓴다(NetServerLevelsText.cpp).
    void AppendEntry(StringBuilderBase& out, uint32 shown, const Entry& entry) const noexcept;
    void DescribeLevel(const Level& level, StringBuilderBase& out) const noexcept;
    // 레벨에 놓인 것이면 그 레벨과 자리, 보내는 까닭을 적는다(net.object).
    void DescribeMember(uint32 index, StringBuilderBase& out) const noexcept;
    // 갖고 있지 않아 HasCells를 거짓으로 만드는 것이다. 글은 줄을 끝내지 않는다.
    void AppendMissingCells(StringBuilderBase& out, uint32 connection,
                            Span<const NetServerLevelId> levels, bool isKept) const noexcept;
    // 레벨마다 이 연결이 갖고 있는지다. 줄을 끝낸다.
    void DescribeCells(StringBuilderBase& out, uint32 connection,
                       Span<const NetServerLevelId> levels) const noexcept;
    void AppendCell(StringBuilderBase& out, uint32 connection, NetServerLevelId id) const noexcept;
    bool IsOpen(uint32 connection, uint32 level) const noexcept;
    StringView LinkTextOf(uint32 connection, uint32 level) const noexcept;
    // 상대의 것과 견준다. 다르면 mismatch를 적는다.
    static void Compare(Peer& peer, const Entry& entry, const Level& level) noexcept;
    static bool IsSamePlace(const Entry& entry, const Level& level) noexcept;
    // 항목 하나짜리 보고다.
    bool WriteReport(const NetLevelReportItem& item, NetBitWriter& writer) const noexcept;

    // 메시지다(NetServerLevelMessages.cpp).

    NetFrameOutcome ApplyItem(uint32 connection, Peer& peer, const NetLevelReportItem& item,
                              NetStatBlock* stats) noexcept;
    void Close(uint32 connection, Peer& peer, Entry& entry) noexcept;
    // 아무것도 넣지 않은 항목이 서버의 레벨을 놓고 다시 기다린다.
    void Unopen(Peer& peer, Entry& entry) noexcept;
    // 닫음이 도착했거나 끊겼다. 닫는 동안 쥔 자리를 놓는다.
    void FinishClosed(Entry& entry) noexcept;
    // 넣지 못해 멈춰야 하면 거짓이다.
    // tracked면 도착했을 때 알게 적어 둔다.
    bool Send(Peer& peer, const NetBitWriter& writer, const SentMessage* tracked,
              NetMessageSender& sender) noexcept;
    bool SendClosed(Peer& peer, Entry& entry, NetMessageSender& sender) noexcept;
    bool SendReload(Peer& peer, Entry& entry, NetMessageSender& sender,
                    NetStatBlock* stats) noexcept;
    bool SendRoster(uint32 connection, Peer& peer, Entry& entry, NetMessageSender& sender) noexcept;
    bool SendPiece(uint32 connection, Peer& peer, Entry& entry, uint32 number,
                   NetMessageSender& sender) noexcept;
    bool SendLates(uint32 connection, Peer& peer, Entry& entry, NetMessageSender& sender,
                   NetStatBlock* stats) noexcept;
    void WriteLate(const Entry& entry, const Late& late, NetBitWriter& writer) const noexcept;
    void Start(uint32 connection, Peer& peer, Entry& entry, uint32 number) noexcept;

    NetServerReplication* owner_;
    Array<UniquePtr<Level>> levels_; // 번호 - 1의 자리다
    HashMap<Guid, uint32> byKey_;    // 빼지 않은 레벨의 번호다
    Array<UniquePtr<Peer>> peers_;   // 연결 번호 - 1의 자리다
    Array<uint8> message_;
    Array<NetLevelRun> runs_;
    NetWatchedTime watched_{}; // 마지막 AdvanceWaits가 받은 때다
    uint32 lastSerial_ = 0;
    uint32 publishedCount_ = 0;
    // Waiting이거나 Sending인 항목의 수다.
    uint32 pendingLinks_ = 0;
};

} // namespace rocks::net
