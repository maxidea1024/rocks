#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

namespace rocks {

class DynamicMesh;

// mesh를 절차 메시의 구간으로 바꾼다(Docs/Design/DynamicMesh 5.6.2절). sections[i]는 머티리얼
// 번호가 i인 삼각형이다. 쓰지 않는 번호의 구간은 비어 있다. 머티리얼 층이 없으면 구간은 하나다.
// 삼각형이 없으면 구간도 없다.
//
// 모든 층의 원소가 같은 코너끼리 정점 하나를 쓴다. UV는 앞의 네 층까지, 색은 8비트 sRGB로 옮긴다.
// 법선이 없거나 길이가 0인 삼각형은 면의 법선을 쓰고 정점을 이웃과 나누지 않는다(각진 모습이다.
// 정적 메시 빌드는 그런 자리를 부드럽게 채우므로, 구운 모습과 맞추려면 먼저 법선을 센다). 접선이
// 없으면 법선에 수직인 아무 방향, UV가 없으면 0, 색이 없으면 흰색이다. collisionEnabled는 거짓이고
// visible은 참이다.
//
// sections를 비우고 채운다. 오류: float에 담을 수 없는 위치는 Overflow, 머티리얼 번호가
// MeshMaxPolygonGroups 이상이면 CapacityExceeded, 그 밖은 allocator 오류다. 실패하면 sections는
// 그대로다.
//
// 사용 예:
//   Array<ProceduralMeshSection> sections(allocator);
//   if (auto built = BuildProceduralSections(mesh, sections); !built) { return built; }
//   for (usize index = 0; index < sections.Size(); ++index) {
//       auto set = component.SetMeshSection(static_cast<int32>(index), sections[index]);
//       ...
//   }
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
BuildProceduralSections(const DynamicMesh& mesh, Array<ProceduralMeshSection>& sections) noexcept;

} // namespace rocks
