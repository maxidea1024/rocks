#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <ProceduralMesh/ProceduralMeshStreams.h>

namespace rocks {

// 구간의 정점과 삼각형을 새 값으로 바꾼다(UE CreateMeshSection의 데이터 부분). 없는 배열은
// ProceduralMeshVertex의 기본값이다. 같은 정점을 두 번 쓰는 삼각형은 버리고 droppedTriangles에
// 센다. out의 collisionEnabled·visible은 바꾸지 않는다.
//
// streams.positions: 정점 위치. 다른 배열은 비었거나 길이가 이것과 같아야 한다.
// indices: 삼각형마다 셋. streams의 배열과 함께 out 안을 가리켜도 된다.
//
// 오류: 길이가 다른 배열·3의 배수가 아닌 번호 수·범위 밖 번호·유한하지 않은 값은
// InvalidArgument, 할당 실패 OutOfMemory. 실패하면 out과 droppedTriangles를 바꾸지 않는다.
//
// 사용 예:
//   ProceduralMeshStreams streams;
//   streams.positions = box.positions.View();
//   streams.normals = box.normals.View();
//   usize dropped = 0;
//   auto built = BuildProceduralSection(streams, box.indices.View(), section, dropped);
ROCKS_PROCEDURALMESH_API Result<void> BuildProceduralSection(const ProceduralMeshStreams& streams,
                                                             Span<const uint32> indices,
                                                             ProceduralMeshSection& out,
                                                             usize& droppedTriangles) noexcept;

// 있는 배열만 구간의 정점에 덮어쓴다(UE UpdateMeshSection의 데이터 부분). 할당하지 않는다. UE와
// 달리 위치도 뺄 수 있다(색만 바꾸는 호출).
//
// 오류(InvalidArgument): 있는 배열의 길이가 구간의 정점 수와 다름, 유한하지 않은 값. 실패하면
// 구간을 바꾸지 않는다. 정점 수를 바꾸려면 BuildProceduralSection을 쓴다.
ROCKS_PROCEDURALMESH_API Result<void>
UpdateProceduralSection(const ProceduralMeshStreams& streams,
                        ProceduralMeshSection& section) noexcept;

} // namespace rocks
