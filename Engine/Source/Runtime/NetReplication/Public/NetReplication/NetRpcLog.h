#pragma once

#include <Core/Text/StringView.h>
#include <NetReplication/NetReferenceCodec.h>
#include <NetReplication/NetRpc.h>

namespace rocks::net {

class NetRpcArguments;

// 로그 한 줄에 적을 것이다. 모르는 것은 비워 둔다.
struct NetRpcLogLine {
    StringView rpc{}; // "Door::Open"
    NetObjectReference object{};
    ObjectHandle handle{};  // object가 null일 때만 적는다. 아직 번호가 없는 객체다
    uint32 connection = 0;  // 0이면 적지 않는다
    StringView receivers{}; // "3 (number 17), 4 (number 2)". 받을 연결이 여럿인 부름이다
    bool hasSequence = false;
    uint16 sequence = 0;
    // 둘 다 있을 때만 인자를 적는다. references는 그 인자를 담거나 읽은 것이다.
    const NetRpcArguments* arguments = nullptr;
    NetReferenceCodec* references = nullptr;
};

// RPC의 부름과 버림과 실행을 한 줄씩 남긴다(net.debug.log_rpc, Docs/Design/GameNetworking 8.19절).
// 끈 동안은 아무것도 하지 않는다. 출시 빌드에서는 켤 수 없다.
//
// 사용 예:
//   log.BeginPass(settings.logRpc, nowNs); // 프레임마다
//   if (log.IsOn()) {
//       log.Write("runs:", {.rpc = rpc.FullName(), .object = target, .connection = 3});
//   }
class NetRpcLog {
public:
    // 1 s에 이만큼까지 쓴다. 넘은 것은 수만 적는다.
    static constexpr uint32 MaxLines = 200;
    static constexpr usize MaxArgumentBytes = 256;

    NetRpcLog() noexcept = default;
    NetRpcLog(const NetRpcLog&) = delete;
    NetRpcLog& operator=(const NetRpcLog&) = delete;
    // 쓰지 못한 수가 남았으면 쓴다.
    ROCKS_NETREPLICATION_API ~NetRpcLog();

    // nowNs는 줄지 않는다. 끄면 쓰지 못한 수를 바로 쓴다.
    ROCKS_NETREPLICATION_API void BeginPass(bool enabled, uint64 nowNs) noexcept;

    bool IsOn() const noexcept {
#if ROCKS_BUILD_RELEASE
        return false;
#else
        return enabled_;
#endif
    }

    // "RPC {what} {rpc} of object ..."로 쓴다. 꺼졌으면 쓰지 않는다. 글은 이때 만든다.
    ROCKS_NETREPLICATION_API void Write(StringView what, const NetRpcLogLine& line) noexcept;

    // "RPC {stage} ({why}): ..."로 쓴다.
    ROCKS_NETREPLICATION_API void WriteDrop(StringView stage, NetRpcDrop why,
                                            const NetRpcLogLine& line) noexcept;

private:
    void Flush() noexcept;

    bool enabled_ = false;
    uint32 written_ = 0;
    uint64 skipped_ = 0;
    uint64 windowNs_ = 0; // 이 1 s가 시작한 때다
};

} // namespace rocks::net
