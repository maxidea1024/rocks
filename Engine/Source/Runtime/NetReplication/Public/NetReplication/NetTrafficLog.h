#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 연결 하나에 보낸 레코드와 그 필드의 크기를 보낸 차례로 적어 두는
// 곳이다(Docs/Design/GameNetworking 6.43·7.35절). 연결의 패킷을 쓰는 작업은 여기에만 적고, 게임
// 스레드가 NetTrafficMeter::Take로 연결 순으로 더한다. 캡처의 쪽지(7.65절)도 frame을 닫은 뒤 여기서
// 필드의 자리를 읽는다. 둘 다 꺼져 있으면 아무것도 적지 않는다.
//
// 사용 예:
//   const usize before = log.FieldCount();
//   ... 필드를 쓸 때마다 log.AddField({.schema = schema, ...}) ...
//   log.DropFields(before);                                // 레코드를 되돌렸다
//   log.Commit({.connection = serial, ...}, log.FieldCount()); // 레코드를 보냈다
class ROCKS_NETREPLICATION_API NetTrafficLog {
public:
    // 보낸 레코드 하나다.
    struct Record {
        // 연결을 가리키는 수다. 다시 쓰지 않는다. 같은 번호를 다음 연결이 쓰기 때문이다.
        uint32 connection = 0;
        NetObjectId object{};
        uint32 schema = 0; // 루트의 것
        usize bits = 0;
        bool create = false;
    };

    // 필드 하나다.
    struct Field {
        uint32 schema = 0;
        uint32 field = 0;
        uint32 part = 0;  // NetObjectReference::part
        uint32 start = 0; // 쓴 버퍼의 첫 bit부터
        uint32 bits = 0;
    };

    NetTrafficLog() noexcept;

    // 끄면 비우고, 쪽지도 적지 않으면 메모리를 놓는다. 송신마다 불러도 된다.
    void SetOn(bool isOn) noexcept;

    bool IsEmpty() const noexcept {
        return records_.IsEmpty() && !isIncomplete_;
    }

    // 지금까지 적은 필드의 수다.
    usize FieldCount() const noexcept {
        return fields_.Size();
    }

    // 이제부터 쓰는 frame이나 메시지에 쪽지를 적을지다. 그때마다 부른다. Commit하지 않는 필드도
    // 적어 둔다.
    void BeginNotes(bool isOn) noexcept {
        hasNotes_ = isOn;
        isNoteLost_ = false;
    }

    // BeginNotes 뒤로 적지 못한 것이 있다. 쪽지를 쓰지 않는다.
    bool IsNoteLost() const noexcept {
        return isNoteLost_;
    }

    void AddField(const Field& field) noexcept;
    // 앞의 Commit 뒤로 적은 필드다. 자리는 FieldCount()와 같은 수로 센다.
    usize FirstOpenField() const noexcept {
        return committedFields_;
    }

    Span<const Field> Fields(usize first, usize end) const noexcept {
        return fields_.View().Slice(first, end - first);
    }

    // FieldCount()가 first이던 때로 되돌린다. 보낸 레코드의 것은 남긴다.
    void DropFields(usize first) noexcept;
    // 앞의 Commit 뒤로 fieldsEnd까지 적은 필드가 이 레코드의 것이다.
    void Commit(const Record& record, usize fieldsEnd) noexcept;

private:
    friend class NetTrafficMeter;

    struct Sent {
        Record record{};
        usize fieldsBegin = 0;
        usize fieldsEnd = 0;
    };

    void Clear() noexcept;

    Array<Sent> records_;
    Array<Field> fields_;
    usize committedFields_ = 0;
    bool isOn_ = false;
    bool hasNotes_ = false;
    bool isNoteLost_ = false;
    // 메모리가 없어 적지 못한 것이 있다.
    bool isIncomplete_ = false;
};

} // namespace rocks::net
