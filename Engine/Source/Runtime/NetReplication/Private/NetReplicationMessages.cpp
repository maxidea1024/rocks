#include <Base/Endian.h>
#include <NetReplication/NetReplicationMessages.h>
#include <Platform/Fatal.h>

namespace rocks::net {
namespace {

// 메시지 안의 자리다: 종류, 월드, 번호.
constexpr usize RequestEpochOffset = 1;
constexpr usize RequestObjectOffset = 2;

static_assert(RequestObjectOffset + sizeof(uint32) == NetStateRequestBytes);

} // namespace

void WriteStateRequest(const NetStateRequest& request, Span<uint8> buffer) noexcept {
    if (buffer.Size() != NetStateRequestBytes) {
        platform::Fatal("WriteStateRequest needs a buffer of NetStateRequestBytes");
    }

    buffer[0] = NetStateRequestMessageKind;
    buffer[RequestEpochOffset] = request.worldEpoch & NetWorldEpochMask;
    StoreLittleEndian<uint32>(buffer.Data() + RequestObjectOffset, request.object.value);
}

bool ReadStateRequest(Span<const uint8> message, NetStateRequest& target) noexcept {
    if (message.Size() != NetStateRequestBytes || message[0] != NetStateRequestMessageKind ||
        message[RequestEpochOffset] > NetWorldEpochMask) {
        return false;
    }

    target.worldEpoch = message[RequestEpochOffset];
    target.object.value = LoadLittleEndian<uint32>(message.Data() + RequestObjectOffset);
    return true;
}

} // namespace rocks::net
