#pragma once

#include "NetRpcEventTestSupport.h"
#include "NetRpcTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>

// RPC의 글을 보는 시험이 함께 쓰는 도구다(Docs/Design/GameNetworking 8.19절).
namespace rocks::net::test::rpc_text {

inline UniquePtr<StringBuilder<>> MakeText() noexcept {
    auto made = UniquePtr<StringBuilder<>>::TryMake(NetAllocator(), NetAllocator());
    CHECK(made);
    return Move(made.Value());
}

// 옮길 수 있는 글이다.
struct Text {
    bool Has(StringView word) const noexcept {
        return out.View().Contains(word);
    }

    UniquePtr<StringBuilder<>> held = MakeText();
    StringBuilder<>& out = *held;
};

// 서버의 net.object다.
inline Text ServerText(RpcEventBed& bed, NetObjectId object) noexcept {
    Text text;
    CHECK(bed.server.replication.DescribeObject(object, {}, bed.server.context, text.out));
    return text;
}

inline Text ClientText(ClientSide& client, NetObjectId object, uint64 nowNs) noexcept {
    Text text;
    CHECK(client.replication.DescribeObject(object, {.nowNs = nowNs}, text.out));
    return text;
}

} // namespace rocks::net::test::rpc_text
