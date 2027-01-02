#pragma once

#include <NetBase/NetBits.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetReliableChannel.h>

namespace rocks::net {

// 메시지 하나가 RPC 하나일 때의 쪽지다(Docs/Design/GameNetworking 7.65절). 메시지 전체가 그 RPC의
// 것이고 조각마다 같은 것이 붙는다. storage는 TrySendMessage까지 산다.
inline NetMessageOptions NoteRpcMessage(NetStateNote rpc, usize messageBytes,
                                        Array<uint8>& storage) noexcept {
    rpc.isLoose = true;
    rpc.start = 0;
    rpc.bits = static_cast<uint32>(messageBytes * NetBitsPerByte);
    NetStateNoteWriter notes(storage);
    notes.AddRpc(rpc);
    NetMessageOptions options;
    options.isNoteCut = notes.HasFailed();
    options.note = notes.HasFailed() ? Span<const uint8>() : storage.View();
    return options;
}

} // namespace rocks::net
