#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 연결 하나에 보낸 레코드와 그 필드의 크기를 보낸 차례로 적어 두는
// 곳이다(Docs/Design/GameNetworking 6.43·7.35절). 연결의 패킷을 쓰는 작업은 여기에만 적고, 게임
// 스레드가 NetTrafficMeter::Take로 연결 순으로 더한다. 꺼져 있으면 아무것도 적지 않는다.
//
// 사용 예:
//   const usize before = log.FieldCount();
//   ... 필드를 쓸 때마다 log.AddField(schema, field, bits) ...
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

    NetTrafficLog() noexcept;

    // 끄면 비우고 메모리를 놓는다.
    void SetOn(bool isOn) noexcept;

    bool IsEmpty() const noexcept {
        return records_.IsEmpty() && !isIncomplete_;
    }

    // 지금까지 적은 필드의 수다.
    usize FieldCount() const noexcept {
        return fields_.Size();
    }

    void AddField(uint32 schema, uint32 field, usize bits) noexcept;
    // FieldCount()가 first이던 때로 되돌린다. 보낸 레코드의 것은 남긴다.
    void DropFields(usize first) noexcept;
    // 앞의 Commit 뒤로 fieldsEnd까지 적은 필드가 이 레코드의 것이다.
    void Commit(const Record& record, usize fieldsEnd) noexcept;

private:
    friend class NetTrafficMeter;

    struct Field {
        uint32 schema = 0;
        uint32 field = 0;
        uint32 bits = 0;
    };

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
    // 메모리가 없어 적지 못한 것이 있다.
    bool isIncomplete_ = false;
};

} // namespace rocks::net
