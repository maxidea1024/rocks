#pragma once

#include <Core/Result.h>

namespace rocks {

class ObjectRegistry;
class SkeletalMesh;
struct SkinnedMeshShared;

// 로드 사본의 천 몫을 채운다(Docs/Design/ClothSimulation 13.3.14절). ReadSkinnedMeshShared가 렌더
// 몫을 읽은 뒤에 부른다. 렌더 몫이 없으면 천 몫도 비운 채 끝낸다(천 섹션이 렌더 몫에 있다).
// 쿠킹 LOD마다 천 섹션의 dataIndex를 out.lods[i].clothDataIndices에 담고, 천마다 데이터를
// 실행 사본으로 복사하고(CopyClothingSimulationData), physicsAsset이 있으면 registry에서 풀어
// 검증한 뒤 충돌을 꺼낸다(ExtractClothCollision — 메시 본 이름, 메시 기준 pose 0번 본 scale X).
//
// 인자: mesh는 렌더 몫을 읽은 메시다(out.lods 수 = mesh.renderData.lods 수). registry는 천 physics
// asset을 풀 Registry다(null이면 physicsAsset 있는 천은 풀지 못함). out의 천 몫은 비어 있어야 한다.
// 메시 Registry 소유 스레드에서 부른다.
//
// 오류: 할당 실패(OutOfMemory)뿐이다. 천 데이터 검증 위반·physics asset 풀기 실패·검증 위반·꺼내기
// 실패는 Warning(`Skinned mesh {Mesh} clothing is not used: ...`)을 남기고 천 몫 전체(cloth·모든
// LOD clothDataIndices)를 비운 채 성공한다(CXD35 — 메시는 skin으로 그린다).
ROCKS_WORLDINTEGRATION_API Result<void> ReadSkinnedMeshCloth(const SkeletalMesh& mesh,
                                                             ObjectRegistry* registry,
                                                             SkinnedMeshShared& out) noexcept;

} // namespace rocks
