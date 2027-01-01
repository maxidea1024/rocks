#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;
class StaticMesh;
class StaticMeshBakeDisplacement;
struct StaticMeshLodAdjustment;

// 정적 메시의 굽기 모양 키다(Docs/Design/Ignis 14.9.10절 "메시 모양 키"). 라이트맵이 메시에 맞는지
// 보는 값이고 빌드하지 않는다. 담는 것은 굽기 LOD(BuildStaticMeshBakeLods와 같은 선택)마다 원본
// 정체성과 유효 빌드 설정, 메시의 라이트맵 해상도·좌표 번호(제약 전 값)다.
//
// 높이 그림으로 미는 메시는 displacement(ReadStaticMeshBakeDisplacement)가 필요하고, 그것이 정하는
// 모양까지 담는다. 밀지 않는 메시의 키는 displacement와 관계없다.
//
// 조립 메시(StaticMesh::assembly)는 InvalidArgument다. 그 키는 부품까지 읽어야 하므로
// StaticMeshBakeOccluderInput::ShapeKey가 준다.
//
// 모양을 바꾸지 않는 슬롯·section 정보·충돌은 넣지 않는다. 빌드 버전도 넣지 않는다(엔진을 올릴 때
// 구운 조명이 모두 무효가 되지 않게 한다).
//
// 인자: registry·access는 mesh를 담은 에디터 Registry와 그 접근 권한이다. adjustment는 이 에디터의
// 대상 프로파일에서 찾은 mesh의 LOD 그룹 보정이다(FindStaticMeshLodAdjustment). 보정이 굽기 LOD의
// 모양을 바꾸므로 굽기와 판정이 같은 프로파일을 써야 한다.
// 오류: 조립 메시이거나, 미는 메시인데 displacement가 없거나 비었으면 InvalidArgument, 빌드 설정의
// 반영 정보를 읽지 못함, 속성 이름을 찾지 못함, 할당 실패. 원본 LOD가 없는 메시도 키를 갖는다.
// 스레드: mesh를 읽기만 한다. 그 Registry 소유 스레드에서 부른다.
//
// 예:
//   auto key = ComputeStaticMeshBakeShapeKey(set.Registry(), set.Access(), *mesh, adjustment,
//                                            &displacement);
//   if (!key) { return Result<void>::Failure(key.Error()); }
ROCKS_MESHTOOLS_API Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                              const StaticMeshBakeDisplacement* displacement = nullptr) noexcept;

// 굽기 LOD의 정점과 UV를 정하는 값만의 키다. 위의 키에서 라이트맵 해상도와 좌표 번호, 거리장처럼
// 정점과 UV에 닿지 않는 빌드 설정을 뺐다. 같으면 앞서 구운 라이트맵의 자리가 지금 메시에도
// 맞는다(좌표 번호는 따로 견준다). 해상도만 고친 메시는 키가 그대로다. 조립 메시도 키를 갖고,
// 붙임이 없는 같은 메시의 키와 다르다(라이트맵을 받지 않는다). 부품은 보지 않는다. 높이 그림도 보지
// 않는다. 밀어도 UV의 자리는 그대로다. 인자와 스레드, 나머지 오류는 ComputeStaticMeshBakeShapeKey와
// 같다.
//
// 예(굽는 중의 미리보기가 메시의 옛 빛을 계속 써도 되는지):
//   auto now = ComputeStaticMeshLightmapUvKey(set.Registry(), set.Access(), *mesh, adjustment);
//   const bool isChanged = !now || !(now.Value() == bakedKey);
ROCKS_MESHTOOLS_API Result<ContentHash>
ComputeStaticMeshLightmapUvKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const StaticMesh& mesh,
                               const StaticMeshLodAdjustment& adjustment) noexcept;

} // namespace rocks
