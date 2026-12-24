#pragma once

#include <Core/Result.h>

// 한 메시의 스킨 가중치를 형상이 다른 메시에 옮긴다(Docs/Design/MeshEditor 11.3절 1, UE
// FSkeletalMeshOperations::ApplyRigToGeo).
namespace rocks {

class MeshSource;

// rig의 스킨 가중치와 가중치 프로필을 geometry에 옮기고, 맞는 정점을 찾지 못해 본 0에 붙인 정점
// 수를 돌려준다. geometry에 있던 같은 이름의 가중치는 바뀌고, rig에 없는 이름은 그대로다(두지
// 않으려면 먼저 RemoveSkinWeights). 본 번호는 rig의 것 그대로다.
//
// 정점을 맞추는 규칙:
// - 두 메시의 정점 수와 자리가 모두 같으면 같은 번호끼리다.
// - 아니면 자리가 같은(0.00002 cm) rig 정점, 없으면 두 메시를 감싼 상자 반대각선의 0.5%, 5%, 10%,
//   15%, 20% 상자에서 처음 나온 정점들이 후보다. 삼각형이 쓰는 정점만 본다.
// - 후보가 여럿이면 두 정점을 쓰는 삼각형의 세 꼭짓점 거리 합이 가장 작은 것, 같으면 번호가 작은
//   것이다. 겹친 정점(솔기·양면)을 그 삼각형이 가른다.
// - 삼각형이 쓰지 않는 geometry 정점은 본 0에 붙이고 세지 않는다.
//
// 사용 예(파일의 새 형상에 지금 메시의 가중치를 옮긴다):
//   RemoveSkinWeights(file);
//   auto unmatched = TransferSkinWeights(previous, file);
//
// 전제: 두 메시는 ValidateMeshSource를 통과했고 서로 다른 객체다.
// 오류: rig에 스킨 가중치나 삼각형이 없음 InvalidArgument(geometry는 그대로), 정점이 너무 많음
// CapacityExceeded, 할당 실패(geometry의 가중치는 일부를 바꾼 뒤일 수 있어 버린다).
// 스레드: rig는 읽기만 한다.
ROCKS_MESHTOOLS_API Result<uint32> TransferSkinWeights(const MeshSource& rig,
                                                       MeshSource& geometry) noexcept;

// mesh의 스킨 가중치와 가중치 프로필을 모두 지운다. 형상·모프·나머지 속성은 그대로다.
ROCKS_MESHTOOLS_API void RemoveSkinWeights(MeshSource& mesh) noexcept;

} // namespace rocks
