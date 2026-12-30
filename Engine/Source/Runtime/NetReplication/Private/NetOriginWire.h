#pragma once

#include "NetTokenTable.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetObjectOrigin.h>

// 생성 레코드에 싣는 출처의 문법이다(Docs/Design/GameNetworking 6.59절).
//
//   origin   := token(Prefab) root(varuint) companion(1) hasInstance(1) [instance]
//               hasRemoved(1) [removed]
//   instance := guid(128) hasLevel(1) [guid(128)] hasRemovedRoots(1) [removed]
//   removed  := count(varuint) index(varuint)*   // 커지는 차례
namespace rocks::net {

inline NetToken PrefabToken(const NetObjectOrigin& origin) noexcept {
    return NetToken{.kind = NetTokenKind::Prefab, .id = origin.prefab, .layout = origin.layout};
}

// 토큰 뒤의 것을 쓴다. origin.IsValid()여야 한다.
ROCKS_NETREPLICATION_API void WriteOriginPlace(NetBitWriter& writer,
                                               const NetObjectOrigin& origin) noexcept;

// 토큰 뒤의 것을 읽는다. 규칙에 맞지 않으면 reader가 실패하고 null이다. 오류: OutOfMemory.
ROCKS_NETREPLICATION_API Result<UniquePtr<NetKeptOrigin>>
ReadOriginPlace(NetBitReader& reader, const NetToken& prefab) noexcept;

// 두 쪽의 상태 글이 함께 쓰는 한 줄이다. 출처가 없으면 아무것도 쓰지 않는다.
void AppendOrigin(StringBuilderBase& out, const NetObjectOrigin& origin) noexcept;

} // namespace rocks::net
