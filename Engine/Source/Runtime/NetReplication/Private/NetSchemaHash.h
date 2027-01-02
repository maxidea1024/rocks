#pragma once

#include <NetReplication/NetSchema.h>

namespace rocks::net {

struct NetRpcSchema;

// schema의 정규 표현을 해시한다(Docs/Design/GameNetworking 6.2·6.16절). 양쪽 빌드의 bit 배치나 뜻이
// 달라지는 것은 모두 넣고, 이름은 넣지 않는다.
ContentHash HashNetSchema(const NetSchema& schema) noexcept;

// 필드 하나의 정규 표현이다. 몇 번째 필드인지는 넣지 않는다.
ContentHash HashNetSchemaField(const NetSchema& schema, usize field) noexcept;

// RPC 하나의 정규 표현이다(8.13절): 안정 함수 ID, 방향, 신뢰 여부, 인자. 몇 번째인지는 넣지 않는다.
ContentHash HashNetRpc(const NetRpcSchema& rpc) noexcept;

// 타입 하나의 것이다: 필드의 schema와 번호 순의 RPC.
ContentHash HashNetType(const NetSchema& fields, Span<const NetRpcSchema> rpcs) noexcept;

// 입력 타입 하나의 것이다(9.19절): 멤버의 배치, 눌림 표시, 중립 값을 쓴 bit.
ContentHash HashNetInput(const NetSchema& members, const NetFieldMask& edges,
                         Span<const uint8> neutral) noexcept;

// 두 빌드의 필드나 RPC를 짝지을 때 쓰는 앞 4 byte다.
uint32 ShortSchemaHash(const ContentHash& hash) noexcept;

} // namespace rocks::net
