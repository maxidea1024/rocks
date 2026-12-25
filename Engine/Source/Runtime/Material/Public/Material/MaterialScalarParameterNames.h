#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 머티리얼 그래프의 스칼라 파라미터 이름이다(Docs/Design/MeshEditor 17.12절 MX9h1 3). 애니메이션
// 커브가 같은 이름의 파라미터를 움직이므로, 커브 이름을 찾고 바꾸는 화면이 함께 찾는다.
namespace rocks {

class NamePool;

// 머티리얼을 저장할 때 이름마다 하나씩 쓰는 색인 태그의 키다. 값은 이름이다.
inline constexpr StringView MaterialScalarParameterTagKey = "Material.ScalarParameter";

// document의 ScalarParameter·CurveAtlasRowParameter 노드의 이름을 그래프와 노드의 차례로 out 끝에
// 더한다. 빈 이름은 빼고, 대소문자만 다른 이름은 한 파라미터이므로(번역의 규칙) 처음 것만 더한다.
// 호출한 함수 안의 파라미터는 보지 않는다. 읽지 못하는 노드는 건너뛴다(번역이 진단한다). 오류:
// 이름과 할당의 오류.
//
// 사용 예:
//   Array<Name> found(allocator);
//   auto read = CollectMaterialScalarParameterNames(names, material.graph, found);
ROCKS_MATERIAL_API Result<void>
CollectMaterialScalarParameterNames(NamePool& names, const nodegraph::GraphDocument& document,
                                    Array<Name>& out) noexcept;

// document의 나머지 종류(벡터·텍스처·정적 스위치 등) 파라미터의 이름을 같은 규칙으로 더한다. 스칼라
// 파라미터가 이 이름을 쓰면 번역이 실패하므로, 이름을 바꾸기 전에 겹치는지 본다.
//
// 사용 예:
//   Array<Name> reserved(allocator);
//   auto read = CollectMaterialOtherParameterNames(names, material.graph, reserved);
ROCKS_MATERIAL_API Result<void>
CollectMaterialOtherParameterNames(NamePool& names, const nodegraph::GraphDocument& document,
                                   Array<Name>& out) noexcept;

} // namespace rocks
