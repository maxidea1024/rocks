#pragma once

#include "NetRpcEventTestSupport.h"
#include "NetRpcTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcMeter.h>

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

inline Text RpcText(const NetRpcMeter& meter, StringView name, usize maxLines = 40) noexcept {
    Text text;
    CHECK(meter.Describe(name, text.out, nullptr, nullptr, maxLines));
    return text;
}

// 이 설정이면 신뢰 RPC가 하나도 돌지 못한다. 받는 것은 막지 않는다.
inline NetRpcSettings NeverRuns() noexcept {
    return {.maxPerSecond = 0.001, .maxBytesPerSecond = 0.001};
}

// 막힘 경고에 드는 글이다.
inline constexpr StringView Stuck = "have not moved for";

// text에 있는 word의 수다.
inline usize CountOf(StringView text, StringView word) noexcept {
    usize count = 0;
    for (usize at = 0; at + word.ByteCount() <= text.ByteCount(); ++at) {
        count += StringView(text.Data() + at, word.ByteCount()) == word ? 1 : 0;
    }

    return count;
}

// 로그를 모은다. 볼 때마다 비운다.
struct Heard {
    explicit Heard(ReplicationTypes& types) noexcept
        : text(types.allocator), logs(types.allocator, &text) {
    }

    // 앞에 부른 뒤로 word가 나온 수다.
    usize Take(StringView word) noexcept {
        const usize count = CountOf(text.View(), word);
        text.Clear();
        return count;
    }

    String text;
    LogCounter logs;
};

} // namespace rocks::net::test::rpc_text
