#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

// 메시 편집의 결과다(UE EMeshResult — Docs/Design/DynamicMesh 5.2.1절). Ok가 아니면 메시는 부르기
// 전과 같다. 거절된 까닭이 둘이면 먼저 본 것 하나를 준다.
//
// 사용 예:
//   uint32 triangle = InvalidMeshId;
//   if (const MeshEditStatus added = mesh.AddTriangle(corners, triangle);
//       added != MeshEditStatus::Ok) {
//       return Result<void>::Failure(ToErrorCode(added));
//   }
enum class [[nodiscard]] MeshEditStatus : uint8 {
    Ok,
    OutOfMemory,
    // 번호가 32비트를 넘는다.
    TooManyElements,
    // 유한하지 않은 위치, 0–1 밖의 비율, InvalidMeshId를 새 번호로 준 경우다.
    InvalidValue,
    NotAVertex,
    NotAnEdge,
    NotATriangle,
    // 코너 값 층에 없는 원소다.
    NotAnElement,
    // 지정한 번호를 이미 쓴다.
    AlreadyExists,
    // 한 삼각형이 같은 정점을 두 번 쓴다.
    RepeatedVertex,
    // 모서리에 셋째 삼각형이 붙는다.
    NonmanifoldEdge,
    // 안쪽 모서리에만 되는 연산이다.
    IsBoundaryEdge,
    // 경계 모서리에만 되는 연산이다.
    NotABoundaryEdge,
    // 돌린 모서리가 이미 있다.
    EdgeExists,
    // 두 삼각형의 도는 방향이 맞지 않는다.
    OrientationMismatch,
    // 고치면 두 모서리나 두 삼각형이 겹친다.
    InvalidNeighborhood,
    // 접으면 덩어리가 없어지거나 앞뒤 두 장으로 납작해진다.
    CollapsesComponent,
    // 고치면 두 부채꼴이 한 정점에서만 만난다.
    CreatesBowtie,
    // 코너 값의 원소가 다른 정점의 것이다.
    ElementOfOtherVertex,
    // 속성의 이음매 때문에 값을 정할 수 없다.
    AttributeSeam
};

// 진단에 쓰는 이름이다(예: "NonmanifoldEdge"). 모르는 값은 "Unknown"이다. 정적 문자열이다.
ROCKS_DYNAMICMESH_API const char* MeshEditStatusName(MeshEditStatus status) noexcept;

// Result를 쓰는 코드로 넘길 오류 코드다. Ok는 None이다.
ROCKS_DYNAMICMESH_API ErrorCode ToErrorCode(MeshEditStatus status) noexcept;

} // namespace rocks
