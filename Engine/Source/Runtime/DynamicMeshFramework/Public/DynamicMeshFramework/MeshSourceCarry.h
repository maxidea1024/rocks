#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;
class MeshSource;

// DynamicMesh에 담을 자리가 없어 변환이 잃는 속성을 원본에서 다시 옮긴다(Docs/Design/MeshModeling
// 3.1절). 옮기는 것은 사용자 속성과 다각형의 부분 이름, 그리고 바뀌지 않은 morph의 법선
// 차이(MorphNormal-<이름>)다. 층으로 옮긴 속성은 건드리지 않는다.
//
// 값은 남은 삼각형을 거쳐 옮긴다. 원본을 읽은 직후와 번호가 같고 꼭짓점이 같은 삼각형이 남은
// 삼각형이다(도는 방향은 달라도 된다). 그것에 붙은 정점, 코너, 모서리, 다각형만 값을 받고 나머지는
// 속성의 기본값이다. 그래서 지운 자리의 번호를 다시 쓴 요소에 옛 값이 붙지 않는다. 다각형 묶음의
// 값은 번호가 같은 묶음으로 간다.
//
// morph의 법선 차이는 삼각형, 법선 층, 그 이름의 morph 층이 모두 원본을 읽은 직후와 같을 때만
// 옮긴다. 아니면 빼고, 스킨 메시 빌드가 다시 센다.
//
// 인자: original은 mesh를 처음 읽은 원본이다. mesh는 기본 설정의 ReadMeshSource로 읽어 고친 것이고,
// written은 그 mesh를 WriteMeshSource로 담은 것이다(뒤에 고치지 않는다). original을 에셋에 적용한
// 원본으로 바꾸지 않는다: 적용하면 번호를 다시 매기므로 mesh와 맞지 않는다.
//
// lost를 비우고, 값을 하나도 옮기지 못한 속성의 번호(original의 것)를 담는다. 사용자에게 알리는 데
// 쓴다. 삼각형이 없는 메시에서는 비어 있다.
//
// 사용 예(고친 메시를 에셋에 담는다):
//   if (auto written = WriteMeshSource(mesh, {slots.View()}, source); !written) { return written; }
//   if (auto carried = CarryMeshSourceAttributes(original, mesh, source, lost); !carried) {
//       return carried;
//   }
//
// 오류: original을 읽는 오류(ReadMeshSource), written의 요소 수가 mesh와 다르면 InvalidArgument,
// allocator 오류. 실패하면 written은 일부를 고친 뒤일 수 있어 버린다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void> CarryMeshSourceAttributes(const MeshSource& original,
                                                                      const DynamicMesh& mesh,
                                                                      MeshSource& written,
                                                                      Array<uint32>& lost) noexcept;

} // namespace rocks
