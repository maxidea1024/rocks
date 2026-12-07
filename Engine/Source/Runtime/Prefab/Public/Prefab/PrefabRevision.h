#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Prefab/PrefabAsset.h>

// 프리팹 revision 해시다(Docs/Design/Prefab 11.4절 contentRevision 형식).
namespace rocks {

// contentRevision 해시 도메인이다.
inline constexpr char PrefabContentRevisionDomain[] = "Rocks.Prefab.Content.v1";

// body와 nodeInfo의 contentRevision이다: 해시(도메인 길이(u32 LE) + byte, body 길이(u64 LE) +
// byte, 노드 수(u32 LE), 노드마다 NodeGuid 16 byte·kind 1 byte·SubobjectGuid 16 byte — Guid는
// GuidBytes). 같은 입력은 같은 값이다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   value.contentRevision = ComputePrefabContentRevision(encoded.bytes.View(),
//                                                        encoded.nodeInfo.View());
ROCKS_PREFAB_API ContentHash
ComputePrefabContentRevision(Span<const uint8> body, Span<const PrefabNodeInfo> nodeInfo) noexcept;

} // namespace rocks
