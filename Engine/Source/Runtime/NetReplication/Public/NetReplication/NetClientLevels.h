#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetBitReader.h>
#include <NetReplication/NetLevelPlace.h>
#include <NetReplication/NetMessageSender.h>
#include <NetReplication/NetObjectHost.h>

namespace rocks::net {

class NetClientReplication;
struct NetValueContext;

// 명단의 구성원 하나다.
struct NetClientLevelMember {
    // 기본 부분의 타입이다. 권한 쪽의 등록과 같은 순서이고 루트가 앞이다. 비어 있으면 이쪽에서
    // 복제하지 못하는 것이다. 권한 쪽도 같으므로 끝난 것으로 온다.
    Span<const TypeId> parts{};
};

struct NetClientLevelDesc {
    // 두 쪽이 같은 레벨에 같은 값을 갖는다.
    Guid key{};
    // 로그에 쓴다.
    StringView name{};
    // 명단의 차례와 구성의 해시다.
    uint64 rosterHash = 0;
    Span<const NetClientLevelMember> members{};
    // 인스턴스로 올린 레벨이면 place가 그 자리다.
    bool placed = false;
    NetLevelPlace place{};
};

// 받는 쪽에서 레벨 하나가 어디까지 왔는지다.
enum class NetClientLevelState : uint8 {
    None,       // 없는 번호다
    Unreported, // 아직 알리지 않았다
    Waiting,    // 번호를 기다린다
    Bound,
    Closed,  // 권한 쪽이 닫았다. 객체는 지금 값으로 멈춰 있다
    Leaving, // 이쪽에서 내렸다. 권한 쪽의 확인을 기다린다
};

// 받는 쪽에서 레벨에 놓인 객체를 다룬다(Docs/Design/GameNetworking 6.51·6.54절). 올리고 내린 레벨을
// 권한 쪽에 알리고, 받은 번호를 이미 있는 객체에 잇는다(NetObjectHost::Bind). 내린 레벨의 번호로
// 오는 상태는 권한 쪽이 닫을 때까지 읽어서 버린다. NetClientReplication이 갖고 있다(Levels()).
//
// 사용 예:
//   // 레벨이 들어왔다
//   auto serial = replication.Levels().TryAdd(
//       {.key = key, .name = "Cell_1", .rosterHash = hash, .members = members});
//   ...
//   // 레벨이 없어진다. 객체가 회수되기 전이다
//   replication.Levels().Remove(serial.Value());
//   ...
//   // 수신 단계마다. settled는 지금 올릴 레벨을 다 올렸는지다
//   replication.Levels().SendReports(sender, settled);
//   while (const uint32 serial = replication.Levels().TakeReload()) { /* 내렸다 다시 올린다 */ }
class NetClientLevels {
public:
    explicit NetClientLevels(NetClientReplication& owner) noexcept;
    ROCKS_NETREPLICATION_API ~NetClientLevels();
    NetClientLevels(const NetClientLevels&) = delete;
    NetClientLevels& operator=(const NetClientLevels&) = delete;

    // 올린 레벨을 더한다. 내릴 때 쓸 것까지 모두 잡으므로 Remove는 실패하지 않는다. 번호를
    // 돌려준다. 1부터 늘기만 한다. 실패하면 아무것도 바뀌지 않으므로 나중에 다시 부른다. 게임 코드
    // 안에서 불러도 된다. 오류: 빈 key면 InvalidArgument, 부분의 타입이 표에 없으면 NotFound, 같은
    // key가 올라 있으면 AlreadyExists, 레벨이 너무 많으면 CapacityExceeded, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<uint32> TryAdd(const NetClientLevelDesc& desc) noexcept;

    // 레벨이 없어진다. 객체를 회수하기 전에 부른다. 받은 상태를 옮기는 도중(host나 통지를 받은 코드
    // 안)에 불러도 되고, 그때는 그 적용이 끝난 뒤에 번호를 버린다. 없는 번호면 아무것도 하지
    // 않는다.
    ROCKS_NETREPLICATION_API void Remove(uint32 serial) noexcept;

    // 알리지 않은 것을 자리가 있는 만큼 보낸다. 내린 것이 먼저다. settled로 처음 다 보낸 때에 한
    // 번, 알릴 것이 없어도 준비가 끝났다고 보낸다.
    ROCKS_NETREPLICATION_API void SendReports(NetMessageSender& sender, bool settled) noexcept;

    // SendReports가 준비가 끝났다고 보냈는지다. 그 뒤로 settled는 보지 않는다.
    bool HasSentReady() const noexcept {
        return readySent_;
    }

    // 권한 쪽이 다시 올리라고 한 레벨의 번호를 하나 꺼낸다. 없으면 0이다.
    ROCKS_NETREPLICATION_API uint32 TakeReload() noexcept;

    ROCKS_NETREPLICATION_API NetClientLevelState StateOf(uint32 serial) const noexcept;

    // TryAdd에 준 이름이다. 없는 번호면 비어 있다.
    ROCKS_NETREPLICATION_API StringView NameOf(uint32 serial) const noexcept;

    // 레벨마다 한 줄로 상태를 적는다(net.levels). 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> Describe(StringBuilderBase& out) const noexcept;

    // 확인을 기다리는 것까지 센다.
    usize Count() const noexcept {
        return levels_.Size();
    }

private:
    friend class NetClientReplication;

    struct Level {
        explicit Level(Allocator& allocator) noexcept
            : name(allocator), schemas(allocator), firstSchema(allocator), bound(allocator) {
        }

        Guid key{};
        String name;
        uint64 rosterHash = 0;
        NetLevelPlace place{};
        // 구성원마다의 기본 부분이다. firstSchema는 구성원의 수보다 하나 많다.
        Array<uint32> schemas;
        Array<uint32> firstSchema;
        // 이 레벨의 객체에 이은 자리다. 이미 다른 객체의 것이 된 자리도 있을 수 있다(Slot::level).
        Array<uint32> bound;
        uint32 serial = 0;
        uint32 nextMember = 0;
        uint64 waitedNs = 0;
        bool placed = false;
        bool reported = false;
        bool complete = false; // 명단의 번호를 다 받았다
        bool closed = false;
        bool removed = false;
        bool removing = false; // 지금 하는 적용이 끝나면 내린다
        bool unloadReported = false;
        bool reloadWanted = false;
        bool reloadAsked = false; // 권한 쪽이 다시 올리라고 한 적이 있다
        bool waitTold = false;
        bool closeTold = false;
        bool missingTold = false;

        uint32 MemberCount() const noexcept {
            return static_cast<uint32>(firstSchema.Size() - 1);
        }

        bool IsGone() const noexcept {
            return removed || removing;
        }
    };

    // 이을 객체 하나다.
    struct Binding {
        NetObjectId id{};
        NetPlacedObject placed{};
        uint64 partsHash = 0;
        Span<const uint32> schemas{};
    };

    // NetClientReplication이 부른다.

    // LevelBlock, LevelBlockClosed, LevelReload 하나의 종류 뒤다. 오류의 뜻은
    // NetClientReplication::ReadMessage와 같다.
    Result<void> Read(uint8 kind, NetBitReader& reader, const NetValueContext& context) noexcept;
    // 적용하는 동안 내린 레벨을 정리한다.
    void FinishRemovals() noexcept;
    // 번호를 오래 받지 못했거나 권한 쪽이 닫은 레벨을 한 번씩 알린다.
    void NoteWaits(uint64 nowNs) noexcept;
    void Clear() noexcept;

    Level* Find(uint32 serial) const noexcept;
    void Finish(Level& level) noexcept;
    void EraseFinished() noexcept;
    Result<void> ReadBlock(Level& level, NetBitReader& reader,
                           const NetValueContext& context) noexcept;
    Result<void> ReadRoster(Level& level, NetBitReader& reader, bool last,
                            const NetValueContext& context) noexcept;
    Result<void> ReadLate(Level& level, NetBitReader& reader,
                          const NetValueContext& context) noexcept;
    Result<void> ReadClosed(Level& level, const NetValueContext& context) noexcept;
    // runs_의 번호를 쓸 수 있게 한다. 앞에 쓰던 객체를 다 놓는다. 게임 코드가 돌 수 있다.
    // late면 그 객체를 앞 번호에서 놓는 일도 끝낸다.
    Result<void> PrepareSlots(const Level& level, const NetPlacedObject* late,
                              const NetValueContext& context) noexcept;
    Result<void> TryBind(Level& level, const Binding& binding) noexcept;
    void ReportUnbound(Level& level, const Binding& binding, ErrorCode error) noexcept;
    // 방금 TryBind한 자리를 되돌린다.
    void Undo(uint32 index) noexcept;
    void Tell(const Level& level, const NetPlacedObject& placed, NetMemberEnd end,
              const NetValueContext& context) noexcept;
    Result<void> TryGrowBound(Level& level) noexcept;
    // 이 객체가 지금 번호에 이어져 있는지다. 놓는 중인 것은 PrepareSlots가 먼저 끝냈다.
    bool IsBound(const Level& level, const NetPlacedObject& placed) const noexcept;

    NetClientReplication* owner_;
    Array<UniquePtr<Level>> levels_; // serial 순서다
    Array<NetLevelRun> runs_;
    Array<NetMemberEnd> ends_;
    Array<bool> asSaved_;
    Array<uint8> message_;
    uint32 lastSerial_ = 0;
    uint64 seenNs_ = 0;
    bool readySent_ = false;
    bool anyRemoving_ = false;
};

} // namespace rocks::net
