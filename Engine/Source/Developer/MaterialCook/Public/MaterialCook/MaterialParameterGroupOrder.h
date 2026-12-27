#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 머티리얼이 정한 묶음 차례(Material::parameterGroups)에서 group의
// 순위다(Docs/Design/MaterialEditor MED115 — UE FParameterGroupData::GroupSortPriority). 작을수록
// 앞이다. 목록에 없는 묶음은 모두 같은 순위로 맨 뒤이니 순위가 같으면 이름으로 가른다. "A|B"가
// 목록에 없으면 A의 순위를 따른다. 이름은 대소문자를 가리지 않는다. 머티리얼 창과 인스턴스 창이
// 같은 차례를 보이게 하는 하나뿐인 규칙이다.
//
// 사용 예:
//   const usize left = MaterialParameterGroupRank(material.parameterGroups.View(), a.group.View());
//   const usize right = MaterialParameterGroupRank(material.parameterGroups.View(),
//   b.group.View()); if (left != right) { return left < right; }
ROCKS_MATERIALCOOK_API usize MaterialParameterGroupRank(Span<const String> order,
                                                        StringView group) noexcept;

} // namespace rocks
