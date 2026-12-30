#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

namespace rocks {

class StaticMeshLodVertices;
class World;

// 정적 메시 LOD의 한 구간을 절차 메시 구간으로 바꾼다(UE GetSectionFromStaticMesh —
// Docs/Design/DynamicMesh 4.5절). 그 구간의 삼각형이 쓰는 정점만 처음 나온 차례로 담는다. 법선과
// 접선은 단위 길이로 맞추고 UV는 앞의 네 채널까지, 색은 있으면 옮긴다.
//
// out: 비우고 채운다. collisionEnabled는 거짓이고, 그리지 않는 구간이면 visible도 거짓이다.
// 오류: 없는 구간은 NotFound, 유한하지 않은 위치는 CorruptData, 할당 실패 OutOfMemory. 실패하면
// out은 비어 있다.
//
// 스레드: lod를 읽을 수 있는 곳이면 어디서나 된다.
//
// 사용 예(바위 메시의 첫 구간을 꺼내 정점을 흔든다):
//   auto lod = StaticMeshLodVertices::Open(rock, package, 0);
//   ProceduralMeshSection section(allocator);
//   if (lod && SectionFromStaticMesh(lod.Value(), 0, section)) {
//       Jitter(section.vertices);
//   }
ROCKS_PROCEDURALMESH_API Result<void> SectionFromStaticMesh(const StaticMeshLodVertices& lod,
                                                            uint32 section,
                                                            ProceduralMeshSection& out) noexcept;

// 정적 메시 컴포넌트가 그리는 메시를 절차 메시 컴포넌트에 복사한다(UE
// CopyProceduralMeshFromStaticMeshComponent — Docs/Design/DynamicMesh 4.5절). target의 구간과
// 볼록체를 모두 바꾼다. 구간의 머티리얼은 source에서 그 구간이 실제로 쓰는 것이다. 변환과 충돌
// profile은 옮기지 않는다.
//
// collision이 참이면 메시의 단순 충돌 가운데 볼록체와 상자를 옮기고, 메시에서 충돌하는 구간의
// 삼각형을 충돌에 넣는다. 구·캡슐·원기둥과 두께 없는 상자는 옮기지 않고 Warning으로 수를 알린다.
// 거짓이면 충돌하지 않는 메시가 된다.
//
// 오류: source에 메시가 없거나 그 LOD가 없으면 NotFound, 메시를 아직 받지 못했으면 NotReady, 정점이
// 메모리에 없으면 Unsupported(StaticMeshLodVertices::Open — numStreamedLods를 0으로 쿠킹하라는
// Warning), 깨진 메시는 CorruptData, 머티리얼이 있는 구간이 너무 많으면 CapacityExceeded,
// 컴포넌트가 없거나 다른 형식이면 World::With의 오류, 할당 실패 OutOfMemory. 실패하면 target의
// 구간과 충돌은 그대로다. 머티리얼은 일부가 바뀌었을 수 있다.
//
// 스레드: World의 게임 스레드 전용이다. 두 컴포넌트를 빌린 채로 부르지 않는다.
//
// 사용 예(유리창을 부수기 전에 자를 수 있는 메시로 바꾼다):
//   if (CopyFromStaticMeshComponent(world, window, 0, shards, true)) {
//       (void)SliceProceduralMesh(world, shards, hitPoint, crackNormal, options);
//   }
ROCKS_PROCEDURALMESH_API Result<void> CopyFromStaticMeshComponent(World& world, ObjectHandle source,
                                                                  uint32 lod, ObjectHandle target,
                                                                  bool collision) noexcept;

} // namespace rocks
