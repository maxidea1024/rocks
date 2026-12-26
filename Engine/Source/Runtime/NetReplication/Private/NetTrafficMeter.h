#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>

namespace rocks::net {

// 1초 구간마다 무엇이 대역을 썼는지 잰다(Docs/Design/GameNetworking 6.43절 — net.top). 타입마다의
// 수는 언제나 누적 값의 차로 낸다. 객체와 필드는 자세히 재기로 한 구간에만 레코드마다 더한다.
//
// 사용 예:
//   meter.Advance(nowNs, traffic.View()); // 송신 패스마다
//   const usize fields = meter.PendingFields();
//   ... 필드를 쓸 때마다 meter.AddField(schema, field, bits) ...
//   meter.DropFields(fields);             // 되돌린 레코드
//   meter.Commit(record, first, count);   // 보낸 레코드
class ROCKS_NETREPLICATION_API NetTrafficMeter {
public:
    // 이보다 길어진 첫 Advance에서 구간을 닫는다.
    static constexpr uint64 WindowNs = 1'000'000'000;
    // 구간 하나에 따로 적는 (연결, 객체)와 (연결, 타입, 필드)의 수다. 넘은 것은 연결마다 한데
    // 더한다.
    static constexpr usize MaxEntries = 65'536;
    static constexpr usize MaxLines = 20;

    // 보낸 레코드 하나다.
    struct Record {
        // 연결을 가리키는 수다. 다시 쓰지 않는다. 같은 번호를 다음 연결이 쓰기 때문이다.
        uint32 connection = 0;
        NetObjectId object{};
        uint32 schema = 0; // 루트의 것
        usize bits = 0;
        bool create = false;
    };

    NetTrafficMeter() noexcept;

    // 한 번 부른다. 오류: OutOfMemory.
    Result<void> TryInitialize(uint32 schemas) noexcept;

    // 다음 구간부터 객체와 필드를 잴지다.
    void SetDetailed(bool detailed) noexcept {
        wanted_ = detailed;
    }

    // totals는 타입마다의 누적 수다. nowNs는 줄지 않는다.
    void Advance(uint64 nowNs, Span<const NetSchemaTraffic> totals) noexcept;

    // 이 구간에서 객체와 필드를 재는지다. 거짓이면 아래 넷은 아무것도 하지 않는다.
    bool IsDetailed() const noexcept {
        return current_.detailed;
    }

    usize PendingFields() const noexcept {
        return pending_.Size();
    }

    void AddField(uint32 schema, uint32 field, usize bits) noexcept;
    void DropFields(usize first) noexcept;
    // 적어 둔 필드의 [first, end)가 이 레코드의 것이다.
    void Commit(const Record& record, usize first, usize end) noexcept;

    // 마지막으로 닫은 구간을 쓴다. connection이 0이면 모두다. 오류: OutOfMemory, out의 것.
    Result<void> Describe(NetTrafficView view, uint32 connection, const NetSchemaTable& table,
                          StringBuilderBase& out) const noexcept;

private:
    enum class EntryKind : uint32 {
        Object,          // first = 객체 번호
        Field,           // first = 타입, second = 필드
        RecordHeader,    // first = 루트의 타입
        UnlistedObjects, // 자리가 없던 것의 합
        UnlistedFields,
    };

    struct Key {
        uint32 connection = 0;
        EntryKind kind = EntryKind::Object;
        uint32 first = 0;
        uint32 second = 0;

        friend constexpr bool operator==(const Key&, const Key&) noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept {
            return MixHash((uint64{key.connection} << 32 | key.first) ^
                           MixHash(uint64{static_cast<uint32>(key.kind)} << 32 | key.second));
        }
    };

    struct Entry {
        uint64 bits = 0;
        uint64 records = 0;
        uint64 creates = 0;
        uint32 schema = 0; // 객체의 타입
    };

    using Entries = HashMap<Key, Entry, KeyHash>;

    struct Window {
        Window() noexcept;

        Entries entries;
        Array<NetSchemaTraffic> schemas; // 이 구간의 몫이다. 닫을 때 채운다
        uint64 durationNs = 0;
        bool detailed = false;
        // 메모리가 없어 어디에도 더하지 못한 것이 있다.
        bool incomplete = false;
    };

    struct PendingField {
        uint32 schema = 0;
        uint32 field = 0;
        uint32 bits = 0;
    };

    // 한 줄이다.
    struct Line {
        Key key{};
        Entry entry{};
    };

    static constexpr bool IsUnlisted(EntryKind kind) noexcept {
        return kind == EntryKind::UnlistedObjects || kind == EntryKind::UnlistedFields;
    }

    void Add(const Key& key, const Entry& entry) noexcept;
    Result<void> DescribeSchemaTotals(const NetSchemaTable& table,
                                      StringBuilderBase& out) const noexcept;
    Result<void> DescribeEntries(NetTrafficView view, uint32 connection,
                                 const NetSchemaTable& table,
                                 StringBuilderBase& out) const noexcept;
    static bool IsBefore(const Line& left, const Line& right) noexcept;

    Window current_;
    Window closed_;
    // 구간을 시작할 때의 누적 수다.
    Array<NetSchemaTraffic> base_;
    // 아직 보내지 않은 레코드들의 필드다.
    Array<PendingField> pending_;
    uint64 startNs_ = 0;
    bool started_ = false;
    bool hasClosed_ = false;
    bool wanted_ = false;
};

} // namespace rocks::net
