#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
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
class NetRpcArguments {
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

    // 준비한 call의 칸에 푼다. 오류: NetSchema::Dequantize의 것. 다시 불러도 된다.
    Result<void> Store(FunctionCall& call, const NetValueContext& context) const noexcept;

private:
    Result<void> TryOpen(const NetRpcSchema& rpc) noexcept;
    Span<uint8> State() noexcept;
    Span<const uint8> State() const noexcept;

    const NetSchema* schema_ = nullptr;
    Array<uint64> cells_;
};

} // namespace rocks::net
