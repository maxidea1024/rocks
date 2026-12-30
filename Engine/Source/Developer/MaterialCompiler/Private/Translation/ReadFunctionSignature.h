#pragma once

#include <Core/Result.h>
#include <Core/Text/NamePool.h>

#include "FunctionSignature.h"

namespace rocks::nodegraph {

struct Graph;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::material::detail {

// 함수 그래프(하위 그래프를 펼친 주 그래프)의 입출력 노드를 그래프 노드 순으로 읽는다. 번역과
// 편집기가 함께 쓴다. 다 채운 뒤 SortFunctionSignature로 정렬 순을 맞춘다. 읽지 못하는 입출력
// 노드는 뺀다(번역은 그 노드의 lowering이 진단한다). 출력의 attributes는 LayerOutput만 참이다 —
// FunctionOutput의 판정은 번역기가 한다. hasStatic은 거짓으로 둔다.
//
// 수명: 이름은 source의 속성 바이트를 빌린다. 오류: 핀 키 intern, 할당 실패.
Result<void> ReadFunctionSignaturePins(NamePool& names, const MaterialNodeCatalog& catalog,
                                       const nodegraph::Graph& source,
                                       FunctionSignature& out) noexcept;

// 두 목록을 정렬 순(sortPriority 오름차순, 같으면 지금 순서)으로 맞춘다.
void SortFunctionSignature(FunctionSignature& signature) noexcept;

} // namespace rocks::material::detail
