#pragma once

#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {

// 호출 하나의 대상이다. drop이 None이면 type과 root가 있다.
struct NetRpcOutbox::Target {
    NetRpcDrop drop = NetRpcDrop::None;
    // 아직 등록하지 않았으면 null이다.
    NetObjectReference reference{};
    SharedPtr<const NetTypeSchema> type;
    ObjectHandle root;
    // 받을 연결이 정해졌다. 아니면 쥔다.
    bool ready = false;
    // 등록했고 처음 상태를 담았다. ready가 아니면 판정을 기다리지만, 이미 받는 연결이 있을 수
    // 있다.
    bool captured = false;
    // root가 captured다. captured가 거짓이면 이 부분만 아직 등록되지 않았다.
    bool rooted = false;
};

} // namespace rocks::net
