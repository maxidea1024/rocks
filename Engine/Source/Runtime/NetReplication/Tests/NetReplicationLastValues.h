#pragma once

#include "NetReplicationTestSupport.h"

namespace rocks::net::test {

// StopReplication 때 객체에 있던 값이다. 놓은 객체가 이 값으로 남았는지 본다. 서버가 담은 상태가
// 아니라 객체에서 바로 읽으므로, 마지막 값을 담는 일까지 함께 확인한다.
//
// 사용 예:
//   LastValues last(server, id, scope); // StopReplication 바로 앞에서
//   server.replication.StopReplication(id, server.context);
//   ...
//   CHECK(last.AreKeptBy(server, client, connection, allied)); // NetObjectHost::Detach 안에서
class LastValues {
public:
    LastValues(ServerSide& server, NetObjectId id, const TestScope& scope) noexcept;
    LastValues(const LastValues&) = delete;
    LastValues& operator=(const LastValues&) = delete;

    // 파괴를 요청한 뒤 끝낸 루트에는 쓰지 않는다. allied는 멈춘 뒤로 계속 Allies 그룹에 든
    // 연결인지다. 아니면 그 필드는 보지 않는다.
    bool AreKeptBy(ServerSide& server, ClientSide& client, uint32 connection,
                   bool allied) const noexcept;

    NetObjectId Id() const noexcept {
        return id_;
    }

private:
    // 강한 참조와 약한 참조가 든 필드의 대상 하나다. number는 함께 든 값(map의 키, 원소의 수)이다.
    struct Target {
        NetObjectReference object{};
        int32 number = 0;
    };

    struct Part {
        // 파괴를 요청한 부분이면 비어 있다. 객체를 읽을 수 없어 값은 비교하지 않는다.
        NetStateRef ref{};
        // 빠진 기본 subobject의 자리면 거짓이다.
        bool present = false;
    };

    NetStateStore store_;
    Array<Part> parts_;
    Array<Target> targets_;
    NetObjectId id_;
    uint32 owner_;
    uint32 controller_;
    StringView closed_;
};

} // namespace rocks::net::test
