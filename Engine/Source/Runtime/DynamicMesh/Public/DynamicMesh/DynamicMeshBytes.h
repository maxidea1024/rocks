#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

// 메시를 저장하고 보낼 byte로 바꾼다(Docs/Design/DynamicMesh 6.2절). 요소와 원소의 번호, 정점 둘레
// 고리의 차례, 켜 둔 층을 모두 담으므로, 읽은 메시에 앞서 만든 MeshChange를 적용할 수 있다. 같은
// 메시는 늘 같은 byte가 된다. 담지 않는 것은 버전 셋과, 지운 번호를 다시 쓰는 차례다.
//
// bytes의 앞 내용은 버린다. 오류: 켠 층이 빈 번호에 두는 자리가 256 MiB보다 크면
// CapacityExceeded다(층 넷이면 지운 삼각형이 수백만 개일 때다). DynamicMesh::Compact로 번호를 당긴
// 뒤 다시 쓴다. 그 밖은 allocator 오류다. 실패하면 bytes는 그대로다.
//
// 사용 예(작업 스레드에서 만든 메시를 넘긴다):
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteDynamicMesh(mesh, bytes); !written) { return written; }
//   ...
//   DynamicMesh copy(allocator);
//   if (auto read = ReadDynamicMesh(bytes.View(), copy); !read) { return read; }
ROCKS_DYNAMICMESH_API Result<void> WriteDynamicMesh(const DynamicMesh& mesh,
                                                    Array<uint8>& bytes) noexcept;

// WriteDynamicMesh의 byte로 mesh를 통째로 바꾼다. 세 버전은 대입한 때처럼 는다. byte를 믿지 않는다.
// 이웃 관계와 값을 모두 검사한다(CheckMesh). 성공하면 mesh의 층을 새로 만들므로, 앞서 얻은 층의
// 포인터는 쓸 수 없다.
//
// 오류(mesh는 그대로다): 모르는 형식 버전이면 Unsupported, 잘렸거나 남거나 맞지 않는 byte면
// CorruptData, 그 밖은 allocator 오류다.
ROCKS_DYNAMICMESH_API Result<void> ReadDynamicMesh(Span<const uint8> bytes,
                                                   DynamicMesh& mesh) noexcept;

} // namespace rocks
