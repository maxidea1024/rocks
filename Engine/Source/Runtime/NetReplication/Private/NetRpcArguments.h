#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks {
class FunctionCall;
} // namespace rocks

namespace rocks::net {

// RPC 하나의 인자를 양자화한 상태다. 문자열과 컨테이너의 블록을 가지며, 없앨 때 돌려준다. schema는
// 이것보다 오래 살아야 한다.
//
// 사용 예:
//   NetRpcArguments arguments;
//   StringView failed;
//   if (auto taken = arguments.TryCapture(rpc, values, context, failed); !taken) { ... }
//   arguments.Write(writer, context);
//   ...
//   NetRpcArguments received;
//   if (auto read = received.TryRead(rpc, reader, context); !read) { return read; }
//   received.Store(call, context); // call.Prepare() 뒤에
class ROCKS_NETREPLICATION_API NetRpcArguments {
public:
    NetRpcArguments() noexcept;
    ~NetRpcArguments();
    // 옮긴 뒤의 other는 없애기만 한다.
    NetRpcArguments(NetRpcArguments&& other) noexcept;
    NetRpcArguments(const NetRpcArguments&) = delete;
    NetRpcArguments& operator=(const NetRpcArguments&) = delete;

    // 매개변수마다의 값(NetRpcSink::Submit)을 담는다. 한 번 부른다. 오류: NetSchema::Quantize의
    // 것. 값 때문에 실패하면 failed에 그 매개변수의 이름을 둔다.
    Result<void> TryCapture(const NetRpcSchema& rpc, Span<const void* const> values,
                            const NetValueContext& context, StringView& failed) noexcept;
    // 상대가 보낸 것을 담는다. 한 번 부른다. 오류: NetSchema::Read의 것.
    Result<void> TryRead(const NetRpcSchema& rpc, NetBitReader& reader,
                         const NetValueContext& context) noexcept;

    void Write(NetBitWriter& writer, const NetValueContext& context) const noexcept;

    // "(speed: 2.5, by: #12.3)"을 붙인다. 괄호 안은 maxBytes쯤에서 자른다. references는 이것을
    // 담거나 읽은 것이다.
    void Describe(NetReferenceCodec& references, usize maxBytes,
                  StringBuilderBase& out) const noexcept;

    // 준비한 call의 칸에 푼다. 오류: NetSchema::Dequantize의 것. 다시 불러도 된다.
    Result<void> Store(FunctionCall& call, const NetValueContext& context) const noexcept;

private:
    Result<void> TryOpen(const NetRpcSchema& rpc) noexcept;
    Span<uint8> State() noexcept;
    Span<const uint8> State() const noexcept;

    const NetSchema* schema_ = nullptr;
    Array<uint64> cells_;
};

// 인자를 쓸 자리다. 신뢰 RPC면 큰 인자(8.17절)까지 들어간다. scratch는 그만큼 늘어난 채 남는다.
// 오류: OutOfMemory.
Result<Span<uint8>> TryTakeRpcBuffer(Array<uint8>& scratch, const NetRpcSettings& settings,
                                     bool reliable) noexcept;

// bits만큼의 인자를 보낼 수 있는지다. packetBits는 한 패킷에 언제나 들어가는 것이다.
bool CanSendRpc(uint32 bits, uint32 packetBits, const NetRpcSettings& settings,
                bool reliable) noexcept;

} // namespace rocks::net
