#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectAccessContext.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>

// 원형 노드 타입과 인스턴스 노드 생존 판정이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.7.1절
// 수집·13.8.2절 되돌리기가 같은 판정을 쓴다).
namespace rocks {

class World;

namespace prefab_editor_detail {

// table(원형 본문 NodeTable)의 노드마다 원형 노드 타입 lease를 expected에, 인스턴스 노드(nodes —
// table과 같은 길이)가 살아 있는지를 alive(0·1)에 채운다. 선언 subobject 노드 타입은 소유 노드 타입
// 표에서 찾는다(Outer가 앞 노드다). 지운 노드(alive 0): null handle, Registry 생존이 아님
// (StaleHandle·Destroyed), Outer 노드를 지움(같은 프레임 자손), World 파괴 요청(PendingDestroy).
//
// 오류: 다른 Registry handle WrongContext, 살아 있는 노드의 타입이 원형 노드 타입과 다름·원형 Outer
// 아래가 아님(옮긴 노드) InvalidArgument(로그로 원인), 타입 등록·Registry 읽기 오류, 할당 실패.
// 원형 소유 타입 표에 없는 선언 subobject는 계약 위반이라 Fatal이다(원형 해석이 판정했다).
Result<void> JudgePrefabNodes(World& world, const ObjectAccessContext& access,
                              Span<const GraphNodeTableEntry> table, Span<const ObjectHandle> nodes,
                              Array<TypeLease>& expected, Array<uint8>& alive) noexcept;

// 참조 wire(U32 little-endian 번호 — 원형 본문·인스턴스 Record의 참조 값)를 읽는다. 4 byte가
// 아니면 CorruptData다.
inline Result<uint32> ReadReferenceNumber(Span<const uint8> payload) noexcept {
    if (payload.Size() != sizeof(uint32)) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    uint32 number = 0;
    for (usize index = 0; index < sizeof(uint32); ++index) {
        number |= static_cast<uint32>(payload[index]) << (index * 8);
    }

    return Result<uint32>::Success(number);
}

} // namespace prefab_editor_detail

} // namespace rocks
