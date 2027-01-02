#pragma once

#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetReliableChannel.h>

// 캡처의 쪽지가 본문과 맞는지 보는 도구다(Docs/Design/GameNetworking 7.68절). 본문을 wire의 읽기
// 함수로 따로 읽어 쪽지가 말하는 자리와 견준다.
namespace rocks::net::test {

// State frame의 내용이나 큰 레코드의 메시지(isMessage)다. 레코드가 빈틈없이 이어지고, 레코드마다
// 머리의 종류와 객체가 쪽지와 같고, 값을 풀 수 있는 필드와 모든 RPC가 쪽지의 자리에서 시작해 거기서
// 끝나는지 본다. 쪽지의 수를 돌려준다.
uint32 CheckStateNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                       Span<const uint8> content, Span<const uint8> note,
                       bool isMessage = false) noexcept;

// 클라이언트의 Rpc frame이다.
uint32 CheckRpcNotes(const NetSchemaTable& table, Span<const uint8> content,
                     Span<const uint8> note) noexcept;

// 큰 레코드나 큰 RPC의 메시지다. 조각마다 붙는 것은 레코드나 RPC 하나이고 나머지는 첫 조각의
// 것이다.
void CheckMessageNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                       Span<const uint8> message, const NetMessageOptions& options) noexcept;

// 패킷의 State와 Rpc frame마다 쪽지가 하나씩 있고 모두 맞는지 본다.
void CheckPacketNotes(const NetSchemaTable& table, const NetSchemaNames& names,
                      Span<const uint8> body, const NetPacketNotes& notes) noexcept;

} // namespace rocks::net::test
