#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

class NetPacketWriter;
class NetTypeSchema;
struct NetPacketFate;

// 서버의 객체 하나와, 접속자 하나가 그 객체에 RPC를 부를 때 싣는 값이다. 서버의
// NetServerReplication에서 읽는다.
struct NetRpcRawTarget {
    NetObjectId object{};
    // NetRpcPeer::stream이다.
    uint8 stream = 0;
    uint8 worldEpoch = 0;
    uint32 indexBits = 0;
    // 객체의 루트의 것이다(NetSchemaTable::At).
    SharedPtr<const NetTypeSchema> type;
};

// 받은 상태를 풀지 않는 클라이언트가 객체 하나의 Server RPC를 부르는 길이다
// (Docs/Design/GameNetworking 7.58절). 부하를 만드는 봇만 쓴다. 진짜 클라이언트는 NetClientRpcs를
// 쓴다. 회선의 문법, 신뢰 RPC의 창과 다시 보내기, 신뢰를 먼저 싣는 차례는 그것과 같다. 다른 것은
// 셋이다: 비신뢰 RPC를 시간으로 버리지 않고(unreliable_life_ms) 수로만 버린다. 빈도를 세지 않으므로
// 서버의 한도 안에서 부른다. 참조를 번호로 바꾸는 표가 없으므로 그런 인자는 받지 않는다.
//
// 사용 예:
//   NetRpcRawStream calls;
//   calls.Open({.object = id, .stream = peer.stream, .worldEpoch = server.WorldEpoch(),
//               .indexBits = server.IndexBits(), .type = server.Table().At(part.schema)});
//   const int32 value = 3;
//   const void* const arguments[] = {&value};
//   if (auto called = calls.TryCall(rpc, arguments); !called) { return called; }
//   // NetSessionClientHandler::WriteFrames와 OnPacketFate에서
//   return calls.WriteFrames(packet);
//   calls.OnPacketFate(fate);
class ROCKS_NETREPLICATION_API NetRpcRawStream final {
public:
    // 인자의 상한이다.
    static constexpr usize MaxArgumentBytes = 32;
    // 서버가 확정하지 않은 신뢰 RPC의 상한이다. 아직 싣지 않은 것도 든다.
    static constexpr usize MaxReliable = 256;
    // 싣기를 기다리는 비신뢰 RPC의 상한이다. 넘으면 가장 오래된 것을 버린다.
    static constexpr usize MaxUnreliable = 16;

    // 이 객체에 부르기 시작한다. 앞의 것은 버린다. 서버가 객체를 이 연결에 다 보냈고 이 연결이
    // 소유할 때(NetRpcPeer) 부른다. 순번이 0부터이므로 같은 객체와 stream으로 다시 열지 않는다.
    // 서버가 새 RPC를 이미 받은 것으로 본다.
    void Open(NetRpcRawTarget target) noexcept;

    bool IsOpen() const noexcept {
        return !target_.object.IsNull();
    }

    // 다음 패킷에 싣는다. rpc는 target.type의 RPC 번호이고 arguments는 매개변수마다 값의 주소다.
    // 오류: 열지 않았으면 NotReady, 없는 번호이거나 Server RPC가 아니면 InvalidArgument, 인자에
    // 객체·이름·에셋·클래스가 있으면 Unsupported, 신뢰 RPC나 인자가 상한을 넘으면 CapacityExceeded,
    // 인자를 담지 못하면 NetSchema::Quantize의 것, OutOfMemory.
    Result<void> TryCall(uint32 rpc, Span<const void* const> arguments) noexcept;

    // 참이면 이 패킷에 다 들어가지 않았다.
    bool WriteFrames(NetPacketWriter& packet) noexcept;
    void OnPacketFate(const NetPacketFate& fate) noexcept;

    // 서버가 받았는지 모르는 것과 아직 싣지 않은 것이다.
    usize PendingCalls() const noexcept {
        return reliable_.Size() + unreliable_.Size();
    }

private:
    struct Call {
        uint8 bits[MaxArgumentBytes] = {};
        uint32 length = 0;
        uint8 number = 0;
        // 신뢰 RPC만 쓴다.
        uint16 sequence = 0;
        bool isInFlight = false;
        bool isWritten = false; // 이번 frame에 실었다
    };

    bool TryWrite(NetPacketWriter& packet, const Call& call, bool isReliable) const noexcept;

    NetRpcRawTarget target_;
    uint16 next_ = 0;
    // 둘 다 부른 순서다.
    Array<Call> reliable_{NetAllocator()};
    Array<Call> unreliable_{NetAllocator()};
};

} // namespace rocks::net
