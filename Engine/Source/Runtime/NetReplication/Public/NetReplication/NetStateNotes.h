#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 캡처의 쪽지에서 본 하나다(Docs/Design/GameNetworking 7.65절). 안의 것에는 자기를 담은 레코드와
// 부분의 것도 채워 준다.
enum class NetNoteKind : uint8 {
    Record, // 상태 레코드 하나
    Part,   // 그 뒤의 필드와 RPC가 이 부분의 것이다. 자리는 없다
    Field,
    Rpc, // 레코드 밖에도 있다(클라이언트의 frame, 메시지로 간 것)
};

enum class NetNotedAction : uint8 {
    Create,
    Update,
    Destroy,
};

struct NetStateNote {
    // 타입이나 부분을 모른다.
    static constexpr uint32 Unknown = NumericLimits<uint32>::Max();

    NetNoteKind kind = NetNoteKind::Record;
    // 내용의 첫 bit에서의 자리와 길이다. 내용은 frame이면 머리 뒤, 메시지면 첫 byte부터다.
    uint32 start = 0;
    uint32 bits = 0;

    NetObjectId object{};
    // Record면 루트의, 나머지는 그 부분의 타입 번호다(NetSchemaTable). 이름은 NetSchemaNames에
    // 있다.
    uint32 schema = Unknown;
    uint32 part = Unknown; // NetObjectReference::part

    NetNotedAction action = NetNotedAction::Update;
    // 조종하는 연결에 쓴 것이다. 예측 필드를 그 정밀도로 실었다.
    bool isController = false;

    // 필드 번호나 타입 안의 RPC 번호다.
    uint32 number = 0;
    bool isReliable = false;
    // 내용이 없는 빈 순번이다. 번호도 타입도 부분도 없다.
    bool isEmpty = false;
    // 레코드 밖의 것이다.
    bool isLoose = false;
};

// 쪽지를 적는다. 부르는 차례가 본문에 놓인 차례여야 한다. 메모리가 없으면 HasFailed가 참이고 그
// 쪽지는 쓰지 않는다.
//
// 사용 예:
//   NetStateNoteWriter notes(bytes);
//   notes.AddRecord({.start = 41, .bits = 200, .object = id, .schema = 3});
//   notes.AddPart(0, 3);
//   notes.AddField(7, start, bits);
//   if (!notes.HasFailed()) { packet.AddNote(bytes.View()); }
class ROCKS_NETREPLICATION_API NetStateNoteWriter {
public:
    explicit NetStateNoteWriter(Array<uint8>& out) noexcept : out_(out) {
    }

    // kind는 보지 않는다.
    void AddRecord(const NetStateNote& record) noexcept;
    void AddPart(uint32 part, uint32 schema) noexcept;
    void AddField(uint32 number, uint32 start, uint32 bits) noexcept;
    // isLoose면 객체를, isEmpty가 아니면 부분과 타입을 함께 적는다. 레코드 안의 것은 앞의 AddPart가
    // 정한 부분과 다를 때만 AddPart를 대신 적는다.
    void AddRpc(const NetStateNote& rpc) noexcept;

    bool HasFailed() const noexcept {
        return hasFailed_;
    }

private:
    void Put(uint8 value) noexcept;
    void PutNumber(uint32 value) noexcept;
    void PutObject(NetObjectId object) noexcept;
    void PutSchema(uint32 schema) noexcept;

    Array<uint8>& out_;
    uint32 cursor_ = 0;    // 레코드 안에서 앞 항목의 끝
    uint32 recordEnd_ = 0; // 앞 레코드의 끝. 레코드 밖의 RPC도 센다
    uint32 nextField_ = 0;
    uint32 part_ = NetStateNote::Unknown;
    uint32 schema_ = NetStateNote::Unknown;
    bool hasFailed_ = false;
};

// 쪽지를 차례로 읽는다. 믿을 수 없는 파일의 것도 읽는다. 내용 밖을 가리키거나, 겹치거나, 레코드를
// 벗어나는 것은 틀린 것이다.
//
// 사용 예:
//   NetStateNoteReader notes(note, frame.content.Size() * NetBitsPerByte);
//   NetStateNote item;
//   while (notes.Next(item)) { Show(item); }
//   if (notes.HasFailed()) { ... }
class ROCKS_NETREPLICATION_API NetStateNoteReader {
public:
    NetStateNoteReader(Span<const uint8> notes, usize contentBits) noexcept
        : rest_(notes), contentBits_(contentBits) {
    }

    // 더 없거나 틀렸으면 거짓이다.
    bool Next(NetStateNote& note) noexcept;

    bool HasFailed() const noexcept {
        return hasFailed_;
    }

private:
    uint8 Take() noexcept;
    uint32 TakeNumber() noexcept;
    NetObjectId TakeObject() noexcept;
    uint32 TakeSchema() noexcept;
    // from에서 gap만큼 뒤의 bits가 end 안에 있으면 note에 적는다.
    void Place(NetStateNote& note, uint64 from, uint32 gap, uint32 bits, uint64 end) noexcept;
    void ReadField(uint8 tag, NetStateNote& note) noexcept;
    void ReadRecord(uint8 flags, NetStateNote& note) noexcept;
    void ReadPart(uint8 flags, NetStateNote& note) noexcept;
    void ReadRpc(uint8 flags, NetStateNote& note) noexcept;

    Span<const uint8> rest_;
    uint64 contentBits_;
    NetStateNote record_{};
    uint64 cursor_ = 0;
    uint64 recordEnd_ = 0;
    uint64 nextField_ = 0;
    bool hasRecord_ = false;
    bool hasFailed_ = false;
};

} // namespace rocks::net
